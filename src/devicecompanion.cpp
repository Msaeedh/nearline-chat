#include "devicecompanion.h"
#include "accountclient.h"
#include "peerhub.h"
#include "wakeonlan.h"

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QStandardPaths>
#include <QClipboard>
#include <QMimeData>
#include <QAudioDevice>
#include <QMediaDevices>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonArray>
#include <QSettings>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QImageReader>
#include <QUrl>
#include <cmath>
#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#endif

namespace {
using Win = NearlineDeviceSession::WindowsDeviceControl;
#ifdef Q_OS_ANDROID
constexpr auto activity = "com/saeed/nearlinechat/NearlineActivity";
constexpr auto input = "com/saeed/nearlinechat/NearlineApprovedInput";
constexpr auto playback = "com/saeed/nearlinechat/NearlinePlaybackCapture";
constexpr auto projection = "com/saeed/nearlinechat/NearlineProjection";
#endif
}

DeviceCompanion::DeviceCompanion(AccountClient *store, PeerHub *mesh, QObject *parent)
    : QObject(parent), account_(store), peerHub_(mesh), wire_(store) {
    storageWorker_ = new QObject;
    storageWorker_->moveToThread(&storageThread_);
    connect(&storageThread_, &QThread::finished, storageWorker_, &QObject::deleteLater);
    storageHost_ = std::make_shared<LinkedStorageHost>();
    storageThread_.start();
    connect(&wire_, &DeviceSessionWire::storageRequestReceived, this, &DeviceCompanion::serveStorage);
    connect(&wire_, &DeviceSessionWire::storageReplyReceived, this, &DeviceCompanion::receiveStorage);
    clipboardEnabled_ = QSettings().value(QStringLiteral("linkedDevices/syncClipboardText"), true).toBool();
    tick_.setInterval(160);
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, [this] {
        if (applyingClipboard_ || !clipboardEnabled_ || !(granted_ & Policy::Clipboard)) return;
#ifdef Q_OS_ANDROID
        if (QGuiApplication::applicationState() != Qt::ApplicationActive) return;
#endif
#ifdef Q_OS_WIN
        if (Win::lockState() != Win::LockState::Unlocked) { stop(); return; }
#endif
        const auto *mime = QGuiApplication::clipboard()->mimeData();
        if (!mime || mime->hasUrls() || (!mime->hasText() && !mime->formats().isEmpty())) return;
        const auto text = mime->text();
        if (text == lastClipboardText_) return;
        if (wire_.sendClipboardText(text)) lastClipboardText_ = text;
    });
    connect(&wire_, &DeviceSessionWire::clipboardTextReceived, this, [this](const QString &text) {
        if (!clipboardEnabled_ || !(granted_ & Policy::Clipboard)) return;
#ifdef Q_OS_ANDROID
        if (QGuiApplication::applicationState() != Qt::ApplicationActive) return;
#endif
#ifdef Q_OS_WIN
        if (Win::lockState() != Win::LockState::Unlocked) { stop(); return; }
#endif
        if (text == lastClipboardText_) return;
        lastClipboardText_ = text;
        applyingClipboard_ = true;
        QGuiApplication::clipboard()->setText(text);
        applyingClipboard_ = false;
    });
    audioTimer_.setInterval(15);
    connect(&audioTimer_, &QTimer::timeout, this, &DeviceCompanion::audioTick);
    connect(&wire_, &DeviceSessionWire::playbackReceived, this, &DeviceCompanion::playAudio);
    connect(&tick_, &QTimer::timeout, this, &DeviceCompanion::tick);
#ifdef Q_OS_ANDROID
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive && (state_ == "touchpad"
            || (state_ == "connecting" && requestedPointer()))) stop();
    });
#endif
    connect(mesh, &PeerHub::peersChanged, this, &DeviceCompanion::changed);
    connect(store, &AccountClient::changed, this, &DeviceCompanion::changed);
    connect(&wire_, &DeviceSessionWire::incomingOffer, this, [this](const QString &id, quint32 caps) {
        requested_ = caps;
        QString name, type;
        for (const auto &device : account_->devices()) {
            const auto row = device.toMap();
            if (row.value("device_id").toString() == id) {
                name = row.value("device_name").toString();
                type = row.value("device_type").toString();
            }
        }
        if (!wantsListener_ || name.isEmpty()) { stop(); return; }
        if (caps == Policy::Storage) {
            setState("offer", tr("%1 requests read and write access to one folder. Choose it on this device. Access ends when you stop sharing or lock the device.").arg(name));
            return;
        }
        if (caps == Policy::Audio) {
            setState("offer", tr("%1 wants to hear audio playing on this device. This does not share the screen or microphone. Windows shares its default output’s sounds; Android only captures permitted media and games.").arg(name));
            return;
        }
        if (caps == Policy::WakeSetup) {
            if (!Win::supported() || !NearlineWake::offer(wire_.localEndpoint()).valid()) { stop(); return; }
            setState("offer", tr("%1 wants to save this PC’s wired network adapter for Wake-on-LAN. It will be shared only with that linked device.").arg(name));
            return;
        }
        if (caps == Policy::Lock) {
            if (!Win::supported()) { stop(); return; }
            setState("offer", tr("%1 requests to lock this PC. Approving locks it now.").arg(name));
            return;
        }
        if (caps == Policy::Pointer) {
            if (!Win::supported() || type != "phone") { stop(); return; }
            setState("offer", tr("%1 wants to use this PC’s mouse. No screen will be shared.").arg(name));
            return;
        }
        if (!(caps & Policy::Screen)) { stop(); return; }
        setState("offer", caps & Policy::Control
            ? (requestedClipboard() ? tr("%1 requests screen control and plain-text clipboard sync. Avoid copying secrets during an approved session.").arg(name)
                                    : tr("%1 is requesting to see this screen and send input.").arg(name))
            : tr("%1 is requesting to see this screen.").arg(name));
    });
    connect(&wire_, &DeviceSessionWire::sessionStarted, this, [this](quint32 caps, bool producing) {
        granted_ = caps;
        lastClipboardText_ = (caps & Policy::Clipboard) ? QGuiApplication::clipboard()->text() : QString();
        if (caps == Policy::Storage) {
            storageAge_.start();
            setState(producing ? "storageSharing" : "storageBrowsing",
                       producing ? tr("The selected folder is shared with the linked device.") : tr("Browsing an approved folder. Downloads are saved on this device."));
            if (!producing) storageRefresh();
            return;
        }
        if (caps == Policy::Audio) {
            if (producing) audioTimer_.start();
            setState(producing ? "audioSharing" : "audioListening",
                     producing ? tr("Playback audio is shared. Stop ends the session.") : tr("Listening to playback audio. No screen or remote input."));
            return;
        }
        if (caps == Policy::WakeSetup) {
            lockAge_.start();
            setState(producing ? "wakeSetupReplying" : "waitingWakeSetup", tr("Finishing Wake-on-LAN setup…"));
            return;
        }
        if (caps == Policy::Lock) {
            lockAge_.start();
            setState(producing ? "locking" : "waitingLock", tr("Waiting for Windows to confirm that the PC is locked…"));
            return;
        }
        if (caps == Policy::Pointer) {
            setState(producing ? "pointerSharing" : "touchpad", producing
                     ? tr("The linked phone is controlling the pointer. No screen is shared.")
                     : tr("Slide to move. Tap to click, hold to right-click, or slide with two fingers to scroll."));
            return;
        }
        if (producing) setState("sharing", caps & Policy::Control ? tr("Screen and control are active.") : tr("Screen sharing is active."));
        else setState("viewing", caps & Policy::Control ? tr("Connected. This device can control the approved screen.") : tr("Connected in view-only mode."));
    });
    connect(&wire_, &DeviceSessionWire::frameReceived, this, [this](const QByteArray &jpeg) {
        if (state_ != "viewing" || jpeg.size() > 900 * 1024) return;
        // Bound dimensions before passing untrusted media bytes to the QML decoder.
        QBuffer source;
        source.setData(jpeg);
        source.open(QIODevice::ReadOnly);
        QImageReader reader(&source, "jpeg");
        const auto size = reader.size();
        if (size.isEmpty() || size.width() > 1920 || size.height() > 1920
            || qint64(size.width()) * size.height() > 2100000) { stop(); return; }
        imageUrl_ = "data:image/jpeg;base64," + QString::fromLatin1(jpeg.toBase64());
        emit frameChanged();
    });
    connect(&wire_, &DeviceSessionWire::inputReceived, this, &DeviceCompanion::receive);
    connect(&wire_, &DeviceSessionWire::wakeSetupReceived, this, [this](const QJsonObject &endpoint) {
        if (state_ != "waitingWakeSetup") return;
        const auto target = NearlineWake::Endpoint::fromJson(endpoint);
        const auto pin = wire_.peerFingerprint();
        const auto own = NearlineSecurity::deviceFingerprint();
        const bool valid = target.valid() && target.host == wire_.peerEndpoint() && pin.size() == 32
            && !requestedDevice_.isEmpty() && account_->verifiedLanPeer(own, pin) == requestedDevice_;
        if (valid) {
            auto record = target.toJson();
            record.insert("pin", QString::fromLatin1(pin.toHex()));
            QSettings().setValue(wakeKey(requestedDevice_), QJsonDocument(record).toJson(QJsonDocument::Compact));
        }
        stop();
        setState("idle", valid ? tr("Wake-on-LAN ready on the saved local network. The PC must support and enable it.")
                               : tr("Could not save an eligible wired adapter."));
    });
    connect(&wire_, &DeviceSessionWire::lockResultReceived, this, [this](bool confirmed) {
        if (state_ != "waitingLock") return;
        stop();
        setState("idle", confirmed ? tr("Windows confirmed that the PC is locked.")
                                   : tr("Windows did not confirm the lock."));
    });
    connect(&wire_, &DeviceSessionWire::sessionStopped, this, [this] {
        resetStorage();
        audioTimer_.stop();
        audioCapture_.stop();
        audioOutput_ = nullptr;
        audioSink_.reset();
#ifdef Q_OS_ANDROID
        if (requestedAudio() && audioSession_)
            QJniObject::callStaticMethod<void>(activity, "stopDevicePlayback", "(J)V", jlong(audioSession_));
#endif
#ifdef Q_OS_ANDROID
        if (androidSession_) QJniObject::callStaticMethod<void>(input, "revoke", "(J)V", jlong(androidSession_));
        if (androidSession_) QJniObject::callStaticMethod<void>(activity, "stopDeviceScreen", "(J)V", jlong(androidSession_));
#endif
        androidWantsControl_ = androidStarted_ = androidTarget_ = false;
        androidApprovalAge_.invalidate();
        windows_.stop();
        const bool waitingLock = requestedLock() && (state_ == "connecting" || state_ == "waitingLock");
        const auto lockMessage = state_ == "lockReported" ? message_ : QString();
        lockAge_.invalidate();
        requested_ = granted_ = 0;
        requestedDevice_.clear();
        lastClipboardText_.clear();
        imageUrl_.clear();
        emit frameChanged();
        setState("idle", !lockMessage.isEmpty() ? lockMessage
                   : waitingLock ? tr("Lock was not confirmed. The request ended.") : tr("Device session ended."));
    });
}

DeviceCompanion::~DeviceCompanion() {
    wire_.stop();
    auto host = storageHost_;
    if (storageThread_.isRunning()) {
        QMetaObject::invokeMethod(storageWorker_, [host] { host->stop(); }, Qt::BlockingQueuedConnection);
        storageThread_.quit();
        storageThread_.wait();
    }
}

bool DeviceCompanion::supported() const {
#if defined(Q_OS_ANDROID) || defined(Q_OS_WIN)
    return true;
#else
    return false;
#endif
}

QVariantList DeviceCompanion::devices() const {
    QVariantList result;
    const auto routes = peerHub_->deviceSessionRoutes();
    const auto own = NearlineSecurity::deviceFingerprint();
    for (const auto &entry : account_->devices()) {
        auto row = entry.toMap();
        const auto id = row.value("device_id").toString();
        if (id == account_->deviceId()) continue;
        bool onLan = false;
        for (const auto &route : routes) {
            if (account_->verifiedLanPeer(own, route.toMap().value("fingerprint").toByteArray()) == id) {
                onLan = true; break;
            }
        }
        row["localSessionAvailable"] = onLan;
        row["wakeConfigured"] = account_->authenticated() && QSettings().contains(wakeKey(id));
        result.append(row);
    }
    return result;
}

void DeviceCompanion::setState(const QString &state, const QString &message) {
    state_ = state; message_ = message; emit changed();
}

bool DeviceCompanion::enableIncoming() {
    if (!supported() || !account_->authenticated()) {
        setState("idle", tr("Link both devices to the same Nearline account first."));
        return false;
    }
    wantsListener_ = true;
    tick_.start();
    const auto own = NearlineSecurity::deviceFingerprint();
    if (account_->hasVerifiedLanIdentity(own)) return true;
    if (account_->registerLanIdentity(own)) {
        setState("idle", tr("Verifying this device with your Nearline account…"));
        return true;
    }
    setState("idle", tr("The linked-device identity is not available."));
    return false;
}

void DeviceCompanion::setClipboardEnabled(bool value) {
    if (clipboardEnabled_ == value) return;
    if (!value && (granted_ & Policy::Clipboard)) stop();
    clipboardEnabled_ = value;
    QSettings().setValue(QStringLiteral("linkedDevices/syncClipboardText"), value);
    emit changed();
}

bool DeviceCompanion::startViewing(const QString &id, bool control) {
    quint32 caps = Policy::Screen | (control ? quint32(Policy::Control) : 0);
    if (control && clipboardEnabled_) {
        for (const auto &device : account_->devices()) {
            const auto row = device.toMap();
            if (row.value("device_id").toString() == id && row.value("device_type") == "pc") caps |= Policy::Clipboard;
        }
    }
    return startSession(id, caps);
}

QString DeviceCompanion::wakeKey(const QString &id) const {
    const auto context = (account_->serviceUrl() + QStringLiteral("|") + account_->accountId()
                           + QStringLiteral("|") + account_->deviceId() + QStringLiteral("|") + id).toUtf8();
    return QStringLiteral("deviceWake/") + QString::fromLatin1(QCryptographicHash::hash(context, QCryptographicHash::Sha256).toHex());
}

bool DeviceCompanion::requestAudio(const QString &id) {
    return startSession(id, Policy::Audio);
}

bool DeviceCompanion::configureWake(const QString &id) {
    for (const auto &entry : account_->devices()) {
        const auto row = entry.toMap();
        if (row.value("device_id").toString() == id && row.value("device_type") == "pc")
            return startSession(id, Policy::WakeSetup);
    }
    return false;
}

bool DeviceCompanion::wakePc(const QString &id) {
    if (state_ != "idle" || !peerHub_->active() || id.isEmpty()
        || (wakeRate_.isValid() && wakeRate_.elapsed() < 2500)) return false;
    bool listed = false;
    for (const auto &entry : account_->devices()) {
        const auto row = entry.toMap();
        listed |= row.value("device_id").toString() == id && row.value("device_type") == "pc";
    }
    const auto record = QJsonDocument::fromJson(QSettings().value(wakeKey(id)).toByteArray()).object();
    const auto pin = QByteArray::fromHex(record.value("pin").toString().toLatin1());
    if (!listed || account_->verifiedLanPeer(NearlineSecurity::deviceFingerprint(), pin) != id) {
        setState("idle", tr("Wake-on-LAN requires a saved and still-verified linked PC."));
        return false;
    }
    wakeRate_.start();
    const bool sent = NearlineWake::send(NearlineWake::Endpoint::fromJson(record));
    setState("idle", sent ? tr("Wake request sent. Nearline cannot confirm that the PC woke up.")
                          : tr("Join the saved local network to send the wake request."));
    return sent;
}

void DeviceCompanion::forgetWake(const QString &id) {
    if (!id.isEmpty() && account_->authenticated()) QSettings().remove(wakeKey(id));
    emit changed();
}

bool DeviceCompanion::requestLock(const QString &id) {
    for (const auto &entry : account_->devices()) {
        const auto row = entry.toMap();
        if (row.value("device_id").toString() == id && row.value("device_type") == "pc")
            return startSession(id, Policy::Lock);
    }
    return false;
}

bool DeviceCompanion::startTouchpad(const QString &id) {
#ifdef Q_OS_ANDROID
    for (const auto &entry : account_->devices()) {
        const auto row = entry.toMap();
        if (row.value("device_id").toString() == id && row.value("device_type") == "pc")
            return startSession(id, Policy::Pointer);
    }
#endif
    return false;
}

bool DeviceCompanion::startSession(const QString &id, quint32 caps) {
    if (!supported() || state_ != "idle" || !peerHub_->active()) return false;
    const auto own = NearlineSecurity::deviceFingerprint();
    if (!account_->hasVerifiedLanIdentity(own)) {
        enableIncoming();
        return false;
    }
    for (const auto &entry : peerHub_->deviceSessionRoutes()) {
        const auto route = entry.toMap();
        const auto pin = route.value("fingerprint").toByteArray();
        if (account_->verifiedLanPeer(own, pin) != id) continue;
        if (wire_.connectToDevice(QHostAddress(route.value("address").toString()),
                                  quint16(route.value("port").toUInt()), pin,
                                  caps)) {
            requested_ = caps;
            requestedDevice_ = id;
            for (const auto &device : account_->devices()) {
                const auto row = device.toMap();
                if (row.value("device_id").toString() == id) androidTarget_ = row.value("device_type") == "phone";
            }
            tick_.start();
            setState("connecting", tr("Waiting for approval on the other device…"));
            return true;
        }
    }
    setState("idle", tr("The linked device isn't accepting requests on this network."));
    return false;
}

void DeviceCompanion::approve(bool control) {
    if (state_ != "offer") return;
    if (requestedStorage()) {
        if (!control) { stop(); return; }
#ifdef Q_OS_ANDROID
        ++storageAndroidSession_;
        if (!QJniObject::callStaticMethod<jboolean>(activity, "requestDeviceStorage", "(J)Z", jlong(storageAndroidSession_))) {
            stop(); return;
        }
        storageAge_.start();
        setState("storageConsent", tr("Choose a folder in the Android picker."));
#else
        storageAge_.start();
        setState("chooseStorageFolder", tr("Choose a private subfolder in Desktop, Documents, or Downloads."));
#endif
        return;
    }
    if (requestedAudio()) {
        if (!control) { stop(); return; }
#ifdef Q_OS_ANDROID
        ++audioSession_;
        if (!QJniObject::callStaticMethod<jboolean>(activity, "requestDevicePlayback", "(J)Z", jlong(audioSession_))) {
            stop();
            setState("idle", tr("Playback capture requires Android 10 or later and local consent."));
            return;
        }
        lockAge_.start();
        setState("playbackConsent", tr("Android may call this screen casting or microphone permission. Nearline captures supported playback only. Approve both prompts to continue."));
#else
        if (Win::lockState() != Win::LockState::Unlocked || !audioCapture_.start(true)
                || !wire_.approveLocally(Policy::Audio)) stop();
#endif
        return;
    }
    if (requestedWakeSetup()) {
        const auto endpoint = NearlineWake::offer(wire_.localEndpoint());
        if (!control || !Win::supported() || !endpoint.valid()
                || !wire_.approveLocally(Policy::WakeSetup) || !wire_.sendWakeSetup(endpoint.toJson())) stop();
        return;
    }
    if (requestedLock()) {
        if (!control || !windows_.start(false, false, true)
            || !wire_.approveLocally(Policy::Lock)) { stop(); return; }
        if (!windows_.lock()) {
            (void)wire_.sendLockResult(false);
            lockAge_.restart();
            setState("lockReported", tr("Windows did not accept the lock request."));
        }
        return;
    }
    if (requestedPointer()) {
        if (!control || !windows_.start(false, false, false, true) || !wire_.approveLocally(Policy::Pointer)) stop();
        return;
    }
#ifdef Q_OS_ANDROID
    androidWantsControl_ = control && requestedControl() && androidInputEnabled_;
    if (control && !androidWantsControl_) return;
    ++androidSession_;
    androidStarted_ = false;
    if (!QJniObject::callStaticMethod<jboolean>(activity, "requestDeviceScreen", "(JZ)Z", jlong(androidSession_), jboolean(androidWantsControl_))) {
        stop(); return;
    }
    androidApprovalAge_.start();
    setState("androidConsent", tr("Approve the Android screen-sharing prompt to continue."));
#else
    const auto allowControl = control && (requested_ & Policy::Control);
    const auto allowClipboard = allowControl && requestedClipboard() && clipboardEnabled_;
    if (!windows_.start(true, allowControl, false)
            || !wire_.approveLocally(Policy::Screen | (allowControl ? quint32(Policy::Control) : 0)
                                     | (allowClipboard ? quint32(Policy::Clipboard) : 0))) stop();
#endif
}

void DeviceCompanion::openAndroidInputSettings() {
#ifdef Q_OS_ANDROID
    if (state_ == "idle") {
        tick_.start();
        QJniObject::callStaticMethod<void>(activity, "openDeviceInputSettings", "()V");
    }
#endif
}

void DeviceCompanion::chooseAndroidInputApp() {
#ifdef Q_OS_ANDROID
    if (state_ == "androidInputApproval")
        QJniObject::callStaticMethod<void>(activity, "chooseDeviceInputApp", "(J)V", jlong(androidSession_));
#endif
}

void DeviceCompanion::stop() { wire_.stop(); }

void DeviceCompanion::disable() {
    wantsListener_ = false;
    peerHub_->setDeviceSessionPort(0);
    wire_.stopListening();
    tick_.stop();
    emit changed();
}

void DeviceCompanion::tick() {
    const bool ready = wantsListener_ && peerHub_->active()
        && account_->hasVerifiedLanIdentity(NearlineSecurity::deviceFingerprint());
    if (ready && !listening() && wire_.listenForOffers()) {
        peerHub_->setDeviceSessionPort(wire_.port());
        if (state_ == "idle") setState("idle", tr("Ready for requests from linked devices on this network."));
    } else if (!ready) {
        peerHub_->setDeviceSessionPort(0);
        if (listening()) {
            wire_.stopListening();
            emit changed();
        }
    }
    if (!peerHub_->active() && state_ != "idle") { stop(); return; }
    if ((state_ == "storageSharing" || state_ == "storageBrowsing") && storageAge_.elapsed() >= 10 * 60 * 1000) {
        stop(); return;
    }
    if (state_ == "storageBrowsing" && storageBusy() && storageRequestAge_.elapsed() >= 15000) { stop(); return; }
#ifdef Q_OS_ANDROID
    if (state_ == "storageConsent") {
        const auto phase = QJniObject::callStaticMethod<jint>(activity, "deviceStorageState", "(J)I", jlong(storageAndroidSession_));
        if (phase == 2) beginStorageHost({}, storageAndroidSession_);
        else if (storageAge_.elapsed() >= 50000 || (phase == 0 && storageAge_.elapsed() > 1500)) stop();
        return;
    }
    if (state_ == "storageSharing" && QJniObject::callStaticMethod<jint>(activity, "deviceStorageState", "(J)I", jlong(storageAndroidSession_)) != 2) { stop(); return; }
#elif defined(Q_OS_WIN)
    if (state_ == "storageSharing" && Win::lockState() != Win::LockState::Unlocked) { stop(); return; }
#endif
#ifdef Q_OS_ANDROID
    if (state_ == "playbackConsent") {
        const auto value = QJniObject::callStaticMethod<jint>(playback, "state", "(J)I", jlong(audioSession_));
        if (value == 2) {
            if (!wire_.approveLocally(Policy::Audio)) stop();
        } else if (lockAge_.elapsed() >= 50000 ||
            (lockAge_.elapsed() >= 1800 && value == 0 &&
             !QJniObject::callStaticMethod<jboolean>(activity, "playbackRequestPending", "(J)Z", jlong(audioSession_)))) stop();
        return;
    }
#endif
    if (state_ == "wakeSetupReplying" || state_ == "waitingWakeSetup") {
        if (lockAge_.elapsed() >= (state_ == "wakeSetupReplying" ? 1500 : 6500)) stop();
        return;
    }
    if (state_ == "waitingLock" && lockAge_.elapsed() >= 7000) { stop(); return; }
    if (state_ == "locking") {
        const bool confirmed = Win::lockState() == Win::LockState::Locked;
        if (confirmed || lockAge_.elapsed() >= 4200) {
            (void)wire_.sendLockResult(confirmed);
            lockAge_.restart();
            setState("lockReported", confirmed ? tr("PC locked.") : tr("Windows did not confirm the lock."));
        }
        return;
    }
    if (state_ == "lockReported") {
        // Leave the connection open briefly so the authenticated reply can be delivered.
        if (lockAge_.elapsed() >= 1200) stop();
        return;
    }
#ifdef Q_OS_ANDROID
    const bool inputEnabled = QJniObject::callStaticMethod<jboolean>(input, "enabled", "()Z");
    if (androidInputEnabled_ != inputEnabled) {
        androidInputEnabled_ = inputEnabled;
        emit changed();
    }
    if (state_ == "androidConsent" || state_ == "androidInputApproval" || state_ == "sharing") {
        const auto projectionState = QJniObject::callStaticMethod<jint>(projection, "state", "(J)I", jlong(androidSession_));
        if (state_ == "androidConsent") {
            if (projectionState == 2) {
                androidStarted_ = true;
                if (androidWantsControl_) {
                    androidApprovalAge_.restart();
                    setState("androidInputApproval", tr("Choose and approve one Android app locally before allowing input."));
                } else if (!wire_.approveLocally(Policy::Screen)) stop();
            } else if (androidApprovalAge_.elapsed() > 50000
                       || (!projectionState && androidApprovalAge_.elapsed() > 1500)) stop();
        } else if (state_ == "androidInputApproval") {
            if (projectionState != 2 || !inputEnabled || androidApprovalAge_.elapsed() > 35000) stop();
            else if (QJniObject::callStaticMethod<jboolean>(input, "active", "(J)Z", jlong(androidSession_))
                     && !wire_.approveLocally(Policy::Screen | Policy::Control)) stop();
        } else if (!androidStarted_ || projectionState != 2
                   || ((granted_ & Policy::Control)
                       && !QJniObject::callStaticMethod<jboolean>(input, "active", "(J)Z", jlong(androidSession_)))) {
            stop();
        } else {
            auto frame = QJniObject::callStaticObjectMethod(activity, "readDeviceScreen", "(J)[B", jlong(androidSession_));
            if (frame.isValid()) {
                QJniEnvironment jni;
                auto array = frame.object<jbyteArray>();
                const auto n = jni->GetArrayLength(array);
                if (n > 0 && n <= 768 * 1024) {
                    QByteArray bytes(n, '\0');
                    jni->GetByteArrayRegion(array, 0, n, reinterpret_cast<jbyte *>(bytes.data()));
                    wire_.sendFrame(bytes);
                }
            }
        }
    }
#else
    if (state_ == "pointerSharing" && !windows_.pointerActive()) { stop(); return; }
    if (state_ == "sharing") {
        const auto frame = windows_.frame();
        if (frame.isNull()) { stop(); return; }
        QByteArray jpeg;
        QBuffer out(&jpeg);
        if (out.open(QIODevice::WriteOnly) && frame.save(&out, "JPEG", 65)) wire_.sendFrame(jpeg);
    }
#endif
}

void DeviceCompanion::audioTick() {
    if (state_ != "audioSharing" || granted_ != Policy::Audio) { stop(); return; }
#ifdef Q_OS_ANDROID
    if (QJniObject::callStaticMethod<jint>(playback, "state", "(J)I", jlong(audioSession_)) != 2) { stop(); return; }
    const auto frame = QJniObject::callStaticObjectMethod(activity, "readDevicePlayback", "(J)[B", jlong(audioSession_));
    if (!frame.isValid()) return;
    QJniEnvironment jni;
    const auto data = frame.object<jbyteArray>();
    const auto n = jni->GetArrayLength(data);
    if (n != 3840) { stop(); return; }
    QByteArray pcm(n, char(0));
    jni->GetByteArrayRegion(data, 0, n, reinterpret_cast<jbyte *>(pcm.data()));
    (void)wire_.sendPlayback(pcm, 48000, 2);
#else
    if (Win::lockState() != Win::LockState::Unlocked) { stop(); return; }
    for (int i = 0; i < 3; ++i) {
        Nearline::WindowsPlaybackCapture::Packet packet;
        using Read = Nearline::WindowsPlaybackCapture::Read;
        const auto result = audioCapture_.read(packet);
        if (result == Read::NoData) break;
        if (result != Read::Packet) { stop(); return; }
        const auto format = audioCapture_.format();
        (void)wire_.sendPlayback(packet.pcm16le, format.sampleRate, format.channels);
    }
#endif
}

void DeviceCompanion::playAudio(const QByteArray &pcm, int rate, int channels) {
    if (state_ != "audioListening" || granted_ != Policy::Audio) return;
    if (!audioSink_) {
        const auto output = QMediaDevices::defaultAudioOutput();
        QAudioFormat format;
        format.setSampleRate(rate);
        format.setChannelCount(channels);
        format.setSampleFormat(QAudioFormat::Int16);
        if (output.isNull() || !output.isFormatSupported(format)) {
            stop();
            setState("idle", tr("This audio output does not support the sender’s playback format."));
            return;
        }
        audioSink_ = std::make_unique<QAudioSink>(output, format);
        audioSink_->setBufferSize(rate * channels * 2 / 8);
        audioOutput_ = audioSink_->start();
    }
    if (!audioOutput_ || audioSink_->format().sampleRate() != rate || audioSink_->format().channelCount() != channels) {
        stop(); return;
    }
    if (audioSink_->bytesFree() >= pcm.size()) (void)audioOutput_->write(pcm);
}

void DeviceCompanion::receive(quint32 cap, const QJsonObject &args) {
    if (state_ == "pointerSharing" && cap == Policy::Pointer && granted_ == Policy::Pointer) {
        const auto kind = args.value("kind").toString();
        if (!windows_.pointerActive()) { stop(); return; }
        if (kind == "move" && args.size() == 3)
            (void)windows_.pointerMove(args.value("dx").toInt(121), args.value("dy").toInt(121));
        else if (kind == "click" && args.size() == 2 && args.value("right").isBool())
            (void)windows_.pointerClick(args.value("right").toBool());
        else if (kind == "scroll" && args.size() == 2)
            (void)windows_.pointerScroll(args.value("steps").toInt(5));
        return;
    }
    if (state_ != "sharing" || cap != Policy::Control || !(granted_ & Policy::Control)) return;
    const auto kind = args.value("kind").toString();
#ifdef Q_OS_ANDROID
    if (kind == "tap")
        (void)QJniObject::callStaticMethod<jboolean>(input, "tap", "(JDD)Z",
            jlong(androidSession_), jdouble(args.value("x").toDouble(-1)), jdouble(args.value("y").toDouble(-1)));
#else
    if (kind == "tap") (void)windows_.click(args.value("x").toDouble(-1), args.value("y").toDouble(-1), Win::Button::Left);
    else if (kind == "key") {
        const int index = args.value("index").toInt(-1);
        if (index >= 0 && index <= int(Win::Key::PageDown)) (void)windows_.key(static_cast<Win::Key>(index));
    } else if (kind == "text") (void)windows_.text(args.value("text").toString().left(160));
#endif
}

bool DeviceCompanion::touchpadMove(int dx, int dy) {
    return state_ == "touchpad" && (dx || dy) && dx >= -120 && dx <= 120 && dy >= -120 && dy <= 120
        && wire_.sendInput(Policy::Pointer, {{"kind", "move"}, {"dx", dx}, {"dy", dy}});
}

bool DeviceCompanion::touchpadClick(bool right) {
    return state_ == "touchpad" && wire_.sendInput(Policy::Pointer, {{"kind", "click"}, {"right", right}});
}

bool DeviceCompanion::touchpadScroll(int steps) {
    return state_ == "touchpad" && steps && steps >= -4 && steps <= 4
        && wire_.sendInput(Policy::Pointer, {{"kind", "scroll"}, {"steps", steps}});
}

bool DeviceCompanion::tap(double x, double y) {
    return controlling() && std::isfinite(x) && std::isfinite(y) && x >= 0 && x <= 1 && y >= 0 && y <= 1
        && wire_.sendInput(Policy::Control, {{"kind", "tap"}, {"x", x}, {"y", y}});
}

bool DeviceCompanion::key(int index) {
    return controlling() && !androidTarget_ && index >= 0 && index <= int(Win::Key::PageDown)
        && wire_.sendInput(Policy::Control, {{"kind", "key"}, {"index", index}});
}

bool DeviceCompanion::typeText(const QString &text) {
    return controlling() && !androidTarget_ && !text.isEmpty() && text.size() <= 160
        && wire_.sendInput(Policy::Control, {{"kind", "text"}, {"text", text}});
}

bool DeviceCompanion::requestStorage(const QString &id) {
    return startSession(id, Policy::Storage);
}

void DeviceCompanion::approveStorageFolder(const QUrl &folder) {
    if (state_ != "chooseStorageFolder" || !requestedStorage() || !folder.isLocalFile()) return;
    if (Win::lockState() != Win::LockState::Unlocked) { stop(); return; }
    beginStorageHost(folder.toLocalFile(), 0);
}

void DeviceCompanion::beginStorageHost(const QString &folder, qint64 android) {
    if (!requestedStorage() || state_ == "storageOpening") return;
    setState("storageOpening", tr("Opening the locally selected folder…"));
    const auto host = storageHost_;
    const auto epoch = storageEpoch_;
    const auto self = QPointer<DeviceCompanion>(this);
    QMetaObject::invokeMethod(storageWorker_, [host, epoch, self, folder, android] {
        const auto opened = host->begin(folder, android);
        if (!self) return;
        QMetaObject::invokeMethod(self.data(), [self, epoch, opened] {
            if (!self || self->storageEpoch_ != epoch || self->state_ != "storageOpening") return;
#ifdef Q_OS_WIN
            if (Win::lockState() != Win::LockState::Unlocked) { self->stop(); return; }
#endif
            if (!opened || !self->wire_.approveLocally(Policy::Storage)) {
                self->stop();
                self->setState("idle", tr("This folder is unavailable. On Windows choose a private subfolder in Desktop, Documents, or Downloads on a fixed NTFS drive."));
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void DeviceCompanion::serveStorage(const QJsonObject &request) {
    if (state_ != "storageSharing" || granted_ != Policy::Storage || storageServing_) { stop(); return; }
#ifdef Q_OS_WIN
    if (Win::lockState() != Win::LockState::Unlocked) { stop(); return; }
#elif defined(Q_OS_ANDROID)
    if (QJniObject::callStaticMethod<jint>(activity, "deviceStorageState", "(J)I", jlong(storageAndroidSession_)) != 2) { stop(); return; }
#endif
    storageServing_ = true;
    const auto host = storageHost_;
    const auto epoch = storageEpoch_;
    const auto self = QPointer<DeviceCompanion>(this);
    QMetaObject::invokeMethod(storageWorker_, [host, epoch, self, request] {
        auto response = host->command(request);
        if (!self) return;
        QMetaObject::invokeMethod(self.data(), [self, epoch, response = std::move(response)] {
            if (!self || self->storageEpoch_ != epoch || self->state_ != "storageSharing") return;
            self->storageServing_ = false;
#ifdef Q_OS_WIN
            if (Win::lockState() != Win::LockState::Unlocked) { self->stop(); return; }
#endif
            if (!self->wire_.sendStorageReply(response)) self->stop();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

bool DeviceCompanion::sendStorage(const QString &action, const QJsonObject &args) {
    if (state_ != "storageBrowsing" || !storageAction_.isEmpty()) return false;
    auto request = args;
    request.insert("action", action);
    if (!wire_.sendStorageRequest(request)) { stop(); return false; }
    storageAction_ = action;
    storageRequestAge_.start();
    emit changed();
    return true;
}

void DeviceCompanion::storageRefresh() { sendStorage("list"); }
void DeviceCompanion::storageEnter(const QString &name) { sendStorage("enter", {{"name", name}}); }
void DeviceCompanion::storageBack() { sendStorage("back"); }
void DeviceCompanion::storageCreateFolder(const QString &name) { sendStorage("mkdir", {{"name", name}}); }
void DeviceCompanion::storageRemove(const QString &name) { sendStorage("remove", {{"name", name}}); }

void DeviceCompanion::storageDownload(const QString &name) {
    if (state_ != "storageBrowsing" || storageBusy() || name.isEmpty() || name.size() > 180
        || name == "." || name == ".." || name.contains(u'/') || name.contains(u'\\')
        || name.contains(u':') || name.contains(QChar(0))) return;
    auto base = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
#ifdef Q_OS_ANDROID
    // App-owned downloads remain separate from the remote folder. No Android
    // broad storage permissions are needed for an explicit saved copy.
    base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
#endif
    const auto dir = QDir(base).filePath("Nearline linked downloads");
    if (base.isEmpty() || !QDir().mkpath(dir)) {
        setState("storageBrowsing", tr("The download folder is unavailable on this device.")); return;
    }
    const auto path = QDir(dir).filePath(name);
    if (QFileInfo::exists(path)) {
        setState("storageBrowsing", tr("A download with that name already exists. It wasn’t overwritten.")); return;
    }
    auto output = std::make_unique<QTemporaryFile>(QDir(dir).filePath(".nearline-part-XXXXXX"));
    if (!output->open()) {
        setState("storageBrowsing", tr("Could not save an incoming download.")); return;
    }
    storageDownload_ = std::move(output);
    storageDestination_ = path;
    if (!sendStorage("read-open", {{"name", name}})) storageDownload_.reset();
}

void DeviceCompanion::storageUpload(const QUrl &source) {
    if (state_ != "storageBrowsing" || storageBusy()) return;
    const auto path = source.isLocalFile() ? source.toLocalFile()
#ifdef Q_OS_ANDROID
        : source.scheme() == "content" ? source.toString(QUrl::FullyEncoded)
#endif
        : QString();
    QString name = QFileInfo(path).fileName();
#ifdef Q_OS_ANDROID
    if (source.scheme() == "content") {
        const auto uri = QJniObject::fromString(path);
        name = QJniObject::callStaticObjectMethod(activity, "documentName",
            "(Ljava/lang/String;)Ljava/lang/String;", uri.object<jstring>()).toString();
    }
#endif
    if (path.isEmpty() || name.isEmpty() || name.size() > 180) return;
    auto input = std::make_unique<QFile>(path);
    if (!input->open(QIODevice::ReadOnly) || input->size() < 0 || input->size() > LinkedStorageHost::FileLimit) {
        setState("storageBrowsing", tr("Choose a readable file up to 64 MiB."));
        return;
    }
    storageRemaining_ = input->size();
    storageUpload_ = std::move(input);
    if (!sendStorage("write-open", {{"name", name}, {"size", double(storageRemaining_)}})) storageUpload_.reset();
}

void DeviceCompanion::nextUpload() {
    if (!storageUpload_) { stop(); return; }
    if (!storageRemaining_) {
        if (!storageUpload_->atEnd()) { stop(); return; }
        sendStorage("write-close");
        return;
    }
    const auto data = storageUpload_->read(qMin<qint64>(LinkedStorageHost::Chunk, storageRemaining_));
    if (data.isEmpty()) { stop(); return; }
    storageRemaining_ -= data.size();
    sendStorage("write", {{"data", QString::fromLatin1(data.toBase64())}});
}

void DeviceCompanion::receiveStorage(const QJsonObject &response) {
    if (state_ != "storageBrowsing" || storageAction_.isEmpty()) { stop(); return; }
    const auto action = storageAction_;
    storageAction_.clear();
    if (!response.value("ok").toBool()) {
        const bool streaming = action == "read" || action == "write" || action == "write-close";
        storageUpload_.reset(); storageDownload_.reset();
        if (streaming) {
            stop();
            setState("idle", tr("Transfer stopped because the shared folder became unavailable."));
        } else setState("storageBrowsing", tr("The shared device could not complete that operation."));
        return;
    }
    if (action == "list" || action == "enter" || action == "back") {
        const auto rows = response.value("rows").toArray();
        if (rows.size() > 120) { stop(); return; }
        storageRows_ = rows.toVariantList();
        storageLocation_ = response.value("location").toString().left(2300);
        storageCanGoBack_ = response.value("back").toBool();
        if (response.value("truncated").toBool())
            setState("storageBrowsing", tr("This preview shows up to 120 entries per folder."));
    } else if (action == "read-open") {
        storageRemaining_ = response.value("size").toInteger(-1);
        if (storageRemaining_ < 0 || storageRemaining_ > LinkedStorageHost::FileLimit) { stop(); return; }
        sendStorage("read");
    } else if (action == "read") {
        const auto data = QByteArray::fromBase64Encoding(response.value("data").toString().toLatin1(),
                                            QByteArray::AbortOnBase64DecodingErrors);
        const auto done = response.value("done").toBool();
        if (!data || !storageDownload_ || data.decoded.size() > LinkedStorageHost::Chunk
            || data.decoded.size() > storageRemaining_ || (data.decoded.isEmpty() && !done)
            || storageDownload_->write(data.decoded) != data.decoded.size()) { stop(); return; }
        storageRemaining_ -= data.decoded.size();
        if (done) {
            if (storageRemaining_ != 0 || !storageDownload_->flush() || !storageDownload_->rename(storageDestination_)) {
                stop();
                setState("idle", tr("Download not saved. An existing file was not overwritten."));
                return;
            }
            storageDownload_->setAutoRemove(false);
            storageDownload_.reset();
            setState("storageBrowsing", tr("Saved to %1").arg(QDir::toNativeSeparators(storageDestination_)));
        } else sendStorage("read");
    } else if (action == "write-open" || action == "write") {
        nextUpload();
    } else if (action == "write-close" || action == "mkdir" || action == "remove") {
        storageUpload_.reset();
        storageRefresh();
    }
    emit changed();
}

void DeviceCompanion::resetStorage() {
    ++storageEpoch_;
#ifdef Q_OS_ANDROID
    if (requestedStorage() && storageAndroidSession_)
        QJniObject::callStaticMethod<void>(activity, "stopDeviceStorage", "(J)V", jlong(storageAndroidSession_));
#endif
    storageServing_ = storageCanGoBack_ = false;
    storageRows_.clear(); storageAction_.clear(); storageLocation_.clear(); storageDestination_.clear();
    storageRemaining_ = 0;
    storageDownload_.reset(); storageUpload_.reset();
    storageAge_.invalidate(); storageRequestAge_.invalidate();
    auto host = storageHost_;
    if (storageWorker_ && storageThread_.isRunning())
        QMetaObject::invokeMethod(storageWorker_, [host] { host->stop(); }, Qt::QueuedConnection);
}
