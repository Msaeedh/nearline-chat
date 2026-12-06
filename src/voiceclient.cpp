#include "voiceclient.h"
#include "relayclient.h"

#include <QAudioDevice>
#include <QAudioSink>
#include <QAudioSource>
#include <QGuiApplication>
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
constexpr int wireRate = 16000, chunkLimit = 6400, bufferLimit = 12800, responseLimit = 16384;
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
}

void VoiceClient::bestEffortLeave() {
    if (!relay_ || (state_ == idle && !intended_ && !inFlightAction_)) return;
    const auto endpoint = relay_->voiceEndpoint();
    auto body = relay_->voiceCredentials();
    if (!endpoint.isValid() || body.isEmpty()) return;
    body.insert(QStringLiteral("action"), QStringLiteral("leave"));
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
    if (action == QStringLiteral("dial")) body.insert(QStringLiteral("to"), peerId_);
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
    connect(r, &QIODevice::readyRead, this, [this, r] {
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
        }
        notice_ = code == 404 ? tr("This relay does not support live voice yet.")
            : code == 409 ? tr("That call is unavailable or the room voice call is full.")
            : code == 403 ? tr("Voice could not verify your room session.")
            : tr("Voice connection interrupted.");
        emit changed();
        schedule(!command_.isEmpty() ? 0 : code == 404 ? 12000 : std::min(4000, 400 * failures_));
        return;
    }

    failures_ = 0;
    const bool ended = state_ == active && next != active;
    const bool pending = !command_.isEmpty();
    const bool newGroup = result.value(QStringLiteral("groupActive")).toBool();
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
        if (!id.isEmpty()) list.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("name"), name}});
    }
    const auto previousNotice = notice_;
    if (ended) notice_ = tr("Call ended.");
    else if (next != idle || action != QStringLiteral("poll")) notice_.clear();
    if (action != QStringLiteral("poll") && !result.value(QStringLiteral("error")).toString().isEmpty())
        notice_ = tr("The relay could not complete that call action.");
    const bool change = next != state_ || newMode != mode_ || newName != peerName_
        || list != participants_ || newGroup != groupActive_ || previousNotice != notice_;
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
    } else {
        stopMedia();
        // A race during room switch/suspension must not silently open the microphone.
        if (next == active && !pending) command_ = QStringLiteral("leave");
    }
    if (change) emit changed();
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
