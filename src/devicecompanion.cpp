#include "devicecompanion.h"
#include "accountclient.h"
#include "peerhub.h"

#include <QBuffer>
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
constexpr auto projection = "com/saeed/nearlinechat/NearlineProjection";
#endif
}

DeviceCompanion::DeviceCompanion(AccountClient *store, PeerHub *mesh, QObject *parent)
    : QObject(parent), account_(store), peerHub_(mesh), wire_(store) {
    tick_.setInterval(160);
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
        if (caps == Policy::Pointer) {
            if (!Win::supported() || type != "phone") { stop(); return; }
            setState("offer", tr("%1 wants to use this PC’s mouse. No screen will be shared.").arg(name));
            return;
        }
        if (!(caps & Policy::Screen)) { stop(); return; }
        setState("offer", caps & Policy::Control
            ? tr("%1 is requesting to see this screen and send input.").arg(name)
            : tr("%1 is requesting to see this screen.").arg(name));
    });
    connect(&wire_, &DeviceSessionWire::sessionStarted, this, [this](quint32 caps, bool producing) {
        granted_ = caps;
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
    connect(&wire_, &DeviceSessionWire::sessionStopped, this, [this] {
#ifdef Q_OS_ANDROID
        if (androidSession_) QJniObject::callStaticMethod<void>(input, "revoke", "(J)V", jlong(androidSession_));
        if (androidSession_) QJniObject::callStaticMethod<void>(activity, "stopDeviceScreen", "(J)V", jlong(androidSession_));
#endif
        androidWantsControl_ = androidStarted_ = androidTarget_ = false;
        androidApprovalAge_.invalidate();
        windows_.stop();
        requested_ = granted_ = 0;
        imageUrl_.clear();
        emit frameChanged();
        setState("idle", tr("Device session ended."));
    });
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

bool DeviceCompanion::startViewing(const QString &id, bool control) {
    return startSession(id, Policy::Screen | (control ? quint32(Policy::Control) : 0));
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
    if (!windows_.start(true, allowControl, false)
            || !wire_.approveLocally(Policy::Screen | (allowControl ? quint32(Policy::Control) : 0))) stop();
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
