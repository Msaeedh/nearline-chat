#include "voiceclient.h"
#include "relayclient.h"

#include <QAudioDevice>
#include <QAudioSink>
#include <QAudioSource>
#include <QGuiApplication>
#include <QBuffer>
#include <QCamera>
#include <QCameraDevice>
#include <QImageReader>
#include <QMediaCaptureSession>
#include <QPermissions>
#include <QVideoFrame>
#include <QVideoSink>
#include <QWindow>
#include <QWindowCapture>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMediaDevices>
#include <QNetworkRequest>
#include <QNetworkProxy>
#include "privatehost.h"
#include "transportsecurity.h"
#include "microphoneaccess.h"

#include <algorithm>
#include <cstring>

namespace {
constexpr int wireRate = 16000, chunkLimit = 6400, bufferLimit = 12800, voiceResponseLimit = 16384;
constexpr int maxJpeg = 24 * 1024, frameWidth = 480, frameHeight = 480;
constexpr int videoResponseLimit = 150 * 1024;
constexpr int presentationWidth = 720, presentationHeight = 510;
const auto idle = QStringLiteral("idle");
const auto active = QStringLiteral("active");
const auto incoming = QStringLiteral("incoming");
const auto outgoing = QStringLiteral("outgoing");
const auto online = QStringLiteral("online");

QAudioFormat chooseFormat(const QAudioDevice &device) {
    for (const int rate : {wireRate, 48000, 44100, device.preferredFormat().sampleRate()}) {
        if (rate < 8000 || rate > 96000) continue;
        for (const int channels : {1, 2}) {
            QAudioFormat f;
            f.setSampleRate(rate);
            f.setChannelCount(channels);
            f.setSampleFormat(QAudioFormat::Int16);
            if (device.isFormatSupported(f)) return f;
        }
    }
    return {};
}

qint16 getSample(const char *p) {
    const auto value = quint16(uchar(p[0])) | (quint16(uchar(p[1])) << 8);
    return qint16(value);
}
void appendSample(QByteArray &bytes, qint16 sample) {
    bytes.append(char(quint16(sample) & 255));
    bytes.append(char(quint16(sample) >> 8));
}
QUrl decodedImage(const QString &encoded, int maxWidth, int maxHeight) {
    if (encoded.isEmpty() || encoded.size() > maxJpeg * 4 / 3) return {};
    const auto decoded = QByteArray::fromBase64Encoding(encoded.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.size() > maxJpeg) return {};
    QBuffer buffer;
    buffer.setData(decoded.decoded);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer, "JPEG");
    const auto size = reader.size();
    if (!size.isValid() || size.width() > maxWidth || size.height() > maxHeight) return {};
    const auto image = reader.read();
    if (image.isNull()) return {};
    QByteArray safe;
    QBuffer output(&safe);
    output.open(QIODevice::WriteOnly);
    if (!image.save(&output, "JPEG", 70) || safe.size() > 2 * maxJpeg) return {};
    return QUrl(QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(safe.toBase64()));
}
QNetworkRequest postRequest(const QUrl &url, bool pinnedHost) {
    QNetworkRequest req(url);
    NearlineSecurity::configureHttps(req, pinnedHost);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    req.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    req.setTransferTimeout(2200);
    return req;
}
}

VoiceClient::VoiceClient(QObject *parent) : QObject(parent) {
    poll_.setSingleShot(true);
    pump_.setInterval(20);
    connect(&poll_, &QTimer::timeout, this, &VoiceClient::request);
    connect(&pump_, &QTimer::timeout, this, &VoiceClient::pumpOutput);
    if (qGuiApp) connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        // Permission dialogs can make the app briefly inactive. Only leave when actually hidden.
        if (s == Qt::ApplicationHidden || s == Qt::ApplicationSuspended) suspend();
        else if (s == Qt::ApplicationActive) resume();
    });
}

VoiceClient::~VoiceClient() {
    clearRequest();
    stopMedia();
}

QString VoiceClient::statusText() const {
    return mediaNotice_.isEmpty() ? notice_ : mediaNotice_;
}

void VoiceClient::setRelay(RelayClient *relay) {
    if (relay_ == relay) return;
    bestEffortLeave();
    disconnect(relayState_);
    disconnect(relayDestroyed_);
    reset();
    network_.clearConnectionCache();
    relay_ = relay;
    if (relay_) {
        relayState_ = connect(relay_, &RelayClient::stateChanged, this, [this] {
            if (relay_ && relay_->state() == online) schedule(0);
            else reset();
        });
        relayDestroyed_ = connect(relay_, &QObject::destroyed, this, [this, relay] {
            if (!relay_ || relay_ == relay) {
                relay_.clear();
                reset();
            }
        });
    }
    schedule(0);
}

void VoiceClient::suspend() {
    if (suspended_) return;
    suspended_ = true;
    if (state_ == incoming && !intended_ && !inFlightAction_) {
        // Locking the phone isn't a decline. Relay presence can advertise the
        // incoming ring in the background without any microphone capture.
        clearRequest();
        stopMedia();
        return;
    }
    bestEffortLeave();
    reset();
}
void VoiceClient::resume() {
    if (!suspended_) return;
    suspended_ = false;
    schedule(0);
}

void VoiceClient::clearRequest() {
    poll_.stop();
    if (auto *r = reply_) {
        reply_ = nullptr;
        r->disconnect(this);
        r->abort();
        r->deleteLater();
    }
    response_.clear();
    oversized_ = false;
    inFlightAction_ = false;
}

void VoiceClient::reset() {
    ++generation_;
    clearRequest();
    stopMedia();
    intended_ = false;
    groupActive_ = false;
    videoSupported_ = videoCall_ = groupVideoActive_ = presentationSupport_ = false;
    state_ = idle;
    mode_.clear();
    peerName_.clear();
    participants_.clear();
    command_.clear();
    peerId_.clear();
    notice_.clear();
    failures_ = 0;
    lastRequest_.invalidate();
    emit changed();
    emit presentationChanged();
}

void VoiceClient::bestEffortLeave() {
    if (!relay_ || (state_ == idle && !intended_ && !inFlightAction_)) return;
    const auto endpoint = relay_->voiceEndpoint();
    auto body = relay_->voiceCredentials();
    if (!endpoint.isValid() || body.isEmpty()) return;
    body.insert(QStringLiteral("action"), QStringLiteral("leave"));
    if (secureVideoRoute(endpoint)) body.insert(QStringLiteral("videoCapable"), true);
    const bool pinnedHost = relay_->deviceHosted() && endpoint.scheme() == QStringLiteral("https");
    // A best-effort leave belongs to the old room and must not share the new
    // room's network cache or certificate pin after a room switch.
    auto *leaving = new QNetworkAccessManager(this);
    if (pinnedHost) leaving->setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    auto *r = leaving->post(postRequest(endpoint, pinnedHost), QJsonDocument(body).toJson(QJsonDocument::Compact));
    if (pinnedHost) NearlineSecurity::verifyDeviceReply(r, NearlineSecurity::inviteFingerprint(body.value("token").toString()));
    connect(r, &QNetworkReply::finished, leaving, &QObject::deleteLater);
}

void VoiceClient::dial(const QString &peerId) {
    if (!peerId.isEmpty() && state_ == idle) command(QStringLiteral("dial"), peerId);
}
bool VoiceClient::secureVideoRoute(const QUrl &url) const {
    // Device-hosted Rooms have a separate implementation and only support voice.
    return relay_ && !relay_->deviceHosted() && url.scheme() == QStringLiteral("https") && !url.host().isEmpty();
}

void VoiceClient::dialVideo(const QString &peerId) {
    if (videoSupported_ && state_ == idle && !peerId.isEmpty()) command(QStringLiteral("dial-video"), peerId);
}

void VoiceClient::joinGroupVideo() {
    if (videoSupported_ && state_ == idle) command(QStringLiteral("join-group-video"));
}

void VoiceClient::accept() {
    if (state_ == incoming) command(QStringLiteral("accept"));
}
void VoiceClient::decline() {
    if (state_ == incoming) command(QStringLiteral("decline"));
}
void VoiceClient::joinGroup() {
    if (state_ == idle) command(QStringLiteral("join-group"));
}
void VoiceClient::leave() {
    if (state_ != idle || intended_ || inFlightAction_) command(QStringLiteral("leave"));
}

void VoiceClient::command(const QString &action, const QString &peer) {
    if (suspended_ || !relay_ || relay_->state() != online) {
        notice_ = tr("Connect to an Internet room first.");
        emit changed();
        return;
    }
    // Never capture once the user declines or leaves, even while the HTTP request is pending.
    if (action == QStringLiteral("leave") || action == QStringLiteral("decline")) {
        intended_ = false;
        stopMedia();
    } else {
        if (inFlightAction_ || !command_.isEmpty()) return;
        intended_ = true;
    }
    command_ = action;
    peerId_ = peer;
    notice_.clear();
    emit changed();
    if (!reply_) schedule(0);
}

void VoiceClient::setMuted(bool muted) {
    if (muted_ == muted) return;
    muted_ = muted;
    if (muted_) stopCapture();
    else {
        captureUnavailable_ = false;
        if (state_ == active && intended_) prepareCapture();
    }
    emit changed();
}

void VoiceClient::schedule(int delay) {
    if (suspended_ || reply_ || !relay_ || relay_->state() != online) return;
    if (delay < 0) {
        const auto period = state_ == active && intended_ ? 120 : state_ == idle ? 1450 : 650;
        delay = lastRequest_.isValid() ? std::max(0, int(period - lastRequest_.elapsed())) : period;
    }
    if (lastRequest_.isValid()) delay = std::max(delay, int(90 - lastRequest_.elapsed()));
    poll_.start(delay);
}

void VoiceClient::request() {
    if (suspended_ || reply_ || !relay_ || relay_->state() != online) return;
    auto body = relay_->voiceCredentials();
    const auto endpoint = relay_->voiceEndpoint();
    if (body.isEmpty() || !endpoint.isValid()) {
        schedule(750);
        return;
    }
    const auto action = command_.isEmpty() ? QStringLiteral("poll") : command_;
    command_.clear();
    body.insert(QStringLiteral("action"), action);
    if (action == QStringLiteral("dial") || action == QStringLiteral("dial-video"))
        body.insert(QStringLiteral("to"), peerId_);
    const bool videoRoute = secureVideoRoute(endpoint);
    if (videoRoute) {
        body.insert(QStringLiteral("videoCapable"), true);
        body.insert(QStringLiteral("presentationCapable"), true);
        if (presentationAvailable() && intended_ && action == QStringLiteral("poll") && !remotePresenter_
            && (presentationStage_ == "paused" || (presentationStage_ == "live" && verifyPresentationSource()))) {
            body.insert(QStringLiteral("presentation"), presentationStage_);
            if (presentationStage_ == "live" && !presentationSend_.isEmpty())
                body.insert(QStringLiteral("slides"), QString::fromLatin1(presentationSend_.toBase64()));
            presentationSend_.clear();
        }
        if (state_ == active && intended_ && videoCall_ && action == QStringLiteral("poll") && cameraOn()) {
            body.insert(QStringLiteral("cameraOn"), true);
            if (!sendVideo_.isEmpty()) body.insert(QStringLiteral("image"), QString::fromLatin1(sendVideo_.toBase64()));
            sendVideo_.clear();
        }
    }
    const int responseLimit = videoRoute && videoSupported_ ? videoResponseLimit : voiceResponseLimit;
    if (state_ == active && intended_ && !muted_ && !sendAudio_.isEmpty() && action == QStringLiteral("poll")) {
        // Prefer live frames to stale audio after a slow sync.
        if (sendAudio_.size() > chunkLimit) sendAudio_.remove(0, sendAudio_.size() - chunkLimit);
        body.insert(QStringLiteral("pcm"), QString::fromLatin1(sendAudio_.toBase64()));
        sendAudio_.clear();
    }
    lastRequest_.start();
    inFlightAction_ = action != QStringLiteral("poll");
    response_.clear();
    oversized_ = false;
    const bool pinnedHost = relay_->deviceHosted() && endpoint.scheme() == QStringLiteral("https");
    const auto pin = pinnedHost ? NearlineSecurity::inviteFingerprint(body.value("token").toString()) : QByteArray{};
    if (network_.property("nearlineCertificatePin").toByteArray() != pin) {
        network_.clearConnectionCache();
        network_.setProperty("nearlineCertificatePin", pin);
    }
    network_.setProxy(relay_->deviceHosted() ? QNetworkProxy(QNetworkProxy::NoProxy) : QNetworkProxy());
    auto *r = network_.post(postRequest(endpoint, pinnedHost), QJsonDocument(body).toJson(QJsonDocument::Compact));
    if (pinnedHost) NearlineSecurity::verifyDeviceReply(r, pin);
    reply_ = r;
    r->setReadBufferSize(responseLimit + 1);
    connect(r, &QIODevice::readyRead, this, [this, r, responseLimit] {
        if (r != reply_) return;
        response_.append(r->read(responseLimit - response_.size() + 1));
        if (response_.size() > responseLimit) {
            oversized_ = true;
            r->abort();
        }
    });
    connect(r, &QNetworkReply::finished, this, [this, r, action] { finish(r, action); });
}

void VoiceClient::finish(QNetworkReply *r, const QString &action) {
    if (r != reply_) return;
    reply_ = nullptr;
    inFlightAction_ = false;
    const int responseLimit = secureVideoRoute(r->url()) && videoSupported_ ? videoResponseLimit : voiceResponseLimit;
    if (!oversized_) response_.append(r->read(responseLimit - response_.size() + 1));
    const auto code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool success = r->error() == QNetworkReply::NoError && code == 200;
    r->deleteLater();
    const auto result = response_.size() <= responseLimit && !oversized_
        ? QJsonDocument::fromJson(response_).object() : QJsonObject{};
    const auto next = result.value(QStringLiteral("state")).toString();

    if (!success || (next != idle && next != incoming && next != outgoing && next != active)) {
        ++failures_;
        stopMedia();
        // Non-idempotent commands are not retried blindly: the first may already have reached the relay.
        if (code == 409 || code == 403 || code == 404 || failures_ >= 3) {
            intended_ = false;
            state_ = idle;
            mode_.clear();
            peerName_.clear();
            participants_.clear();
            groupActive_ = false;
            videoCall_ = groupVideoActive_ = false;
            if (code == 404) videoSupported_ = false;
        }
        notice_ = code == 404 ? tr("This relay does not support live voice yet.")
            : code == 409 ? tr("That call is unavailable or the room voice call is full.")
            : code == 403 ? tr("Voice could not verify your room session.")
            : tr("Voice connection interrupted.");
        emit changed();
        emit presentationChanged();
        schedule(!command_.isEmpty() ? 0 : code == 404 ? 12000 : std::min(4000, 400 * failures_));
        return;
    }

    failures_ = 0;
    const bool ended = state_ == active && next != active;
    const bool pending = !command_.isEmpty();
    const bool newGroup = result.value(QStringLiteral("groupActive")).toBool();
    const bool supportsVideo = secureVideoRoute(r->url()) && result.value(QStringLiteral("videoSupported")).toBool();
    const bool isVideo = supportsVideo && result.value(QStringLiteral("video")).toBool();
    const bool videoGroup = supportsVideo && result.value(QStringLiteral("groupVideoActive")).toBool();
    const bool supportsPresentation = supportsVideo && result.value(QStringLiteral("presentationSupported")).toBool();
    QString newMode = result.value(QStringLiteral("mode")).toString();
    if (newMode != QStringLiteral("direct") && newMode != QStringLiteral("group")) newMode.clear();
    const auto newName = result.value(QStringLiteral("peerName")).toString().left(48);
    QVariantList list;
    const auto people = result.value(QStringLiteral("participants")).toArray();
    for (const auto &value : people) {
        if (list.size() >= 4) break;
        const auto row = value.toObject();
        const auto id = row.value(QStringLiteral("id")).toString().left(64);
        const auto name = row.value(QStringLiteral("name")).toString().left(48);
        if (!id.isEmpty()) list.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("name"), name},
                                               {QStringLiteral("cameraOn"), value.toObject().value("cameraOn").toBool()}});
    }
    const auto previousNotice = notice_;
    if (ended) notice_ = tr("Call ended.");
    else if (next != idle || action != QStringLiteral("poll")) notice_.clear();
    if (action != QStringLiteral("poll") && !result.value(QStringLiteral("error")).toString().isEmpty())
        notice_ = tr("The relay could not complete that call action.");
    const bool change = next != state_ || newMode != mode_ || newName != peerName_
        || list != participants_ || newGroup != groupActive_ || previousNotice != notice_
        || supportsVideo != videoSupported_ || isVideo != videoCall_ || videoGroup != groupVideoActive_;
    const bool presentationChangedNow = supportsPresentation != presentationSupport_ || state_ != next || mode_ != newMode
        || videoCall_ != isVideo;
    presentationSupport_ = supportsPresentation;
    videoSupported_ = supportsVideo;
    videoCall_ = isVideo;
    groupVideoActive_ = videoGroup;
    state_ = next;
    mode_ = newMode;
    peerName_ = newName;
    participants_ = list;
    groupActive_ = newGroup;
    if (next == idle && !pending) intended_ = false;
    if (next == active && intended_) {
        preparePlayback();
        prepareCapture();
        handleAudio(result.value(QStringLiteral("pcm")).toString());
        if (videoCall_) {
            receiveVideo(result.value(QStringLiteral("frames")).toArray());
            if (presentationAvailable()) receivePresentation(result.value(QStringLiteral("presentation")).toObject());
            else clearPresentation();
        }
        else { stopVideo(); clearRemoteVideo(); }
    } else {
        stopMedia();
        // A race during room switch/suspension must not silently open the microphone.
        if (next == active && !pending) command_ = QStringLiteral("leave");
    }
    if (change) emit changed();
    if (presentationChangedNow) emit presentationChanged();
    schedule(!command_.isEmpty() ? 0 : -1);
}

void VoiceClient::preparePlayback() {
    if (mediaOpened_) return;
    mediaOpened_ = true;
    const auto device = QMediaDevices::defaultAudioOutput();
    outputFormat_ = chooseFormat(device);
    if (device.isNull() || !outputFormat_.isValid()) {
        mediaNotice_ = tr("No compatible speaker is available.");
        emit changed();
        return;
    }
    sink_ = new QAudioSink(device, outputFormat_, this);
    sink_->setBufferSize(outputFormat_.bytesForDuration(220000));
    speaker_ = sink_->start();
    if (speaker_) pump_.start();
    else {
        mediaNotice_ = tr("The speaker could not be opened.");
        emit changed();
    }
}

void VoiceClient::openMicrophoneSettings() {
    if (!MicrophoneAccess::openSettings()) {
        mediaNotice_ = tr("Open system Settings, choose Nearline, and allow microphone access. You can still listen.");
        emit changed();
    }
}

void VoiceClient::retryMicrophone() {
    if (state_ != active || suspended_ || !intended_ || muted_ || permissionPending_) return;
    captureUnavailable_ = microphoneNeedsSettings_ = false;
    mediaNotice_.clear();
    prepareCapture();
    emit changed();
}

void VoiceClient::prepareCapture() {
    if (source_ || permissionPending_ || captureUnavailable_ || muted_ || !intended_ || !qGuiApp) return;
    permissionPending_ = true;
    const auto epoch = generation_;
    MicrophoneAccess::request(this, [this, epoch](MicrophoneAccess::Result result) {
        if (epoch != generation_) return;
        permissionPending_ = false;
        if (state_ != active || suspended_ || !intended_ || muted_) return;
        if (result == MicrophoneAccess::Result::Granted) {
            microphoneNeedsSettings_ = false;
            mediaNotice_.clear();
            startAudioSource();
            emit changed();
            return;
        }
        captureUnavailable_ = true; // do not ask again on subsequent relay packets
        microphoneNeedsSettings_ = result == MicrophoneAccess::Result::SettingsRequired;
        mediaNotice_ = microphoneNeedsSettings_
            ? tr("Microphone permission is off. You can still listen; allow it in Settings and rejoin.")
            : result == MicrophoneAccess::Result::RetryableDenial
                ? tr("Microphone access was denied. You can listen or try the microphone again.")
                : tr("Microphone access could not be checked. You can listen or try again.");
        emit changed();
    });
}

void VoiceClient::startAudioSource() {
    const auto device = QMediaDevices::defaultAudioInput();
    inputFormat_ = chooseFormat(device);
    if (device.isNull() || !inputFormat_.isValid()) {
        captureUnavailable_ = true;
        mediaNotice_ = tr("No compatible microphone is available. You can still listen.");
        emit changed();
        return;
    }
    source_ = new QAudioSource(device, inputFormat_, this);
    source_->setBufferSize(inputFormat_.bytesForDuration(220000));
    microphone_ = source_->start();
    if (microphone_) connect(microphone_, &QIODevice::readyRead, this, &VoiceClient::onCaptureReady);
    else {
        stopCapture();
        captureUnavailable_ = true;
        mediaNotice_ = tr("The microphone could not be opened. You can still listen.");
        emit changed();
    }
}

void VoiceClient::stopCapture() {
    if (microphone_) disconnect(microphone_, nullptr, this, nullptr);
    microphone_ = nullptr;
    if (source_) {
        source_->stop();
        delete source_;
        source_ = nullptr;
    }
    sendAudio_.clear();
    captureRaw_.clear();
    inputPhase_ = 0;
}

void VoiceClient::stopMedia() {
    stopVideo();
    clearRemoteVideo();
    clearPresentation();
    ++generation_;
    permissionPending_ = false;
    captureUnavailable_ = false;
    microphoneNeedsSettings_ = false;
    stopCapture();
    pump_.stop();
    speaker_ = nullptr;
    if (sink_) {
        sink_->stop();
        delete sink_;
        sink_ = nullptr;
    }
    playback_.clear();
    outputPhase_ = 0;
    mediaOpened_ = false;
    if (!mediaNotice_.isEmpty()) {
        mediaNotice_.clear();
        emit changed();
    }
}

void VoiceClient::onCaptureReady() {
    if (!microphone_ || state_ != active || !intended_ || muted_) return;
    const auto stride = inputFormat_.bytesPerFrame();
    const auto rawLimit = inputFormat_.bytesForDuration(220000);
    // Drop the oldest excess rather than encode long backlogged capture.
    const auto available = microphone_->bytesAvailable();
    if (available > rawLimit) {
        while (microphone_->bytesAvailable() > rawLimit) {
            const auto trim = std::min<qint64>((microphone_->bytesAvailable() - rawLimit) / stride * stride, rawLimit / stride * stride);
            if (!trim || microphone_->read(trim).isEmpty()) break;
        }
        captureRaw_.clear();
    }
    captureRaw_.append(microphone_->read(rawLimit));
    const auto complete = captureRaw_.size() / stride * stride;
    for (qsizetype i = 0; i < complete; i += stride) {
        int sample = getSample(captureRaw_.constData() + i);
        if (inputFormat_.channelCount() > 1)
            sample = (sample + getSample(captureRaw_.constData() + i + 2)) / 2;
        inputPhase_ += wireRate;
        while (inputPhase_ >= inputFormat_.sampleRate()) {
            appendSample(sendAudio_, qint16(sample));
            inputPhase_ -= inputFormat_.sampleRate();
        }
    }
    captureRaw_.remove(0, complete);
    if (sendAudio_.size() > bufferLimit) sendAudio_.remove(0, sendAudio_.size() - bufferLimit);
}

void VoiceClient::handleAudio(const QString &encoded) {
    if (!speaker_ || encoded.isEmpty() || encoded.size() > 4 * ((chunkLimit + 2) / 3)) return;
    const auto decoded = QByteArray::fromBase64Encoding(encoded.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.size() > chunkLimit || decoded.decoded.size() % 2) return;
    const auto &raw = decoded.decoded;
    for (qsizetype i = 0; i < raw.size(); i += 2) {
        const auto sample = getSample(raw.constData() + i);
        outputPhase_ += outputFormat_.sampleRate();
        while (outputPhase_ >= wireRate) {
            appendSample(playback_, sample);
            if (outputFormat_.channelCount() > 1) appendSample(playback_, sample);
            outputPhase_ -= wireRate;
        }
    }
    const auto limit = outputFormat_.bytesForDuration(230000);
    if (playback_.size() > limit) {
        const auto stride = outputFormat_.bytesPerFrame();
        playback_.remove(0, (playback_.size() - limit) / stride * stride);
    }
    pumpOutput();
}

void VoiceClient::pumpOutput() {
    if (!speaker_ || !sink_ || playback_.isEmpty() || state_ != active || !intended_) return;
    const auto stride = outputFormat_.bytesPerFrame();
    const auto limit = std::min<qsizetype>(playback_.size(), sink_->bytesFree()) / stride * stride;
    if (limit <= 0) return;
    const auto done = speaker_->write(playback_.constData(), limit);
    if (done > 0) playback_.remove(0, done);
}

bool VoiceClient::cameraOn() const {
    return camera_ && camera_->isActive();
}

bool VoiceClient::cameraCanSwitch() const {
    return cameraOn() && QMediaDevices::videoInputs().size() > 1;
}

bool VoiceClient::videoMayCapture() const {
    return videoCall_ && intended_ && state_ == active && !suspended_ && qGuiApp
        && qGuiApp->applicationState() == Qt::ApplicationActive;
}

void VoiceClient::setCameraOn(bool on) {
    if (!on) { stopVideo(); return; }
    if (!videoMayCapture() || camera_ || cameraPermissionPending_) return;
    const auto cameras = QMediaDevices::videoInputs();
    if (cameras.isEmpty()) {
        mediaNotice_ = tr("No camera is available. You can stay in the call with audio.");
        emit changed();
        return;
    }
    if (cameraIndex_ < 0 || cameraIndex_ >= cameras.size()) {
        cameraIndex_ = std::max(0, int(cameras.indexOf(QMediaDevices::defaultVideoInput())));
        for (qsizetype i = 0; i < cameras.size(); ++i) {
            if (cameras[i].position() == QCameraDevice::FrontFace) { cameraIndex_ = int(i); break; }
        }
    }
    const QCameraPermission permission;
    const auto status = qApp->checkPermission(permission);
    if (status == Qt::PermissionStatus::Granted) { openCamera(); return; }
    if (status == Qt::PermissionStatus::Denied) {
        mediaNotice_ = tr("Allow the camera for Nearline in system settings to turn video on.");
        emit changed();
        return;
    }
    cameraPermissionPending_ = true;
    const auto generation = ++cameraGeneration_;
    qApp->requestPermission(permission, this, [this, generation](const QPermission &result) {
        if (generation != cameraGeneration_) return;
        cameraPermissionPending_ = false;
        if (result.status() == Qt::PermissionStatus::Granted && videoMayCapture()) openCamera();
        else {
            mediaNotice_ = result.status() == Qt::PermissionStatus::Granted
                ? tr("Camera permission granted. Tap Camera on to start video.")
                : tr("Camera permission was denied. You can stay in the call with audio.");
            emit changed();
        }
    });
}

void VoiceClient::openCamera() {
    const auto devices = QMediaDevices::videoInputs();
    if (!videoMayCapture() || devices.isEmpty() || camera_) return;
    if (cameraIndex_ < 0 || cameraIndex_ >= devices.size()) cameraIndex_ = 0;
    const auto device = devices[cameraIndex_];
    camera_ = new QCamera(device, this);
    QCameraFormat selected;
    for (const auto &format : device.videoFormats()) {
        const auto size = format.resolution();
        if (size.width() > 640 || size.height() > 480 || format.maxFrameRate() < 5
            || size.width() <= 0 || size.height() <= 0) continue;
        if (selected.isNull() || size.width() * size.height() > selected.resolution().width() * selected.resolution().height())
            selected = format;
    }
    if (!selected.isNull()) camera_->setCameraFormat(selected);
    videoSession_ = new QMediaCaptureSession(this);
    videoSink_ = new QVideoSink(this);
    videoSession_->setCamera(camera_);
    videoSession_->setVideoSink(videoSink_);
    connect(videoSink_, &QVideoSink::videoFrameChanged, this, &VoiceClient::cameraFrame);
    connect(camera_, &QCamera::activeChanged, this, &VoiceClient::videoChanged);
    connect(camera_, &QCamera::errorOccurred, this, [this](QCamera::Error error, const QString &) {
        if (error == QCamera::NoError) return;
        stopVideo();
        mediaNotice_ = tr("The camera could not start. You can stay in the call with audio.");
        emit changed();
    });
    mediaNotice_.clear();
    camera_->start();
    emit changed();
}

void VoiceClient::stopVideo() {
    ++cameraGeneration_;
    cameraPermissionPending_ = false;
    if (videoSink_) videoSink_->disconnect(this);
    if (videoSession_) { videoSession_->setVideoSink(nullptr); videoSession_->setCamera(nullptr); }
    const bool changedState = camera_ || !localVideo_.isEmpty();
    if (camera_) { camera_->disconnect(this); camera_->stop(); camera_->deleteLater(); camera_ = nullptr; }
    if (videoSink_) { videoSink_->deleteLater(); videoSink_ = nullptr; }
    if (videoSession_) { videoSession_->deleteLater(); videoSession_ = nullptr; }
    videoCadence_.invalidate();
    sendVideo_.clear();
    localVideo_.clear();
    if (changedState) emit videoChanged();
}

void VoiceClient::switchCamera() {
    const auto count = QMediaDevices::videoInputs().size();
    if (count < 2 || !cameraOn() || !videoMayCapture()) return;
    stopVideo();
    cameraIndex_ = (cameraIndex_ + 1) % count;
    setCameraOn(true);
}

void VoiceClient::cameraFrame(const QVideoFrame &frame) {
    const auto input = frame.size();
    if (!videoMayCapture() || !cameraOn() || !frame.isValid() || input.width() <= 0 || input.height() <= 0
        || input.width() > 1920 || input.height() > 1920
        || input.width() * input.height() > 1920 * 1080) return;
    if (videoCadence_.isValid() && videoCadence_.elapsed() < 175) return;
    videoCadence_.start();
    auto image = frame.toImage();
    if (image.isNull()) return;
    image = image.scaled(frameWidth, frameHeight, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    for (const int quality : {60, 42, 25}) {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        if (image.save(&buffer, "JPEG", quality) && bytes.size() <= maxJpeg) {
            sendVideo_ = bytes;
            localVideo_ = QUrl(QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(bytes.toBase64()));
            emit videoChanged();
            break;
        }
    }
}

void VoiceClient::receiveVideo(const QJsonArray &frames) {
    if (frames.size() > 3) { clearRemoteVideo(); return; }
    QVariantList people;
    for (const auto &participant : participants_) {
        auto row = participant.toMap();
        const auto id = row.value(QStringLiteral("id")).toString();
        QUrl source;
        if (row.value(QStringLiteral("cameraOn")).toBool()) {
            for (const auto &old : remoteVideo_) {
                const auto oldRow = old.toMap();
                if (oldRow.value(QStringLiteral("id")).toString() == id) source = oldRow.value(QStringLiteral("source")).toUrl();
            }
            for (const auto &entry : frames) {
                const auto frame = entry.toObject();
                if (frame.value("id").toString() != id) continue;
                const auto url = decodedImage(frame.value("jpeg").toString(), frameWidth, frameHeight);
                if (!url.isEmpty()) source = url;
            }
        }
        row.insert(QStringLiteral("source"), source);
        people.push_back(row);
    }
    if (people != remoteVideo_) { remoteVideo_ = people; emit videoChanged(); }
}

void VoiceClient::clearRemoteVideo() {
    if (remoteVideo_.isEmpty()) return;
    remoteVideo_.clear();
    emit videoChanged();
}

bool VoiceClient::canPresentWindow() const {
#ifdef Q_OS_WIN
    return presentationAvailable() && intended_ && !suspended_ && !remotePresenter_;
#else
    return false;
#endif
}

QVariantList VoiceClient::presentationWindows() const {
    QVariantList list;
    for (const auto &window : presentationWindows_) list.append(window.description());
    return list;
}

void VoiceClient::refreshPresentationWindows() {
    presentationWindows_.clear();
    if (canPresentWindow() && presentationStage_ == "off") {
        const auto allWindows = QWindowCapture::capturableWindows();
        for (const auto &window : allWindows) {
            if (presentationWindows_.size() == 64) break;
            const auto title = window.description().trimmed();
            if (title.isEmpty() || title.contains("Nearline", Qt::CaseInsensitive)
                || title.contains("Presenter View", Qt::CaseInsensitive)) continue;
            const auto own = qGuiApp->topLevelWindows();
            if (std::any_of(own.begin(), own.end(), [&title](QWindow *w) { return w->title() == title; })) continue;
            // Do not guess if two windows have the same title.
            if (std::count_if(allWindows.cbegin(), allWindows.cend(), [&title](const auto &w) {
                return w.description().trimmed() == title;
            }) != 1) continue;
            presentationWindows_.append(window);
        }
        if (presentationWindows_.isEmpty()) presentationStatus_ = tr("No distinct window is available to share.");
        else presentationStatus_.clear();
    }
    emit presentationChanged();
}

void VoiceClient::previewPresentationWindow(int index) {
    if (!canPresentWindow() || presentationStage_ != "off"
        || index < 0 || index >= presentationWindows_.size()) return;
    presentationWindow_ = presentationWindows_[index];
    presentationWindows_.clear();
    presentationStage_ = QStringLiteral("preview");
    presentationImage_.clear();
    presentationStatus_.clear();
    if (!openPresentationCapture()) {
        clearPresentation();
        presentationStatus_ = tr("The selected window is no longer available.");
    }
    emit presentationChanged();
}

bool VoiceClient::openPresentationCapture() {
    const auto current = QWindowCapture::capturableWindows();
    if (!canPresentWindow() || !presentationWindow_.isValid()
        || !current.contains(presentationWindow_) || presentationCapture_) return false;
    presentationCapture_ = new QWindowCapture(this);
    presentationSession_ = new QMediaCaptureSession(this);
    presentationSink_ = new QVideoSink(this);
    presentationCapture_->setWindow(presentationWindow_);
    presentationSession_->setWindowCapture(presentationCapture_);
    presentationSession_->setVideoSink(presentationSink_);
    connect(presentationSink_, &QVideoSink::videoFrameChanged, this, &VoiceClient::presentationFrame);
    connect(presentationCapture_, &QWindowCapture::errorOccurred, this, [this](QWindowCapture::Error error, const QString &) {
        if (error == QWindowCapture::NoError) return;
        clearPresentation();
        presentationStatus_ = tr("The selected window could not be captured. Nothing else was shared.");
        emit presentationChanged();
    });
    presentationCapture_->start();
    return presentationCapture_ != nullptr;
}

void VoiceClient::closePresentationCapture() {
    if (presentationSink_) presentationSink_->disconnect(this);
    if (presentationCapture_) presentationCapture_->disconnect(this);
    if (presentationSession_) { presentationSession_->setVideoSink(nullptr); presentationSession_->setWindowCapture(nullptr); }
    if (presentationCapture_) { presentationCapture_->stop(); presentationCapture_->deleteLater(); presentationCapture_ = nullptr; }
    if (presentationSession_) { presentationSession_->deleteLater(); presentationSession_ = nullptr; }
    if (presentationSink_) { presentationSink_->deleteLater(); presentationSink_ = nullptr; }
    presentationCadence_.invalidate();
    presentationSourceVerify_.invalidate();
    presentationSend_.clear();
}

void VoiceClient::goLivePresentation() {
    if (!canPresentWindow() || presentationStage_ != "preview"
        || !presentationCapture_ || !presentationCapture_->isActive() || presentationImage_.isEmpty()) return;
    presentationStage_ = QStringLiteral("live");
    emit presentationChanged();
}

void VoiceClient::pausePresentation() {
    if (presentationStage_ != "live" || remotePresenter_) return;
    closePresentationCapture();
    presentationImage_.clear();
    presentationStage_ = QStringLiteral("paused");
    emit presentationChanged();
}

void VoiceClient::resumePresentation() {
    if (presentationStage_ != "paused" || !canPresentWindow()) return;
    presentationStage_ = QStringLiteral("live");
    if (!openPresentationCapture()) {
        clearPresentation();
        presentationStatus_ = tr("Presentation stopped: the original window is no longer available.");
    }
    emit presentationChanged();
}

void VoiceClient::stopPresentation() {
    if (!remotePresenter_) clearPresentation();
}

void VoiceClient::clearPresentation() {
    const bool changedState = presentationStage_ != "off" || remotePresenter_ || !presentationStatus_.isEmpty()
        || !presentationWindows_.isEmpty() || presentationCapture_;
    closePresentationCapture();
    presentationStage_ = QStringLiteral("off");
    presentationWindow_ = QCapturableWindow();
    presentationWindows_.clear();
    presentationImage_.clear();
    presentationStatus_.clear();
    presenterName_.clear();
    presenterId_.clear();
    remotePresenter_ = false;
    if (changedState) emit presentationChanged();
}

bool VoiceClient::verifyPresentationSource() {
    if (presentationCapture_ && presentationCapture_->isActive()
        && presentationCapture_->error() == QWindowCapture::NoError) {
        if (presentationSourceVerify_.isValid() && presentationSourceVerify_.elapsed() < 700) return true;
        presentationSourceVerify_.start();
        const auto allWindows = QWindowCapture::capturableWindows();
        const auto current = std::find(allWindows.cbegin(), allWindows.cend(), presentationWindow_);
        if (current != allWindows.cend() && current->description() == presentationWindow_.description()) return true;
    }
    clearPresentation();
    presentationStatus_ = tr("Presentation stopped because the selected window changed or closed.");
    emit presentationChanged();
    return false;
}

void VoiceClient::presentationFrame(const QVideoFrame &frame) {
    if (!canPresentWindow() || !presentationCapture_
        || (presentationStage_ != "preview" && presentationStage_ != "live")) return;
    const auto size = frame.size();
    if (!frame.isValid() || size.width() <= 0 || size.height() <= 0
        || size.width() > 4096 || size.height() > 4096
        || qint64(size.width()) * size.height() > 4096 * 2160) return;
    if (presentationCadence_.isValid() && presentationCadence_.elapsed() < 240) return;
    presentationCadence_.start();
    if (!verifyPresentationSource()) return;
    const auto image = frame.toImage().scaled(presentationWidth, presentationHeight, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (image.isNull()) return;
    for (const int quality : {60, 42, 25, 16}) {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        if (image.save(&buffer, "JPEG", quality) && bytes.size() <= maxJpeg) {
            if (presentationStage_ == "live") presentationSend_ = bytes;
            presentationImage_ = QUrl(QStringLiteral("data:image/jpeg;base64,") + QString::fromLatin1(bytes.toBase64()));
            emit presentationChanged();
            return;
        }
    }
}

void VoiceClient::receivePresentation(const QJsonObject &result) {
    if (result.isEmpty()) {
        if (remotePresenter_) clearPresentation();
        return;
    }
    const auto id = result.value(QStringLiteral("id")).toString();
    if (!relay_) return;
    const auto self = relay_->voiceCredentials().value(QStringLiteral("id")).toString();
    if (id.isEmpty() || id == self) return;
    const auto stage = result.value(QStringLiteral("state")).toString();
    if (stage != "live" && stage != "paused") { if (remotePresenter_) clearPresentation(); return; }
    if (!remotePresenter_) clearPresentation();
    const bool changedState = !remotePresenter_ || id != presenterId_ || stage != presentationStage_;
    const auto name = result.value(QStringLiteral("name")).toString().left(48);
    const auto previousImage = presentationImage_;
    if (stage != "live" || !result.value(QStringLiteral("hasFrame")).toBool() || id != presenterId_)
        presentationImage_.clear();
    if (stage == "live") {
        const auto url = decodedImage(result.value(QStringLiteral("jpeg")).toString(), presentationWidth, presentationHeight);
        if (!url.isEmpty()) presentationImage_ = url;
    }
    remotePresenter_ = true;
    presenterName_ = name;
    presenterId_ = id;
    presentationStage_ = stage;
    if (changedState || previousImage != presentationImage_) emit presentationChanged();
}
