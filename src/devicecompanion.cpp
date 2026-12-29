#include "diagnostics.h"
#include "devicecompanion.h"
#include "explorerstorageprotocol.h"
#include "linkedfoldercompare.h"
#include "localpairing.h"
#include "peerhub.h"
#include "trusteddeviceaccess.h"
#include "microphoneaccess.h"
#include "systemmicformat.h"
#include "systemmicwindows.h"
#include <QDesktopServices>

#include <QBuffer>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QStandardPaths>
#include <QClipboard>
#include <QMimeData>
#include <QDrag>
#include <QTemporaryDir>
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
#include <algorithm>
#include <utility>
#ifdef Q_OS_WIN
#include "windowsvirtualfile.h"
#include "windowsvirtualstream.h"
#include <QEventLoop>
#include <QScopedValueRollback>
#include <QUuid>
#include <windows.h>
#include <ole2.h>
#endif
#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#include <functional>
#endif

using DiagnosticCode = NearlineDiagnostics::Code;
using NearlineDiagnostics::withCode;

namespace {
using Win = NearlineDeviceSession::WindowsDeviceControl;
using LockState = NearlineDeviceLock::State;
constexpr int activeToolTickMs = 160;
constexpr int lockPollMs = 1400;
#ifdef Q_OS_ANDROID
constexpr auto activity = "com/saeed/nearlinechat/NearlineActivity";
constexpr auto lockAdmin = "com/saeed/nearlinechat/NearlineLockAdmin";
constexpr auto input = "com/saeed/nearlinechat/NearlineApprovedInput";
constexpr auto playback = "com/saeed/nearlinechat/NearlinePlaybackCapture";
constexpr auto callMicrophone = "com/saeed/nearlinechat/NearlineCallMicrophone";
constexpr auto storageApi = "com/saeed/nearlinechat/NearlineLinkedStorage";
constexpr auto projection = "com/saeed/nearlinechat/NearlineProjection";
#endif
}

#ifdef Q_OS_ANDROID
namespace {
// Used only on Qt's app thread. Android notification callbacks are queued there.
qint64 nextPlaybackListener = 0;
QHash<qint64, std::function<void(bool)>> playbackListeners;
}

extern "C" JNIEXPORT void JNICALL
Java_com_saeed_nearlinechat_NearlinePlaybackListening_listeningEnded(
    JNIEnv *, jclass, jlong session, jboolean failed) {
    auto *app = QCoreApplication::instance();
    if (!app) return;
    QMetaObject::invokeMethod(app, [session, failed] {
        auto ended = playbackListeners.take(qint64(session));
        if (ended) ended(failed);
    }, Qt::QueuedConnection);
}

void DeviceCompanion::stopPlaybackListening() {
    const auto session = std::exchange(playbackListeningSession_, qint64(0));
    if (!session) return;
    playbackListeners.remove(session);
    QJniObject::callStaticMethod<void>(activity, "stopPlaybackListening", "(J)V", jlong(session));
}
#endif

namespace {
using SessionFailure = DeviceSessionWire::Failure;
QString requestedToolLabel(quint32 capabilities) {
    using Policy = NearlineDeviceAccess::Policy;
    if (capabilities & Policy::Pointer) return DeviceCompanion::tr("Phone touchpad");
    if (capabilities & Policy::Control) return DeviceCompanion::tr("Remote control");
    switch (capabilities) {
    case Policy::Screen: return DeviceCompanion::tr("Screen viewer");
    case Policy::Clipboard: return DeviceCompanion::tr("Clipboard sync");
    case Policy::Audio: return DeviceCompanion::tr("Playback audio");
    case Policy::Lock: return DeviceCompanion::tr("Device lock");
    case Policy::Storage: return DeviceCompanion::tr("Device storage");
    case Policy::ExtendedDisplay: return DeviceCompanion::tr("Extended display");
    case Policy::Shutdown: return DeviceCompanion::tr("Shut down PC");
    case Policy::SystemMic: return DeviceCompanion::tr("Phone microphone");
    default: return DeviceCompanion::tr("Device Tools");
    }
}
QString sessionFailureText(SessionFailure failure, bool receiving = false, quint32 capabilities = 0) {
    QString text;
    switch (failure) {
    case SessionFailure::None: return DeviceCompanion::tr("Device session ended.");
    case SessionFailure::NotReady: text = DeviceCompanion::tr("Open Nearline on the other device and enable linked-device requests."); break;
    case SessionFailure::NotReachable: text = DeviceCompanion::tr("The paired device could not be reached in Nearby."); break;
    case SessionFailure::UpdateBoth: text = DeviceCompanion::tr("Update Nearline on both devices to use Device Connections."); break;
    case SessionFailure::Identity: text = DeviceCompanion::tr("This Nearby device does not match the saved pairing."); break;
    case SessionFailure::Socket: text = DeviceCompanion::tr("Could not open the Nearby connection."); break;
    case SessionFailure::RemoteUnavailable: text = DeviceCompanion::tr("The other device stopped accepting linked-device requests."); break;
    case SessionFailure::Busy: text = DeviceCompanion::tr("A device session is already open. Stop it and try again."); break;
    case SessionFailure::ClosedBeforeApproval: text = DeviceCompanion::tr("The connection closed before the request was approved."); break;
    case SessionFailure::ClosedAfterApproval: text = DeviceCompanion::tr("The connection to the linked device was interrupted."); break;
    case SessionFailure::TimedOut: text = DeviceCompanion::tr("The device request timed out."); break;
    case SessionFailure::Declined: text = DeviceCompanion::tr("The other device declined the request."); break;
    case SessionFailure::Backgrounded: text = DeviceCompanion::tr("Keep Nearline open on the other device and retry."); break;
    case SessionFailure::Protocol: text = DeviceCompanion::tr("Nearline could not read the device session response."); break;
    case SessionFailure::Tls: text = DeviceCompanion::tr("Nearline could not verify the encrypted connection."); break;
    case SessionFailure::Send: text = DeviceCompanion::tr("Nearline could not send the device session response."); break;
    case SessionFailure::CapabilityUnavailable: text = DeviceCompanion::tr("The requested feature is unavailable on this device."); break;
    case SessionFailure::LockPermission: text = DeviceCompanion::tr("Enable Android lock permission on the phone first."); break;
    case SessionFailure::NoExtendedDisplay: text = DeviceCompanion::tr("Windows did not find an existing extended display."); break;
    case SessionFailure::PermissionNotConfigured:
        text = receiving ? DeviceCompanion::tr("This device has no saved tool permissions for the requesting device. Open Device Settings and save access once.")
                         : DeviceCompanion::tr("The other device hasn’t set tool permissions for this pairing. Open Device Settings there and save access once.");
        break;
    case SessionFailure::PermissionDisabled:
        text = (receiving
            ? DeviceCompanion::tr("This device blocked a %1 request. To allow it, select the requesting device in Device Tools and open Edit access to this device.")
            : DeviceCompanion::tr("The other device blocked your %1 request. On that device, select this device in Device Tools and open Edit access to this device.")).arg(requestedToolLabel(capabilities));
        break;
    case SessionFailure::PlatformPermission:
        text = receiving ? DeviceCompanion::tr("This device’s operating system did not grant the required access. Check this device’s system permissions.")
                         : DeviceCompanion::tr("The operating system did not grant the required access on the other device.");
        break;
    case SessionFailure::DisplaySelectionRequired:
        text = receiving ? DeviceCompanion::tr("Choose an extended display in this PC’s saved access settings first.")
                         : DeviceCompanion::tr("Choose an extended display in the other PC’s saved access settings first.");
        break;
    case SessionFailure::SystemMicOutputRequired: text = DeviceCompanion::tr("Choose a verified VB-CABLE playback output on the PC in this phone’s Device Connections permissions."); break;
    case SessionFailure::WindowsPlaybackNeedsUnlockedPc: text = DeviceCompanion::tr("Unlock the Windows PC, then try Playback Audio again."); break;
    case SessionFailure::WindowsPlaybackNoOutput: text = DeviceCompanion::tr("Windows has no usable playback output for this session. Choose an active output in the paired device’s access settings or in Windows Sound settings."); break;
    case SessionFailure::WindowsPlaybackCaptureFailed: text = DeviceCompanion::tr("Windows could not capture playback audio. Check that sound plays through the selected Windows output, then try again."); break;
    case SessionFailure::AndroidPlaybackPermission: text = DeviceCompanion::tr("Open Nearline on the phone and retry. On the phone, allow screen casting and microphone access when asked."); break;
    case SessionFailure::SharedAudioOutputConflict: text = DeviceCompanion::tr("Playback Audio and Phone Microphone cannot use the same Windows output at once. On the PC, pick a separate Windows playback output in this phone’s access settings, then route the call’s speaker to that output."); break;
    case SessionFailure::PairingRemoved: text = DeviceCompanion::tr("The connection ended because the pairing is no longer valid."); break;
    }
    return withCode(static_cast<DiagnosticCode>(int(failure)), text);
}
} // namespace

DeviceCompanion::DeviceCompanion(LocalPairing *store, PeerHub *mesh, QObject *parent)
    : DeviceCompanion(store, mesh, Lane::Tools, parent) {}

DeviceCompanion::DeviceCompanion(LocalPairing *store, PeerHub *mesh, Lane lane, QObject *parent)
    : QObject(parent), pairing_(store), peerHub_(mesh), lane_(lane),
      wire_(store, mesh, lane == Lane::Tools), lockProbeWire_(store, mesh) {
    if (lane_ == Lane::Tools) {
        playbackLane_.reset(new DeviceCompanion(store, mesh, Lane::Playback, this));
        microphoneLane_.reset(new DeviceCompanion(store, mesh, Lane::Microphone, this));
        wire_.setAudioLanes(&playbackLane_->wire_, &microphoneLane_->wire_);
        storageLane_.reset(new DeviceCompanion(store, mesh, Lane::Storage, this));
        wire_.setStorageLane(&storageLane_->wire_);
        connect(storageLane_.get(), &DeviceCompanion::changed, this, &DeviceCompanion::changed);
        connect(playbackLane_.get(), &DeviceCompanion::changed, this, &DeviceCompanion::changed);
        connect(microphoneLane_.get(), &DeviceCompanion::changed, this, &DeviceCompanion::changed);
        wire_.setLockStateProvider([] { return localLockState(); });
        connect(&lockProbeWire_, &DeviceSessionWire::lockStateReceived, this, [this](LockState state) {
            rememberLockState(lockProbeId_, lockProbeRoute_, state);
        });
        connect(&lockProbeWire_, &DeviceSessionWire::lockProbeFinished, this, [this] {
            lockProbeId_.clear();
            lockProbeRoute_.clear();
        });
    }
    if (lane_ == Lane::Storage) {
        storageWorker_ = new QObject;
        storageWorker_->moveToThread(&storageThread_);
        connect(&storageThread_, &QThread::finished, storageWorker_, &QObject::deleteLater);
        storageHost_ = std::make_shared<LinkedStorageHost>();
        storageThread_.start();
        connect(&wire_, &DeviceSessionWire::storageRequestReceived, this, &DeviceCompanion::serveStorage);
        connect(&wire_, &DeviceSessionWire::storageReplyReceived, this, &DeviceCompanion::receiveStorage);
    }
    if (lane_ == Lane::Tools) {
        // Clipboards are sent explicitly via the separate LinkedClipboard lane.
        clipboardEnabled_ = QSettings().value(QStringLiteral("linkedDevices/syncClipboardText"), false).toBool();
    }
    tick_.setInterval(activeToolTickMs);
    audioTimer_.setInterval(15);
    audioTimer_.setTimerType(Qt::PreciseTimer);
    connect(&audioTimer_, &QTimer::timeout, this, &DeviceCompanion::audioTick);
    connect(&wire_, &DeviceSessionWire::playbackReceived, this, &DeviceCompanion::playAudio);
    connect(&wire_, &DeviceSessionWire::systemMicReceived, this, &DeviceCompanion::playSystemMic);
    connect(&micDevices_, &QMediaDevices::audioOutputsChanged, this, [this] {
        if (state_ == "systemMicReceiving") {
            const auto cables = NearlineSystemMic::cablePlaybackDevices();
            if (std::none_of(cables.cbegin(), cables.cend(), [this](const QAudioDevice &device) {
                    return device.id() == systemMicEndpoint_;
                })) failSystemMic(DiagnosticCode::SystemMicCableInterrupted,
                    tr("The selected VB-CABLE output was removed or disabled on this PC. Check Sound settings and retry."));
        }
        emit systemMicOutputsChanged();
    });
    connect(&tick_, &QTimer::timeout, this, &DeviceCompanion::tick);
    wantsListener_ = true;
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
#ifdef Q_OS_ANDROID
        if (state != Qt::ApplicationActive && (state_ == "touchpad" || state_ == "systemMicSending"
            || (state_ == "connecting" && (requestedPointer() || requested_ == Policy::SystemMic)))) stop();
        if (lane_ == Lane::Tools && state == Qt::ApplicationActive) refreshAndroidInputState();
#endif
        if (lane_ != Lane::Tools) return;
        if (state == Qt::ApplicationActive) {
            lockPollAge_.invalidate();
            pollLockStates();
        } else {
            lockProbeWire_.stop();
        }
        updateToolTick();
    });
    if (lane_ == Lane::Tools) {
        connect(mesh, &PeerHub::peersChanged, this, &DeviceCompanion::changed);
        connect(mesh, &PeerHub::activeChanged, this, &DeviceCompanion::refreshIncomingListener);
        connect(store, &LocalPairing::changed, this, &DeviceCompanion::refreshIncomingListener);
        // Initial readiness is checked after the constructor wires session callbacks.
        QTimer::singleShot(0, this, [this] {
            refreshIncomingListener();
#ifdef Q_OS_ANDROID
            refreshAndroidInputState();
#endif
        });
    }
    connect(store, &LocalPairing::changed, this, &DeviceCompanion::refreshTrustedAccess);
    refreshTrustedAccess();
    connect(&wire_, &DeviceSessionWire::incomingOffer, this, [this](const QString &id, quint32 caps) {
        if (!wantsListener_) { wire_.refuse(SessionFailure::RemoteUnavailable); return; }
        if (state_ == "systemMicPermission") { wire_.refuse(SessionFailure::Busy); return; }
        if (!supported() || caps == Policy::WakeSetup) {
            wire_.refuse(SessionFailure::CapabilityUnavailable); return;
        }
        const int permission = accessPermissions(id);
        if (permission < 0) { wire_.refuse(SessionFailure::PermissionNotConfigured); return; }
        if (!NearlineDeviceAccess::allowed(permission, caps)) {
            wire_.refuse(SessionFailure::PermissionDisabled); return;
        }
        if (caps != Policy::Shutdown && localLockState() != LockState::Unlocked) {
#ifdef Q_OS_WIN
            if (caps == Policy::Audio) {
                wire_.refuse(SessionFailure::WindowsPlaybackNeedsUnlockedPc); return;
            }
#endif
            wire_.refuse(SessionFailure::CapabilityUnavailable); return;
        }
#ifdef Q_OS_ANDROID
        if (((caps & (Policy::Screen | Policy::Audio)) || (caps == Policy::Storage
                && !QJniObject::callStaticMethod<jboolean>(storageApi, "systemAllowed", "()Z")))
                && QGuiApplication::applicationState() != Qt::ApplicationActive) {
            wire_.refuse(SessionFailure::Backgrounded); return;
        }
        if ((caps & Policy::Control) &&
                !QJniObject::callStaticMethod<jboolean>(input, "controlEnabled", "()Z")) {
            wire_.refuse(SessionFailure::PlatformPermission); return;
        }
        if (caps == Policy::Lock) {
            const auto context = QNativeInterface::QAndroidApplication::context();
            if (!context.isValid() || !QJniObject::callStaticMethod<jboolean>(lockAdmin, "allowed",
                    "(Landroid/content/Context;)Z", context.object<jobject>())) {
                wire_.refuse(SessionFailure::LockPermission); return;
            }
        }
#endif
        QString type;
        for (const auto &device : pairing_->devices()) {
            const auto row = device.toMap();
            if (row.value("device_id").toString() == id) { type = row.value("device_type").toString(); break; }
        }
        if (((caps & Policy::Pointer) || caps == Policy::Clipboard || caps == Policy::ExtendedDisplay)
                && (!Win::supported() || type != "phone")) {
            wire_.refuse(SessionFailure::CapabilityUnavailable); return;
        }
        if ((caps == Policy::Shutdown || caps == Policy::SystemMic) && (!Win::supported() || type != "phone")) {
            wire_.refuse(SessionFailure::CapabilityUnavailable); return;
        }
        incomingTrustedSession_ = true;
        incomingTrustedPermissions_ = quint32(permission);
        requested_ = caps;
        requestedDevice_ = id;
        // Never emit an interactive Nearline offer: the persisted, explicit
        // owner grant is the approval. OS prompts are still started normally.
        state_ = QStringLiteral("offer");
        updateToolTick();
        if (caps == Policy::Clipboard) {
            wire_.refuse(SessionFailure::PermissionDisabled);
        } else if (caps == Policy::SystemMic) {
            auto *tools = qobject_cast<DeviceCompanion *>(this->parent());
            const auto selected = accessSystemMicOutput(id);
            if (tools && tools->playbackLane_ && !selected.isEmpty()
                    && NearlineSystemMic::samePlaybackPath(tools->playbackLane_->audioCapture_.endpointId(), selected)) {
                wire_.refuse(SessionFailure::SharedAudioOutputConflict);
                return;
            }
            if (!startSystemMicCable(id)) { wire_.refuse(SessionFailure::SystemMicOutputRequired); return; }
            if (!wire_.approveLocally(Policy::SystemMic)) wire_.refuse(SessionFailure::CapabilityUnavailable);
        } else if (caps == Policy::Shutdown) {
            if (!wire_.approveLocally(Policy::Shutdown)) wire_.refuse(SessionFailure::CapabilityUnavailable);
        } else if (caps == Policy::ExtendedDisplay) {
            extendedDisplayOptions_ = Win::extendedDisplays();
            if (extendedDisplayOptions_.isEmpty()) { wire_.refuse(SessionFailure::NoExtendedDisplay); return; }
            auto token = accessDisplay(id);
            if (token.isEmpty() && extendedDisplayOptions_.size() == 1)
                token = extendedDisplayOptions_.front().toMap().value("token").toString();
            if (token.isEmpty() || std::none_of(extendedDisplayOptions_.cbegin(), extendedDisplayOptions_.cend(), [&token](const auto &row) {
                        return row.toMap().value("token").toString() == token;
                    })) {
                wire_.refuse(SessionFailure::DisplaySelectionRequired); return;
            }
            approveExtendedDisplay(token);
        } else {
            approve(!(caps & Policy::Screen) || (caps & Policy::Control));
        }
    });
    connect(&wire_, &DeviceSessionWire::sessionStarted, this, [this](quint32 caps, bool producing) {
        granted_ = caps;
        if (caps == Policy::Storage) {
            storageAge_.start();
            setState(producing ? "storageSharing" : "storageBrowsing",
                       producing ? tr("Local storage is shared. Stop ends access now.")
                                 : tr("Choose a drive or storage volume. Downloads are saved on this device."));
            if (!producing) {
                if (explorerRequested_) startExplorerWorker();
                else storageRefresh();
            }
            return;
        }
        if (caps == Policy::Audio) {
            audioTimer_.setInterval(producing ? 15 : 10);
            if (producing) audioTimer_.start();
            setState(producing ? "audioSharing" : "audioListening",
                     producing ? tr("Playback audio is shared. Stop ends the session.") : tr("Listening to playback audio. No screen or remote input."));
            return;
        }
        if (caps == Policy::SystemMic) {
            if (producing) {
                systemMicLastPacket_.start();
                setState("systemMicReceiving", tr("Phone microphone is routed only to the selected VB-CABLE. Choose CABLE Output in your Windows app."));
            } else {
                startSystemMicCapture();
            }
            return;
        }
        if (caps == Policy::Shutdown) {
            shutdownAge_.start();
            setState(producing ? "shutdownServing" : "shutdownWaiting", tr("Waiting for the shutdown request result…"));
            if (!producing && !wire_.sendShutdownRequest()) stop();
            return;
        }
        if (caps == Policy::Lock) {
            lockAge_.start();
            setState(producing ? "locking" : "waitingLock", tr("Waiting for the device to confirm it is locked…"));
            return;
        }
        if (caps & Policy::Pointer) {
            setState(producing ? "pointerSharing" : "touchpad", producing
                     ? tr("The linked phone is controlling the pointer. No screen is shared.")
                     : tr("Slide to move. Tap to click, hold to right-click, or slide with two fingers to scroll."));
            return;
        }
        if (caps == Policy::ExtendedDisplay) {
            setState(producing ? "sharing" : "viewing",
                     producing ? tr("Sharing the selected extended display, view only.")
                               : tr("Viewing the PC’s selected extended display. Drag a window onto it using the PC."));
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
    connect(&wire_, &DeviceSessionWire::lockResultReceived, this, [this](bool confirmed) {
        if (state_ != "waitingLock") return;
        if (confirmed) {
            const auto route = statusRoute(requestedDevice_);
            if (route.value("fingerprint").toByteArray() == wire_.peerFingerprint())
                rememberLockState(requestedDevice_, route, LockState::Locked);
        }
        stop();
        setState("idle", confirmed ? tr("The device confirmed that it is locked.")
                                   : withCode(DiagnosticCode::DeviceLockNotConfirmed, tr("The device did not confirm the lock.")));
    });
    connect(&wire_, &DeviceSessionWire::shutdownRequestReceived, this, [this] {
        if (state_ != "shutdownServing" || !incomingTrustedSession_
                || !NearlineDeviceAccess::allowed(accessPermissions(requestedDevice_), Policy::Shutdown)) {
            stop();
            return;
        }
        const bool submitted = Win::submitGracefulShutdown();
        if (!wire_.sendShutdownResult(submitted)) { stop(); return; }
        // Keep the result buffered through orderly TLS closure.
        wire_.endVoluntarily();
    });
    connect(&wire_, &DeviceSessionWire::shutdownResultReceived, this, [this](bool submitted) {
        if (state_ != "shutdownWaiting") return;
        const auto result = submitted
            ? tr("Windows accepted the shutdown request. Unsaved work may still block shutdown.")
            : withCode(DiagnosticCode::ShutdownNotAccepted, tr("Windows did not accept the shutdown request."));
        stop();
        setState("idle", result);
    });
    connect(&wire_, &DeviceSessionWire::sessionStopped, this, [this] {
        if (lane_ == Lane::Storage) resetStorage();
        audioTimer_.stop();
        resetSystemMic();
        audioCapture_.stop();
        playbackJitter_.reset();
        playbackClock_.invalidate();
        audioOutput_ = nullptr;
        audioSink_.reset();
#ifdef Q_OS_ANDROID
        stopPlaybackListening();
        if (requestedAudio() && audioSession_)
            QJniObject::callStaticMethod<void>(activity, "stopDevicePlayback", "(J)V", jlong(audioSession_));
#endif
#ifdef Q_OS_ANDROID
        if (androidSession_) QJniObject::callStaticMethod<void>(input, "revoke", "(J)V", jlong(androidSession_));
        if (androidSession_) QJniObject::callStaticMethod<void>(activity, "stopDeviceScreen", "(J)V", jlong(androidSession_));
#endif
        androidWantsControl_ = androidStarted_ = androidTarget_ = false;
        androidApprovalAge_.invalidate();
        extendedDisplayOptions_.clear();
        windows_.stop();
        const bool micWasActive = state_ == "systemMicSending" || state_ == "systemMicReceiving";
        const bool micWasReceiving = state_ == "systemMicReceiving";
        const bool waitingLock = requestedLock() && (state_ == "connecting" || state_ == "waitingLock");
        const auto lockMessage = state_ == "lockReported" ? message_ : QString();
        const bool waitingShutdown = requested_ == Policy::Shutdown && state_ == "shutdownWaiting" && !incomingTrustedSession_;
        lockAge_.invalidate();
        shutdownAge_.invalidate();
        requested_ = granted_ = 0;
        incomingTrustedPermissions_ = 0;
        incomingTrustedSession_ = false;
        requestedDevice_.clear();
        imageUrl_.clear();
        emit frameChanged();
        setState("idle", !lockMessage.isEmpty() ? lockMessage
                   : waitingShutdown ? withCode(DiagnosticCode::ShutdownNotConfirmed,
                       tr("No shutdown receipt was received. The PC may already be shutting down."))
                   : wire_.failure() != SessionFailure::None ? sessionFailureText(wire_.failure(), wire_.incoming(), wire_.finishedCapabilities())
                   : waitingLock ? withCode(DiagnosticCode::DeviceLockSessionEnded, tr("Lock was not confirmed. The request ended."))
                   : micWasActive ? (micWasReceiving
                         ? tr("Microphone session ended. If unexpected, check the phone's Device Tools for details.")
                         : tr("Microphone session ended. If unexpected, check the PC's Device Tools for details."))
                                 : sessionFailureText(SessionFailure::None));
    });
}

DeviceCompanion::~DeviceCompanion() {
#ifdef Q_OS_ANDROID
    stopPlaybackListening();
#endif
    lockProbeWire_.stop();
    wire_.stopListening();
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
    for (const auto &entry : pairing_->knownDevices()) {
        auto row = entry.toMap();
        const auto id = row.value("device_id").toString();
        if (id.isEmpty()) continue;
        QVariantMap route;
        for (const auto &candidate : routes) {
            const auto map = candidate.toMap();
            if (pairing_->verifiedPeer(map.value("fingerprint").toByteArray()) == id) {
                route = map; break;
            }
        }
        const bool onLan = !route.isEmpty();
        const auto lockState = remoteLockState(id, route);
        row["localSessionAvailable"] = onLan;
        if (row.value("device_disabled").toBool()) {
            row["localSessionHint"] = tr("This linked device is temporarily disabled.");
        } else if (!onLan) {
            using Route = PeerHub::NearbySessionFailure;
            const auto routeFailure = peerHub_->deviceSessionAvailability(id, row.value("fingerprint").toByteArray());
            const auto failure = routeFailure == Route::NotSupported ? SessionFailure::UpdateBoth
                : routeFailure == Route::NotReady ? SessionFailure::NotReady
                : routeFailure == Route::Identity ? SessionFailure::Identity : SessionFailure::NotReachable;
            row["localSessionHint"] = sessionFailureText(failure);
        }
        row["lockState"] = int(lockState);
        row["canRequestPhoneLock"] = row.value("device_type") == "phone"
            && NearlineDeviceLock::canRequest(lockState, onLan);
        row["savedAccessPermissions"] = accessPermissions(id);
        result.append(row);
    }
    return result;
}

void DeviceCompanion::setState(const QString &state, const QString &message) {
    state_ = state; message_ = message;
    updateToolTick();
    emit changed();
}

bool DeviceCompanion::enableIncoming() {
    if (!supported() || pairing_->devices().isEmpty()) {
        setState("idle", withCode(DiagnosticCode::LinkedDeviceRequired, tr("Pair a device in My Devices first. No online account is needed.")));
        return false;
    }
    wantsListener_ = true;
    if (playbackLane_) playbackLane_->wantsListener_ = true;
    if (microphoneLane_) microphoneLane_->wantsListener_ = true;
    if (storageLane_) storageLane_->wantsListener_ = true;
    refreshIncomingListener();
    updateToolTick();
    return true;
}

void DeviceCompanion::setClipboardEnabled(bool value) {
    if (clipboardEnabled_ == value) return;
    clipboardEnabled_ = value;
    QSettings().setValue(QStringLiteral("linkedDevices/syncClipboardText"), value);
    emit changed();
}

bool DeviceCompanion::startViewing(const QString &id, bool control) {
    quint32 caps = Policy::Screen | (control ? quint32(Policy::Control) : 0);
    return startSession(id, caps);
}

bool DeviceCompanion::requestExtendedDisplay(const QString &id) {
#ifdef Q_OS_ANDROID
    for (const auto &device : pairing_->devices()) {
        const auto row = device.toMap();
        if (row.value("device_id").toString() == id && row.value("device_type") == "pc")
            return startSession(id, Policy::ExtendedDisplay);
    }
#else
    Q_UNUSED(id)
#endif
    return false;
}

void DeviceCompanion::approveExtendedDisplay(const QString &token) {
    if (state_ != "offer" || !incomingTrustedSession_ || !requestedExtendedDisplay() || token.isEmpty()) return;
    bool listed = false;
    for (const auto &entry : extendedDisplayOptions_)
        listed |= entry.toMap().value("token").toString() == token;
    if (!listed || !windows_.startExtendedDisplay(token) || !wire_.approveLocally(Policy::ExtendedDisplay)) {
        wire_.refuse(SessionFailure::NoExtendedDisplay);
    }
}

QString DeviceCompanion::accessKey(const QString &id) const {
    for (const auto &entry : pairing_->knownDevices()) {
        const auto row = entry.toMap();
        const auto pin = row.value("fingerprint").toByteArray();
        if (row.value("device_id").toString() == id && pairing_->rememberedPeer(pin) == id)
            return NearlineDeviceAccess::key(NearlineSecurity::deviceFingerprint(), pin, id, pairing_->pairingScope(id));
    }
    return {};
}

int DeviceCompanion::pairingCapabilityMask() const {
    // Features needing a picked Windows endpoint/display are not pre-granted.
    // They can be enabled in the paired device settings after configuration.
#ifdef Q_OS_WIN
    if (!Win::supported()) return 0;
    quint32 grants = Policy::Screen | Policy::Control | Policy::Clipboard | Policy::Lock
        | Policy::Storage | Policy::Pointer | Policy::Shutdown | NearlineDeviceAccess::ControlPresentation;
    if (!QMediaDevices::audioOutputs().isEmpty()) grants |= Policy::Audio;
    return int(grants);
#elif defined(Q_OS_ANDROID)
    quint32 grants = Policy::Screen | Policy::Clipboard;
    const auto context = QNativeInterface::QAndroidApplication::context();
    if (QJniObject::callStaticMethod<jboolean>(input, "controlEnabled", "()Z")) grants |= Policy::Control;
    if (context.isValid() && QJniObject::callStaticMethod<jboolean>(lockAdmin, "allowed",
            "(Landroid/content/Context;)Z", context.object<jobject>())) grants |= Policy::Lock;
    if (QJniObject::callStaticMethod<jboolean>(storageApi, "systemAllowed", "()Z"))
        grants |= Policy::Storage | NearlineDeviceAccess::KeepStorageOnDarkDisplay;
    if (QJniObject::getStaticField<jint>("android/os/Build$VERSION", "SDK_INT") >= 29)
        grants |= Policy::Audio;
    return int(grants);
#else
    return 0;
#endif
}

int DeviceCompanion::accessPermissions(const QString &id) const {
    QSettings settings;
    const auto key = accessKey(id);
    if (key.isEmpty()) return -1;
    if (settings.contains(key)) return NearlineDeviceAccess::configured(settings, key);
    return pairing_->pairingPermissions(id);
}

void DeviceCompanion::refreshTrustedAccess() {
    QSet<QString> active;
    for (const auto &entry : pairing_->knownDevices()) {
        const auto key = accessKey(entry.toMap().value("device_id").toString());
        if (!key.isEmpty()) active.insert(key);
    }
    QSettings settings;
    for (const auto &key : trustedAccessKeys_ - active) {
        settings.remove(key);
        settings.remove(key + "-display");
        settings.remove(key + "-system-mic");
        settings.remove(key + "-playback-output");
    }
    trustedAccessKeys_ = active;
    const auto activeDevices = pairing_->devices();
    const auto stillPaired = [&activeDevices](const QString &id) {
        return id.isEmpty() || std::any_of(activeDevices.cbegin(), activeDevices.cend(), [&id](const QVariant &entry) {
            return entry.toMap().value("device_id").toString() == id;
        });
    };
    if (!stillPaired(requestedDevice_) || !stillPaired(systemMicPendingPeer_)) stop();
    emit changed();
}

bool DeviceCompanion::setAccessPermissions(const QString &id, int permissions) {
    if (permissions < 0 || (quint32(permissions) & ~NearlineDeviceAccess::Permissions)) return false;
    const auto key = accessKey(id);
    if (key.isEmpty()) return false;
    QSettings settings;
    settings.setValue(key, permissions);
    settings.sync();
    if (settings.status() != QSettings::NoError) return false;
    if (incomingTrustedSession_ && requestedDevice_ == id &&
            (incomingTrustedPermissions_ & ~(quint32(permissions) | NearlineDeviceAccess::ControlPresentation))) stop();
    for (auto *lane : {playbackLane_.get(), microphoneLane_.get(), storageLane_.get()}) {
        if (lane && lane->incomingTrustedSession_ && lane->requestedDevice_ == id
                && !NearlineDeviceAccess::allowed(permissions, lane->requested_)) lane->stop();
    }
    emit changed();
    return true;
}

QVariantList DeviceCompanion::availableExtendedDisplays() const { return Win::extendedDisplays(); }

QString DeviceCompanion::accessDisplay(const QString &id) const {
    const auto key = accessKey(id);
    return key.isEmpty() ? QString() : QSettings().value(key + "-display").toString();
}

bool DeviceCompanion::setAccessDisplay(const QString &id, const QString &token) {
    const auto key = accessKey(id);
    if (key.isEmpty()) return false;
    const auto available = availableExtendedDisplays();
    if (!token.isEmpty() && std::none_of(available.cbegin(), available.cend(), [&token](const auto &row) {
        return row.toMap().value("token").toString() == token;
    })) return false;
    QSettings settings;
    settings.setValue(key + "-display", token);
    settings.sync();
    if (settings.status() != QSettings::NoError) return false;
    if (incomingTrustedSession_ && requestedDevice_ == id && requestedExtendedDisplay()) stop();
    emit changed();
    return true;
}

QString DeviceCompanion::playbackState() const { return playbackLane_ ? playbackLane_->state() : QStringLiteral("idle"); }
QString DeviceCompanion::playbackMessage() const { return playbackLane_ ? playbackLane_->message() : QString{}; }
QString DeviceCompanion::microphoneState() const { return microphoneLane_ ? microphoneLane_->state() : QStringLiteral("idle"); }
QString DeviceCompanion::microphoneMessage() const { return microphoneLane_ ? microphoneLane_->message() : QString{}; }
void DeviceCompanion::stopPlayback() { if (playbackLane_) playbackLane_->stop(); }
void DeviceCompanion::stopMicrophone() { if (microphoneLane_) microphoneLane_->stop(); }

bool DeviceCompanion::requestAudio(const QString &id) {
    if (playbackLane_) return playbackLane_->requestAudio(id);
    if (lane_ != Lane::Playback || !wantsListener_) return false;
#ifdef Q_OS_ANDROID
    if (!supported() || state_ != "idle" || playbackListeningSession_) return false;
    const auto session = ++nextPlaybackListener;
    using Code = DiagnosticCode;
    if (!QJniObject::callStaticMethod<jboolean>(activity, "startPlaybackListening", "(J)Z", jlong(session))) {
        setState("idle", withCode(Code::AndroidPlaybackBackgroundUnavailable,
            tr("Android could not start background playback. Keep Nearline visible and try again.")));
        return false;
    }
    playbackListeningSession_ = session;
    playbackListeners.insert(session, [this, session](bool failed) {
        if (playbackListeningSession_ != session) return;
        stop();
        setState("idle", failed
            ? withCode(Code::AndroidPlaybackBackgroundUnavailable, tr("Android stopped the background playback service."))
            : tr("Playback audio stopped."));
    });
    if (startSession(id, Policy::Audio)) return true;
    stopPlaybackListening();
    return false;
#else
    return startSession(id, Policy::Audio);
#endif
}

LockState DeviceCompanion::localLockState() {
#ifdef Q_OS_ANDROID
    const auto context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) return LockState::Unknown;
    return NearlineDeviceLock::decode(QJniObject::callStaticMethod<jint>(lockAdmin, "state",
        "(Landroid/content/Context;)I", context.object<jobject>())).value_or(LockState::Unknown);
#elif defined(Q_OS_WIN)
    switch (Win::lockState()) {
    case Win::LockState::Locked: return LockState::Locked;
    case Win::LockState::Unlocked: return LockState::Unlocked;
    case Win::LockState::Unknown: break;
    }
#endif
    return LockState::Unknown;
}

QVariantMap DeviceCompanion::statusRoute(const QString &id) const {
    if (id.isEmpty()) return {};
    for (const auto &entry : peerHub_->deviceSessionRoutes()) {
        const auto route = entry.toMap();
        if (route.value("lockStateProbe").toBool()
            && pairing_->verifiedPeer(route.value("fingerprint").toByteArray()) == id) return route;
    }
    return {};
}

LockState DeviceCompanion::remoteLockState(const QString &id, const QVariantMap &route) const {
    const auto found = lockRecords_.constFind(id);
    if (route.isEmpty() || found == lockRecords_.cend() || !found->age.isValid()) return LockState::Unknown;
    return NearlineDeviceLock::visibleState(found->state, found->age.elapsed(), found->route == route);
}

void DeviceCompanion::rememberLockState(const QString &id, const QVariantMap &route, LockState state) {
    if (id.isEmpty() || route.isEmpty() || statusRoute(id) != route) return;
    const auto previous = remoteLockState(id, route);
    auto &record = lockRecords_[id];
    record.route = route;
    record.state = state;
    record.age.start();
    if (previous != state) emit changed();
}

void DeviceCompanion::watchLockStatus(bool watch) {
    if (watchLockStatus_ == watch) return;
    watchLockStatus_ = watch;
    lockPollAge_.invalidate();
    if (!watch) {
        lockProbeWire_.stop();
        lockRecords_.clear();
        emit changed();
    } else {
#ifdef Q_OS_ANDROID
        refreshAndroidInputState();
#endif
        pollLockStates();
    }
    updateToolTick();
}

void DeviceCompanion::pollLockStates() {
    if (!watchLockStatus_ || !supported() || !wantsListener_
            || QGuiApplication::applicationState() != Qt::ApplicationActive) return;
    if (lockPollAge_.isValid() && lockPollAge_.elapsed() < lockPollMs) return;
    lockPollAge_.start();
#ifdef Q_OS_ANDROID
    // Also cover accessibility changes made beside Nearline in split-screen.
    // Authorization still reads the live service state when accepting control.
    refreshAndroidInputState();
    const auto context = QNativeInterface::QAndroidApplication::context();
    const bool flag = context.isValid() && QJniObject::callStaticMethod<jboolean>(lockAdmin, "allowed",
        "(Landroid/content/Context;)Z", context.object<jobject>());
    if (flag != androidLockAllowed_) { androidLockAllowed_ = flag; emit changed(); }
#endif
    QList<QPair<QString, QVariantMap>> candidates;
    for (const auto &entry : pairing_->devices()) {
        const auto id = entry.toMap().value("device_id").toString();
        const auto route = statusRoute(id);
        if (!route.isEmpty()) candidates.append({id, route});
    }
    bool discarded = false;
    for (auto it = lockRecords_.begin(); it != lockRecords_.end();) {
        if (it->route != statusRoute(it.key())
                || (it->state != LockState::Unknown
                    && remoteLockState(it.key(), it->route) == LockState::Unknown)) {
            it = lockRecords_.erase(it);
            discarded = true;
        } else ++it;
    }
    if (discarded) emit changed();
    if (candidates.isEmpty() || !lockProbeId_.isEmpty()) return;
    lockPollIndex_ %= candidates.size();
    const auto &next = candidates.at(lockPollIndex_++);
    lockProbeId_ = next.first;
    lockProbeRoute_ = next.second;
    if (!lockProbeWire_.probeLockState(lockProbeId_, lockProbeRoute_.value("fingerprint").toByteArray())) {
        lockProbeId_.clear();
        lockProbeRoute_.clear();
    }
}

bool DeviceCompanion::requestLock(const QString &id) {
    for (const auto &entry : pairing_->devices()) {
        const auto row = entry.toMap();
        if (row.value("device_id").toString() != id) continue;
        const auto type = row.value("device_type").toString();
        if (type == "pc") return startSession(id, Policy::Lock);
        if (type != "phone") return false;
        const auto route = statusRoute(id);
        if (NearlineDeviceLock::canRequest(remoteLockState(id, route), !route.isEmpty())) {
            // A probe never acted on the device. Stop our probe before asking
            // for a separately approved lock on the regular session channel.
            lockProbeWire_.stop();
            return startSession(id, Policy::Lock);
        }
    }
    return false;
}

bool DeviceCompanion::requestShutdown(const QString &id) {
#ifdef Q_OS_ANDROID
    if (QGuiApplication::applicationState() != Qt::ApplicationActive) return false;
    for (const auto &entry : pairing_->devices()) {
        const auto row = entry.toMap();
        if (row.value("device_id").toString() == id && row.value("device_type") == "pc")
            return startSession(id, Policy::Shutdown);
    }
#else
    Q_UNUSED(id)
#endif
    return false;
}

void DeviceCompanion::setAndroidLockPermission(bool enable) {
#ifdef Q_OS_ANDROID
    if (state_ != "idle" || QGuiApplication::applicationState() != Qt::ApplicationActive) return;
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([enable]() -> QVariant {
        const auto context = QNativeInterface::QAndroidApplication::context();
        if (context.isValid()) QJniObject::callStaticMethod<jboolean>(lockAdmin,
                enable ? "openPermission" : "removePermission",
                "(Landroid/content/Context;)Z", context.object<jobject>());
        return {};
    });
#else
    Q_UNUSED(enable);
#endif
}

bool DeviceCompanion::startTouchpad(const QString &id) {
#ifdef Q_OS_ANDROID
    for (const auto &entry : pairing_->devices()) {
        const auto row = entry.toMap();
        if (row.value("device_id").toString() == id && row.value("device_type") == "pc")
            return startSession(id, Policy::Pointer);
    }
#endif
    return false;
}

bool DeviceCompanion::startSession(const QString &id, quint32 caps) {
    if (!supported() || !wantsListener_ || state_ != "idle") return false;
    for (const auto &entry : pairing_->devices()) {
        const auto row = entry.toMap();
        if (row.value("device_id").toString() != id) continue;
        if (!wire_.connectToDevice(id, row.value("fingerprint").toByteArray(), caps)) {
            setState("idle", sessionFailureText(wire_.failure()));
            return false;
        }
        requested_ = caps;
        requestedDevice_ = id;
        androidTarget_ = row.value("device_type") == "phone";
        if (caps == Policy::Shutdown) shutdownAge_.start();
        setState("connecting", caps == Policy::Shutdown ? tr("Sending shutdown request…")
                                                       : tr("Waiting for approval on the other device…"));
        return true;
    }
    setState("idle", withCode(DiagnosticCode::LinkedDeviceRequired, tr("Pair this device in My Devices first.")));
    return false;
}

void DeviceCompanion::approve(bool control) {
    if (state_ != "offer" || !incomingTrustedSession_ || requestedExtendedDisplay()) return;
    if (requestedStorage()) {
        if (!control) { stop(); return; }
#ifdef Q_OS_ANDROID
        if (!QJniObject::callStaticMethod<jboolean>(storageApi, "supported", "()Z")) {
            wire_.refuse(SessionFailure::CapabilityUnavailable);
            return;
        }
        ++storageAndroidSession_;
        const auto keepDim = NearlineDeviceAccess::keepsStorageOnDarkDisplay(accessPermissions(requestedDevice_));
        if (!QJniObject::callStaticMethod<jboolean>(activity, "requestDeviceStorage", "(JZ)Z",
                                                   jlong(storageAndroidSession_), jboolean(keepDim))) {
            wire_.refuse(SessionFailure::PlatformPermission);
            return;
        }
        storageAge_.start();
        setState("storageConsent", tr("Allow Nearline’s all-files access in Android Settings if asked, then return here."));
#elif defined(Q_OS_WIN)
        if (Win::lockState() != Win::LockState::Unlocked) { wire_.refuse(SessionFailure::CapabilityUnavailable); return; }
        beginStorageHost();
#else
        stop();
#endif
        return;
    }
    if (requestedAudio()) {
        if (!control) { stop(); return; }
#ifdef Q_OS_ANDROID
        ++audioSession_;
        if (!QJniObject::callStaticMethod<jboolean>(activity, "requestDevicePlayback", "(J)Z", jlong(audioSession_))) {
            wire_.refuse(SessionFailure::AndroidPlaybackPermission);
            return;
        }
        lockAge_.start();
        setState("playbackConsent", tr("Android may call this screen casting or microphone permission. Nearline captures supported playback only. Approve both prompts to continue."));
#else
        if (Win::lockState() != Win::LockState::Unlocked) {
            wire_.refuse(SessionFailure::WindowsPlaybackNeedsUnlockedPc);
            return;
        }
        QString error;
        Nearline::WindowsPlaybackCapture::StartFailure failure;
        if (!audioCapture_.start(true, &error, &failure, accessPlaybackOutput(requestedDevice_))) {
            qWarning().noquote() << "Windows playback capture:" << error;
            wire_.refuse(failure == Nearline::WindowsPlaybackCapture::StartFailure::NoOutput
                         ? SessionFailure::WindowsPlaybackNoOutput : SessionFailure::WindowsPlaybackCaptureFailed);
            return;
        }
        auto *tools = qobject_cast<DeviceCompanion *>(this->parent());
        if (tools && tools->microphoneLane_ && !tools->microphoneLane_->systemMicEndpoint_.isEmpty()
                && NearlineSystemMic::samePlaybackPath(audioCapture_.endpointId(), QString::fromUtf8(tools->microphoneLane_->systemMicEndpoint_))) {
            audioCapture_.stop();
            wire_.refuse(SessionFailure::SharedAudioOutputConflict);
            return;
        }
        if (!wire_.approveLocally(Policy::Audio)) {
            audioCapture_.stop();
            wire_.refuse(SessionFailure::CapabilityUnavailable);
        }
#endif
        return;
    }
    if (requestedLock()) {
        if (!control || localLockState() != LockState::Unlocked) { wire_.refuse(SessionFailure::CapabilityUnavailable); return; }
#ifdef Q_OS_ANDROID
        const auto context = QNativeInterface::QAndroidApplication::context();
        if (!context.isValid() || !QJniObject::callStaticMethod<jboolean>(lockAdmin, "allowed",
                "(Landroid/content/Context;)Z", context.object<jobject>())
                || !wire_.approveLocally(Policy::Lock)) { wire_.refuse(SessionFailure::LockPermission); return; }
        const bool accepted = QJniObject::callStaticMethod<jboolean>(lockAdmin, "requestLock",
            "(Landroid/content/Context;)Z", context.object<jobject>());
#else
        if (!windows_.start(false, false, true) || !wire_.approveLocally(Policy::Lock)) { wire_.refuse(SessionFailure::CapabilityUnavailable); return; }
        const bool accepted = windows_.lock();
#endif
        if (!accepted) {
            (void)wire_.sendLockResult(false);
            lockAge_.restart();
            setState("lockReported", withCode(DiagnosticCode::DeviceLockNotAccepted, tr("The device did not accept the lock request.")));
        }
        return;
    }
    if (requestedPointer()) {
        if (!control || !windows_.start(false, false, false, true)
                || !wire_.approveLocally(Policy::Pointer))
            wire_.refuse(SessionFailure::CapabilityUnavailable);
        return;
    }
#ifdef Q_OS_ANDROID
    androidWantsControl_ = control && requestedControl()
        && QJniObject::callStaticMethod<jboolean>(input, "controlEnabled", "()Z");
    if (control && !androidWantsControl_) { wire_.refuse(SessionFailure::PlatformPermission); return; }
    ++androidSession_;
    androidStarted_ = false;
    if (!QJniObject::callStaticMethod<jboolean>(activity, "requestDeviceScreen", "(JZ)Z", jlong(androidSession_), jboolean(androidWantsControl_))) {
        wire_.refuse(SessionFailure::PlatformPermission); return;
    }
    androidApprovalAge_.start();
    setState("androidConsent", tr("Approve the Android screen-sharing prompt to continue."));
#else
    const auto allowControl = control && (requested_ & Policy::Control);
    if (!windows_.start(true, allowControl, false)
            || !wire_.approveLocally(Policy::Screen | (allowControl ? quint32(Policy::Control) : 0)))
        wire_.refuse(SessionFailure::CapabilityUnavailable);
#endif
}

void DeviceCompanion::openAndroidInputSettings() {
#ifdef Q_OS_ANDROID
    if (state_ == "idle")
        QJniObject::callStaticMethod<void>(activity, "openDeviceInputSettings", "()V");
#endif
}

void DeviceCompanion::chooseAndroidInputApp() {
#ifdef Q_OS_ANDROID
    if (state_ == "androidInputApproval")
        QJniObject::callStaticMethod<void>(activity, "chooseDeviceInputApp", "(J)V", jlong(androidSession_));
#endif
}

void DeviceCompanion::stop() {
    if (state_ == "systemMicPermission") {
        ++systemMicConsentEpoch_;
        systemMicPermissionGranted_ = false;
        systemMicPendingPeer_.clear();
        setState("idle", tr("Microphone connection canceled."));
    }
    wire_.endVoluntarily();
}

void DeviceCompanion::disable() {
    wantsListener_ = false;
    if (playbackLane_) playbackLane_->disable();
    if (microphoneLane_) microphoneLane_->disable();
    if (storageLane_) storageLane_->disable();
    if (state_ == "systemMicPermission") stop();
    lockProbeWire_.stop();
    lockRecords_.clear();
    wire_.stopListening();
    tick_.stop();
    emit changed();
}

void DeviceCompanion::updateToolTick() {
    // Active sessions retain the existing checks. Idle incoming readiness is
    // driven by network/pairing changes, not by a repeating timer.
    const bool active = state_ != "idle";
    const bool watching = lane_ == Lane::Tools && wantsListener_ && watchLockStatus_
        && QGuiApplication::applicationState() == Qt::ApplicationActive;
    if (!active && !watching) {
        tick_.stop();
        return;
    }
    const int interval = active ? activeToolTickMs : lockPollMs;
    if (tick_.interval() != interval) {
        tick_.stop();
        tick_.setTimerType(active ? Qt::CoarseTimer : Qt::PreciseTimer);
        tick_.setInterval(interval);
    }
    if (!tick_.isActive()) tick_.start();
}

void DeviceCompanion::refreshIncomingListener() {
    if (lane_ != Lane::Tools) return;
    const bool ready = wantsListener_ && peerHub_->active() && !pairing_->devices().isEmpty();
    if (ready && !listening() && wire_.listenForOffers()) {
        if (state_ == "idle" && message_.isEmpty())
            setState("idle", tr("Ready for requests from linked devices on this network."));
        else emit changed();
    } else if (!ready && listening()) {
        wire_.stopListening();
        emit changed();
    }
}

void DeviceCompanion::refreshAndroidInputState() {
#ifdef Q_OS_ANDROID
    const bool enabled = QJniObject::callStaticMethod<jboolean>(input, "controlEnabled", "()Z");
    if (enabled == androidInputEnabled_) return;
    androidInputEnabled_ = enabled;
    emit changed();
#endif
}

void DeviceCompanion::tick() {
    if (!peerHub_->active() && state_ != "idle") { stop(); return; }
#ifdef Q_OS_ANDROID
    if (state_ == "systemMicPermission" && systemMicPermissionGranted_
            && QGuiApplication::applicationState() == Qt::ApplicationActive) {
        const auto id = std::exchange(systemMicPendingPeer_, QString{});
        systemMicPermissionGranted_ = false;
        state_ = QStringLiteral("idle");
        (void)startSession(id, Policy::SystemMic);
        return;
    }
#endif
    if (state_ == "systemMicReceiving") {
        if (Win::lockState() != Win::LockState::Unlocked) {
            failSystemMic(DiagnosticCode::SystemMicPcLocked,
                          tr("The Windows PC locked. Unlock it and start the microphone again."));
            return;
        }
        if (!systemMicLastPacket_.isValid()
                || NearlineSystemMic::packetTimedOut(systemMicLastPacket_.elapsed())) {
            failSystemMic(DiagnosticCode::SystemMicPacketsTimedOut,
                          tr("The PC received no microphone audio for 12 seconds. Check the phone capture and local network."));
            return;
        }
        if (!audioSink_ || !audioOutput_ || audioSink_->state() == QAudio::StoppedState
                || (audioSink_->error() != QAudio::NoError && audioSink_->error() != QAudio::UnderrunError)) {
            failSystemMic(DiagnosticCode::SystemMicCableInterrupted,
                          tr("The Windows virtual microphone output stopped. Check VB-CABLE and try again."));
            return;
        }
    }
    if (lane_ == Lane::Microphone) return;
    if (requested_ == Policy::Shutdown && shutdownAge_.isValid() && shutdownAge_.elapsed() >= 7000) {
        stop();
        return;
    }
    pollLockStates();
    if ((state_ == "storageSharing" || state_ == "storageBrowsing") && storageAge_.elapsed() >= 10 * 60 * 1000) {
        stop(); return;
    }
    if (explorerRequested_ && Win::lockState() != Win::LockState::Unlocked) { stop(); return; }
    if (state_ == "storageBrowsing" && !storageAction_.isEmpty() && storageRequestAge_.elapsed() >= 15000) {
        stop();
        setState("idle", withCode(DiagnosticCode::LinkedTransferTimedOut,
            tr("The linked device stopped responding during the storage operation.")));
        return;
    }
#ifdef Q_OS_ANDROID
    if (state_ == "storageConsent") {
        const auto phase = QJniObject::callStaticMethod<jint>(activity, "deviceStorageState", "(J)I", jlong(storageAndroidSession_));
        if (phase == 2) beginStorageHost(storageAndroidSession_);
        else if (storageAge_.elapsed() >= 55000 || (phase == 0 && storageAge_.elapsed() > 1500)) {
            wire_.refuse(SessionFailure::PlatformPermission);
        }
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
             !QJniObject::callStaticMethod<jboolean>(activity, "playbackRequestPending", "(J)Z", jlong(audioSession_))))
            wire_.refuse(SessionFailure::AndroidPlaybackPermission);
        return;
    }
#endif
    if (lane_ == Lane::Playback) return;
    if (state_ == "waitingLock" && lockAge_.elapsed() >= 7000) { stop(); return; }
    if (state_ == "locking") {
        const bool confirmed = localLockState() == LockState::Locked;
        if (confirmed || lockAge_.elapsed() >= 4200) {
            (void)wire_.sendLockResult(confirmed);
            lockAge_.restart();
            setState("lockReported", confirmed ? tr("Device locked.") : withCode(DiagnosticCode::DeviceLockNotConfirmed, tr("The device did not confirm the lock.")));
        }
        return;
    }
    if (state_ == "lockReported") {
        // Leave the connection open briefly so the authenticated reply can be delivered.
        if (lockAge_.elapsed() >= 1200) stop();
        return;
    }
#ifdef Q_OS_ANDROID
    if (state_ == "androidConsent" || state_ == "androidStartingInput" || state_ == "sharing") {
        const auto projectionState = QJniObject::callStaticMethod<jint>(projection, "state", "(J)I", jlong(androidSession_));
        if (state_ == "androidConsent") {
            if (projectionState == 2) {
                androidStarted_ = true;
                if (androidWantsControl_) {
                    if (!QJniObject::callStaticMethod<jboolean>(activity, "grantTrustedDeviceInput", "(J)Z", jlong(androidSession_))) {
                        wire_.refuse(SessionFailure::PlatformPermission); return;
                    }
                    androidApprovalAge_.restart();
                    setState("androidStartingInput", tr("Starting control allowed by your saved settings."));
                } else if (!wire_.approveLocally(Policy::Screen)) stop();
            } else if (androidApprovalAge_.elapsed() > 50000
                       || (!projectionState && androidApprovalAge_.elapsed() > 1500)) wire_.refuse(SessionFailure::PlatformPermission);
        } else if (state_ == "androidStartingInput") {
            if (projectionState != 2 || androidApprovalAge_.elapsed() > 3000
                    || !QJniObject::callStaticMethod<jboolean>(input, "controlEnabled", "()Z"))
                wire_.refuse(SessionFailure::PlatformPermission);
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
        if (frame.isNull()) {
            const bool wasExtended = granted_ == Policy::ExtendedDisplay;
            stop();
            if (wasExtended) setState("idle", withCode(DiagnosticCode::ExtendedDisplayDisconnected, tr("The selected extended display is no longer available. Sharing stopped.")));
            return;
        }
        QByteArray jpeg;
        QBuffer out(&jpeg);
        // Preserve the established receiver/wire limits even for busy 1080p desktops.
        for (const int quality : {78, 64, 46, 28}) {
            jpeg.clear();
            if (!out.open(QIODevice::WriteOnly)) break;
            const bool encoded = frame.save(&out, "JPEG", quality);
            out.close();
            if (!encoded) break;
            if (jpeg.size() <= 900 * 1024) { wire_.sendFrame(jpeg); break; }
        }
    }
#endif
}

void DeviceCompanion::audioTick() {
    if (granted_ == Policy::SystemMic) {
        if (state_ == "systemMicReceiving") drainSystemMic();
        else tickSystemMic();
        return;
    }
    if (state_ == "audioListening" && granted_ == Policy::Audio) { drainPlayback(); return; }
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
            setState("idle", withCode(DiagnosticCode::PlaybackFormatUnsupported, tr("This audio output does not support the sender’s playback format.")));
            return;
        }
        audioSink_ = std::make_unique<QAudioSink>(output, format);
        playbackJitter_.reset(rate, channels);
        playbackClock_.start();
        audioSink_->setBufferSize(playbackJitter_.bytesForMs(75));
        audioOutput_ = audioSink_->start();
    }
    if (!audioOutput_ || audioSink_->format().sampleRate() != rate || audioSink_->format().channelCount() != channels) {
        stop(); return;
    }
    if (playbackJitter_.append(pcm, playbackClock_.elapsed()) && !audioTimer_.isActive())
        audioTimer_.start();
}

void DeviceCompanion::drainPlayback() {
    if (!audioSink_ || !audioOutput_ || (audioSink_->error() != QAudio::NoError
                                        && audioSink_->error() != QAudio::UnderrunError)) {
        stop();
        return;
    }
    const auto free = audioSink_->bytesFree();
    const auto queued = std::max<qsizetype>(0, audioSink_->bufferSize() - free);
    const auto budget = playbackJitter_.budget(free, queued, audioSink_->state() == QAudio::IdleState,
                                                playbackClock_.elapsed());
    if (budget > 0) {
        const auto written = audioOutput_->write(playbackJitter_.data(), budget);
        if (written < 0) { stop(); return; }
        playbackJitter_.consume(written);
    }
    if (!playbackJitter_.size()) audioTimer_.stop();
}

QVariantList DeviceCompanion::systemMicOutputs() const {
    QVariantList result;
    for (const auto &device : NearlineSystemMic::cablePlaybackDevices())
        result.append(QVariantMap{{"label", device.description()}, {"token", QString::fromUtf8(device.id())}});
    return result;
}

QString DeviceCompanion::accessSystemMicOutput(const QString &id) const {
    const auto key = accessKey(id);
    return key.isEmpty() ? QString() : QSettings().value(key + "-system-mic").toString();
}

bool DeviceCompanion::setAccessSystemMicOutput(const QString &id, const QString &token) {
    const auto key = accessKey(id);
    if (key.isEmpty()) return false;
    if (accessSystemMicOutput(id) == token && token.isEmpty()) return true;
    if (!token.isEmpty()) {
        const auto devices = NearlineSystemMic::cablePlaybackDevices();
        if (std::none_of(devices.cbegin(), devices.cend(), [&token](const auto &device) {
                return device.id() == token.toUtf8();
            })) return false;
    }
    QSettings settings;
    if (token.isEmpty()) settings.remove(key + "-system-mic");
    else settings.setValue(key + "-system-mic", token);
    settings.sync();
    if (settings.status() != QSettings::NoError) return false;
    auto *mic = microphoneLane_ ? microphoneLane_.get() : this;
    if (mic->incomingTrustedSession_ && mic->requestedDevice_ == id && mic->requested_ == Policy::SystemMic
            && QString::fromUtf8(mic->systemMicEndpoint_) != token) mic->stop();
    emit changed();
    return true;
}

QVariantList DeviceCompanion::windowsPlaybackOutputs() const {
    QVariantList result;
#ifdef Q_OS_WIN
    for (const auto &out : QMediaDevices::audioOutputs()) {
        if (!out.id().isEmpty())
            result.append(QVariantMap{{"label", out.description()}, {"token", QString::fromUtf8(out.id())}});
    }
#endif
    return result;
}

QString DeviceCompanion::accessPlaybackOutput(const QString &id) const {
    const auto key = accessKey(id);
    return key.isEmpty() ? QString() : QSettings().value(key + "-playback-output").toString();
}

bool DeviceCompanion::setAccessPlaybackOutput(const QString &id, const QString &token) {
    const auto key = accessKey(id);
    if (key.isEmpty()) return false;
    if (accessPlaybackOutput(id) == token) return true;
    const auto choices = windowsPlaybackOutputs();
    if (!token.isEmpty() && std::none_of(choices.cbegin(), choices.cend(), [&token](const auto &row) {
            return row.toMap().value("token").toString() == token;
        })) return false;
    QSettings settings;
    if (token.isEmpty()) settings.remove(key + "-playback-output");
    else settings.setValue(key + "-playback-output", token);
    settings.sync();
    if (settings.status() != QSettings::NoError) return false;
    auto *lane = playbackLane_ ? playbackLane_.get() : this;
    if (lane->incomingTrustedSession_ && lane->requestedDevice_ == id) lane->stop();
    emit changed();
    return true;
}

QString DeviceCompanion::playbackPeer() const {
    return playbackLane_ ? playbackLane_->requestedDevice_ : QString{};
}

QString DeviceCompanion::microphonePeer() const {
    if (!microphoneLane_) return {};
    return microphoneLane_->systemMicPendingPeer_.isEmpty() ? microphoneLane_->requestedDevice_
                                                              : microphoneLane_->systemMicPendingPeer_;
}

void DeviceCompanion::openSystemSoundSettings() {
#ifdef Q_OS_WIN
    QDesktopServices::openUrl(QUrl(QStringLiteral("ms-settings:sound")));
#endif
}

bool DeviceCompanion::requestSystemMic(const QString &id) {
    if (microphoneLane_) return microphoneLane_->requestSystemMic(id);
#ifdef Q_OS_ANDROID
    if (lane_ != Lane::Microphone || !wantsListener_ || state_ != "idle" || !peerHub_->active()
            || QGuiApplication::applicationState() != Qt::ApplicationActive) return false;
    bool pairedPc = false;
    for (const auto &entry : pairing_->devices()) {
        const auto row = entry.toMap();
        if (row.value("device_id").toString() == id && row.value("device_type") == "pc") pairedPc = true;
    }
    if (!pairedPc) return false;
    const auto consent = ++systemMicConsentEpoch_;
    systemMicPendingPeer_ = id;
    setState("systemMicPermission", tr("Waiting for your Android microphone permission…"));
    MicrophoneAccess::request(this, [this, consent](MicrophoneAccess::Result result) {
        if (consent != systemMicConsentEpoch_ || state_ != "systemMicPermission") return;
        if (result != MicrophoneAccess::Result::Granted) {
            systemMicPendingPeer_.clear();
            setState("idle", withCode(DiagnosticCode::SystemMicCaptureUnavailable,
                tr("Microphone permission was not granted. Check Android Settings and try again.")));
            return;
        }
        systemMicPermissionGranted_ = true;
    });
    QTimer::singleShot(90000, this, [this, consent] {
        if (consent == systemMicConsentEpoch_ && state_ == "systemMicPermission") stop();
    });
    return true;
#else
    Q_UNUSED(id)
    return false;
#endif
}

bool DeviceCompanion::startSystemMicCable(const QString &peer) {
#ifdef Q_OS_WIN
    const auto selected = accessSystemMicOutput(peer).toUtf8();
    if (selected.isEmpty() || Win::lockState() != Win::LockState::Unlocked) return false;
    for (const auto &cable : NearlineSystemMic::cablePlaybackDevices()) {
        if (cable.id() != selected) continue;
        QAudioFormat stereo;
        stereo.setSampleRate(NearlineSystemMic::Rate);
        stereo.setChannelCount(2);
        stereo.setSampleFormat(QAudioFormat::Int16);
        audioSink_ = std::make_unique<QAudioSink>(cable, stereo);
        // This lane has its own live jitter FIFO. Use the same small bounded
        // buffer as playback, rather than treating a short write as failure.
        // Live voice gets a slightly larger prebuffer than ordinary playback
        // to absorb short Wi-Fi and UI stalls without stuttering.
        playbackJitter_.reset(NearlineSystemMic::Rate, 2, 80, 200, 90);
        playbackClock_.start();
        audioSink_->setBufferSize(playbackJitter_.bytesForMs(110));
        audioOutput_ = audioSink_->start();
        audioTimer_.setInterval(10);
        if (!audioOutput_ || audioSink_->error() != QAudio::NoError) return false;
        systemMicEndpoint_ = selected;
        return true;
    }
#else
    Q_UNUSED(peer)
#endif
    return false;
}

void DeviceCompanion::startSystemMicCapture() {
#ifdef Q_OS_ANDROID
    if (QGuiApplication::applicationState() == Qt::ApplicationActive && localLockState() == LockState::Unlocked) {
        audioTimer_.setInterval(10);
        systemMicNative_ = QJniObject::callStaticMethod<jboolean>(callMicrophone, "start", "()Z");
        if (systemMicNative_) {
            audioTimer_.start();
            setState("systemMicSending", tr("Microphone is live to the paired PC. Stop it here or leave Nearline to turn it off."));
            return;
        }
        if (QJniObject::callStaticMethod<jboolean>(callMicrophone, "isStopping", "()Z")) {
            failSystemMic(DiagnosticCode::SystemMicCaptureInterrupted,
                          tr("The previous microphone capture is still stopping. Try again shortly."));
            return;
        }
        const auto inputDevice = QMediaDevices::defaultAudioInput();
        QAudioFormat mono;
        mono.setSampleRate(NearlineSystemMic::Rate);
        mono.setChannelCount(1);
        mono.setSampleFormat(QAudioFormat::Int16);
        if (!inputDevice.isNull() && inputDevice.isFormatSupported(mono)) {
            systemMicSource_ = std::make_unique<QAudioSource>(inputDevice, mono);
            systemMicSource_->setBufferSize(NearlineSystemMic::QueueLimitBytes);
            systemMicInput_ = systemMicSource_->start();
            if (systemMicInput_ && systemMicSource_->error() == QAudio::NoError) {
                audioTimer_.start();
                setState("systemMicSending", tr("Microphone is live to the paired PC. Stop it here or leave Nearline to turn it off."));
                return;
            }
        }
    }
#endif
    stop();
    setState("idle", withCode(DiagnosticCode::SystemMicCaptureUnavailable,
                             tr("This phone could not open a 48 kHz mono microphone stream.")));
}

void DeviceCompanion::tickSystemMic() {
#ifdef Q_OS_ANDROID
    if (state_ != "systemMicSending" || QGuiApplication::applicationState() != Qt::ApplicationActive) {
        stop();
        return;
    }
    if (!systemMicNative_ && (!systemMicInput_ || !systemMicSource_
            || systemMicSource_->state() == QAudio::StoppedState
            || (systemMicSource_->error() != QAudio::NoError && systemMicSource_->error() != QAudio::UnderrunError))) {
        failSystemMic(DiagnosticCode::SystemMicCaptureInterrupted,
                      tr("The phone's microphone capture stopped. Check microphone access and retry."));
        return;
    }
    for (int i = 0; i != 5; ++i) {
        const auto remaining = NearlineSystemMic::PacketBytes - systemMicPartial_.size();
        QByteArray part;
        if (systemMicNative_) {
            const auto chunk = QJniObject::callStaticObjectMethod(callMicrophone, "read", "(I)[B", jint(remaining));
            if (!chunk.isValid()) {
                failSystemMic(DiagnosticCode::SystemMicCaptureInterrupted,
                              tr("Android interrupted microphone capture. Check microphone access and retry."));
                return;
            }
            QJniEnvironment jni;
            auto array = chunk.object<jbyteArray>();
            const auto count = jni->GetArrayLength(array);
            if (count < 0 || count > remaining) {
                failSystemMic(DiagnosticCode::SystemMicCaptureInterrupted,
                              tr("Android returned an invalid microphone frame. Retry the microphone."));
                return;
            }
            part.resize(count);
            if (count) jni->GetByteArrayRegion(array, 0, count, reinterpret_cast<jbyte *>(part.data()));
        } else {
            part = systemMicInput_->read(remaining);
        }
        if (part.isEmpty()) return;
        systemMicPartial_ += part;
        if (systemMicPartial_.size() == NearlineSystemMic::PacketBytes) {
            // Do not queue stale speech if the link gets congested.
            (void)wire_.sendSystemMic(systemMicPartial_);
            systemMicPartial_.clear();
        }
    }
#else
    stop();
#endif
}

void DeviceCompanion::playSystemMic(const QByteArray &pcm) {
#ifdef Q_OS_WIN
    if (state_ != "systemMicReceiving" || granted_ != Policy::SystemMic) return;
    if (Win::lockState() != Win::LockState::Unlocked) {
        failSystemMic(DiagnosticCode::SystemMicPcLocked,
                      tr("The Windows PC locked. Unlock it and start the microphone again."));
        return;
    }
    if (!audioSink_ || !audioOutput_) {
        failSystemMic(DiagnosticCode::SystemMicCableInterrupted,
                      tr("The Windows virtual microphone output stopped. Check VB-CABLE and try again."));
        return;
    }
    if (!NearlineSystemMic::validPacket(pcm)) {
        failSystemMic(DiagnosticCode::SystemMicCaptureInterrupted,
                      tr("The PC received an invalid microphone frame. Retry the microphone."));
        return;
    }
    systemMicLastPacket_.restart();
    const auto stereo = NearlineSystemMic::stereoPacket(pcm, true);
    if (playbackJitter_.append(stereo, playbackClock_.elapsed()) && !audioTimer_.isActive())
        audioTimer_.start();
#else
    Q_UNUSED(pcm)
    stop();
#endif
}

void DeviceCompanion::drainSystemMic() {
#ifdef Q_OS_WIN
    if (Win::lockState() != Win::LockState::Unlocked) {
        failSystemMic(DiagnosticCode::SystemMicPcLocked,
                      tr("The Windows PC locked. Unlock it and start the microphone again."));
        return;
    }
#endif
    // The timer is active only while this particular mic lane has audio.
    // Preserve partial writes, tolerate temporary starvation and drop only
    // old whole PCM frames when the bounded FIFO is full.
    if (!audioSink_ || !audioOutput_ || audioSink_->state() == QAudio::StoppedState
            || (audioSink_->error() != QAudio::NoError && audioSink_->error() != QAudio::UnderrunError)) {
        failSystemMic(DiagnosticCode::SystemMicCableInterrupted,
                      tr("The Windows virtual microphone output stopped. Check VB-CABLE and try again."));
        return;
    }
    const auto free = audioSink_->bytesFree();
    const auto queued = std::max<qsizetype>(0, audioSink_->bufferSize() - free);
    const auto budget = playbackJitter_.budget(free, queued, audioSink_->state() == QAudio::IdleState,
                                                playbackClock_.elapsed());
    if (budget > 0) {
        const auto written = audioOutput_->write(playbackJitter_.data(), budget);
        if (written < 0) {
            failSystemMic(DiagnosticCode::SystemMicCableInterrupted,
                          tr("The Windows virtual microphone could not accept audio. Check VB-CABLE and retry."));
            return;
        }
        playbackJitter_.consume(written);
    }
    if (!playbackJitter_.size()) audioTimer_.stop();
}

void DeviceCompanion::failSystemMic(NearlineDiagnostics::Code code, const QString &message) {
    stop();
    setState("idle", withCode(code, message));
}

void DeviceCompanion::resetSystemMic() {
#ifdef Q_OS_ANDROID
    if (systemMicNative_) QJniObject::callStaticMethod<void>(callMicrophone, "stop", "()V");
#endif
    systemMicNative_ = false;
    if (systemMicSource_) systemMicSource_->stop();
    systemMicInput_ = nullptr;
    systemMicSource_.reset();
    systemMicPartial_.clear();
    if (!systemMicEndpoint_.isEmpty() && audioSink_) audioSink_->reset();
    systemMicEndpoint_.clear();
    systemMicLastPacket_.invalidate();
}

void DeviceCompanion::receive(quint32 cap, const QJsonObject &args) {
#ifdef Q_OS_WIN
    const bool pointerSession = state_ == "pointerSharing" && cap == Policy::Pointer && (granted_ & Policy::Pointer);
    const bool screenControl = state_ == "sharing" && cap == Policy::Control && (granted_ & Policy::Control);
    const auto pointerKind = args.value("kind").toString();
    if (pointerSession || (screenControl && (pointerKind == "move" || pointerKind == "click"
            || pointerKind == "scroll" || pointerKind == "button" || pointerKind == "gesture"
            || pointerKind == "editing-key"))) {
        if (!windows_.pointerActive()) { stop(); return; }
        if (pointerKind == "move" && args.size() == 3)
            (void)windows_.pointerMove(args.value("dx").toInt(121), args.value("dy").toInt(121));
        else if (pointerKind == "click" && args.size() == 2 && args.value("right").isBool())
            (void)windows_.pointerClick(args.value("right").toBool());
        else if (pointerKind == "scroll" && args.size() == 2)
            (void)windows_.pointerScroll(args.value("steps").toInt(5));
        else if (pointerKind == "button" && args.size() == 2 && args.value("down").isBool())
            (void)windows_.pointerButton(args.value("down").toBool());
        else if (pointerKind == "gesture" && args.size() == 2)
            (void)windows_.pointerGesture(args.value("action").toInt(-1));
        else if (pointerKind == "editing-key" && args.size() == 2 && args.value("enter").isBool())
            (void)windows_.pointerEditingKey(args.value("enter").toBool() ? Win::Key::Enter : Win::Key::Backspace);
        else if (pointerKind == "text" && args.size() == 2)
            (void)windows_.text(args.value("text").toString());
        return;
    }
#endif
    if (state_ != "sharing" || cap != Policy::Control || !(granted_ & Policy::Control)) return;
    const auto kind = args.value("kind").toString();
#ifdef Q_OS_ANDROID
    if (kind == "tap" && args.size() == 3)
        (void)QJniObject::callStaticMethod<jboolean>(input, "tap", "(JDD)Z",
            jlong(androidSession_), jdouble(args.value("x").toDouble(-1)), jdouble(args.value("y").toDouble(-1)));
    else if (kind == "swipe" && args.size() == 5)
        (void)QJniObject::callStaticMethod<jboolean>(input, "swipe", "(JDDDD)Z", jlong(androidSession_),
            jdouble(args.value("x1").toDouble(-1)), jdouble(args.value("y1").toDouble(-1)),
            jdouble(args.value("x2").toDouble(-1)), jdouble(args.value("y2").toDouble(-1)));
    else if (kind == "navigate" && args.size() == 2) {
        const auto action = args.value("action").toInt(-1);
        if (action >= 0 && action <= 2)
            (void)QJniObject::callStaticMethod<jboolean>(input, "navigate", "(JI)Z",
                jlong(androidSession_), jint(action));
    } else if (kind == "text" && args.size() == 2) {
        const auto text = args.value("text").toString();
        if (!text.isEmpty() && text.size() <= 160)
            (void)QJniObject::callStaticMethod<jboolean>(input, "typeText", "(JLjava/lang/String;)Z",
                jlong(androidSession_), QJniObject::fromString(text).object<jstring>());
    }
#else
    if (kind == "tap") (void)windows_.click(args.value("x").toDouble(-1), args.value("y").toDouble(-1), Win::Button::Left);
    else if (kind == "key") {
        const int index = args.value("index").toInt(-1);
        if (index >= 0 && index <= int(Win::Key::PageDown)) (void)windows_.key(static_cast<Win::Key>(index));
    } else if (kind == "text") (void)windows_.text(args.value("text").toString().left(160));
#endif
}

bool DeviceCompanion::sendTouchpad(const QJsonObject &args) {
    if (state_ == "touchpad") return wire_.sendInput(Policy::Pointer, args);
    if (controlling() && !androidTarget_) return wire_.sendInput(Policy::Control, args);
    return false;
}

bool DeviceCompanion::touchpadMove(int dx, int dy) {
    return (dx || dy) && dx >= -120 && dx <= 120 && dy >= -120 && dy <= 120
        && sendTouchpad({{"kind", "move"}, {"dx", dx}, {"dy", dy}});
}

bool DeviceCompanion::touchpadClick(bool right) {
    return sendTouchpad({{"kind", "click"}, {"right", right}});
}

bool DeviceCompanion::touchpadScroll(int steps) {
    return steps && steps >= -4 && steps <= 4 && sendTouchpad({{"kind", "scroll"}, {"steps", steps}});
}

bool DeviceCompanion::touchpadButton(bool down) {
    return sendTouchpad({{"kind", "button"}, {"down", down}});
}

bool DeviceCompanion::touchpadGesture(int action) {
    return action >= 0 && action <= 3 && sendTouchpad({{"kind", "gesture"}, {"action", action}});
}

bool DeviceCompanion::touchpadText(const QString &text) {
    return !text.isEmpty() && text.size() <= 128 && sendTouchpad({{"kind", "text"}, {"text", text}});
}

bool DeviceCompanion::touchpadEditingKey(bool enter) {
    return sendTouchpad({{"kind", "editing-key"}, {"enter", enter}});
}

void DeviceCompanion::setViewerLandscape(bool enabled) {
#ifdef Q_OS_ANDROID
    if (!enabled || (state_ == "viewing" && !androidTarget_))
        QJniObject::callStaticMethod<void>(activity, "setDeviceViewerLandscape", "(Z)V", jboolean(enabled));
#else
    Q_UNUSED(enabled)
#endif
}

bool DeviceCompanion::tap(double x, double y) {
    return controlling() && std::isfinite(x) && std::isfinite(y) && x >= 0 && x <= 1 && y >= 0 && y <= 1
        && wire_.sendInput(Policy::Control, {{"kind", "tap"}, {"x", x}, {"y", y}});
}

bool DeviceCompanion::key(int index) {
    return controlling() && !androidTarget_ && index >= 0 && index <= int(Win::Key::PageDown)
        && wire_.sendInput(Policy::Control, {{"kind", "key"}, {"index", index}});
}

bool DeviceCompanion::androidNavigate(int action) {
    return controlling() && androidTarget_ && action >= 0 && action <= 2
        && wire_.sendInput(Policy::Control, {{"kind", "navigate"}, {"action", action}});
}

bool DeviceCompanion::androidSwipe(double x1, double y1, double x2, double y2) {
    const auto inFrame = [](double n) { return std::isfinite(n) && n >= 0 && n < 1; };
    return controlling() && androidTarget_ && inFrame(x1) && inFrame(y1) && inFrame(x2) && inFrame(y2)
        && (std::abs(x1 - x2) >= 0.03 || std::abs(y1 - y2) >= 0.03)
        && wire_.sendInput(Policy::Control, {{"kind", "swipe"}, {"x1", x1}, {"y1", y1}, {"x2", x2}, {"y2", y2}});
}

bool DeviceCompanion::typeText(const QString &text) {
    return controlling() && !text.isEmpty() && text.size() <= 160
        && wire_.sendInput(Policy::Control, {{"kind", "text"}, {"text", text}});
}

bool DeviceCompanion::requestStorage(const QString &id) {
    if (storageLane_) return storageLane_->requestStorage(id);
    return lane_ == Lane::Storage && startSession(id, Policy::Storage);
}

bool DeviceCompanion::explorerLabAvailable() const {
#if defined(Q_OS_WIN) && defined(NEARLINE_EXPLORER_EXPERIMENT)
    const QFileInfo program(QCoreApplication::applicationDirPath() + "/NearlineExplorerLab.exe");
    return program.isFile() && !program.isSymLink();
#else
    return false;
#endif
}

bool DeviceCompanion::mountExplorerLab(const QString &id) {
    if (storageLane_) return storageLane_->mountExplorerLab(id);
#if defined(Q_OS_WIN) && defined(NEARLINE_EXPLORER_EXPERIMENT)
    if (!explorerLabAvailable() || state_ != "idle" || Win::lockState() != Win::LockState::Unlocked) return false;
    const auto devices = pairing_->devices();
    const auto phone = std::any_of(devices.cbegin(), devices.cend(), [&id](const QVariant &record) {
        const auto row = record.toMap();
        return row.value("device_id").toString() == id && row.value("device_type") == "phone";
    });
    if (!phone) return false;
    const auto drives = GetLogicalDrives();
    if (!drives) return false;
    explorerDrive_.clear();
    for (int i = 25; i >= 3; --i) {
        if (!(drives & (1ul << i))) {
            explorerDrive_ = QString(QChar(char16_t('A' + i))) + u':';
            break;
        }
    }
    if (explorerDrive_.isEmpty()) {
        setState("idle", tr("There is no unused Windows drive letter for the phone."));
        return false;
    }
    explorerRequested_ = true;
    if (requestStorage(id)) return true;
    stopExplorerWorker();
#endif
    Q_UNUSED(id);
    return false;
}

void DeviceCompanion::startExplorerWorker() {
#if defined(Q_OS_WIN) && defined(NEARLINE_EXPLORER_EXPERIMENT)
    if (!explorerRequested_ || explorerWorker_ || !androidTarget_) { stop(); return; }
    auto *worker = new QProcess(this);
    explorerWorker_ = worker;
    worker->setWorkingDirectory(QCoreApplication::applicationDirPath());
    worker->setProgram(QCoreApplication::applicationDirPath() + "/NearlineExplorerLab.exe");
    worker->setArguments({explorerDrive_});
    worker->setStandardErrorFile(QProcess::nullDevice());
    connect(worker, &QProcess::readyReadStandardOutput, this, &DeviceCompanion::explorerWorkerRequest);
    connect(worker, &QProcess::errorOccurred, this, [this, worker](QProcess::ProcessError) {
        if (worker != explorerWorker_) return;
        stop();
        if (state_ == "idle") setState("idle", tr("Could not start the Explorer lab. Check the WinFsp installation."));
    });
    connect(worker, &QProcess::finished, this, [this, worker](int, QProcess::ExitStatus) {
        if (worker != explorerWorker_) return;
        const auto wasMounted = explorerMounted_;
        stop();
        if (state_ == "idle") setState("idle", wasMounted ? tr("Closed the phone drive.")
            : tr("Could not mount the phone drive. Use the test Android build and check WinFsp."));
    });
    setState("storageBrowsing", tr("Opening the experimental Explorer drive…"));
    worker->start();
#endif
}

void DeviceCompanion::explorerWorkerRequest() {
    if (!explorerWorker_ || state_ != "storageBrowsing" || !explorerRequested_) return;
    if (explorerWorker_->bytesAvailable() > 32768) { stop(); return; }
    while (explorerWorker_ && explorerWorker_->canReadLine()) {
        const auto line = explorerWorker_->readLine(32768);
        const auto object = QJsonDocument::fromJson(line).object();
        if (object.size() == 1 && object.value("event") == "mount-ready"
                && !explorerMounted_ && !storageBusy()) {
            explorerMounted_ = true;
            setState("storageBrowsing", tr("Phone drive %1 is available in This PC (test build).").arg(explorerDrive_));
            continue;
        }
        if (object.size() == 1 && object.value("event") == "write-failed"
                && explorerMounted_ && !storageBusy()) {
            setState("storageBrowsing", tr("Copy failed: the phone did not confirm the new file. Check the destination before retrying."));
            continue;
        }
        if (nearline::explorer::decode(object).kind == nearline::explorer::Request::Kind::Invalid) { stop(); return; }
        auto args = object;
        const auto action = args.take("action").toString();
        if (!sendStorage(action, args)) { stop(); return; }
    }
}

void DeviceCompanion::stopExplorerWorker() {
    explorerRequested_ = explorerMounted_ = false;
    explorerDrive_.clear();
    if (auto *worker = std::exchange(explorerWorker_, nullptr)) {
        disconnect(worker, nullptr, this, nullptr);
        worker->closeWriteChannel();
        if (worker->state() != QProcess::NotRunning) {
            worker->kill();
            worker->waitForFinished(1000);
        }
        worker->deleteLater();
    }
}

void DeviceCompanion::beginStorageHost(qint64 android) {
    if (!requestedStorage() || state_ == "storageOpening") return;
    setState("storageOpening", tr("Opening local storage…"));
    const auto host = storageHost_;
    const auto epoch = storageEpoch_;
    const auto self = QPointer<DeviceCompanion>(this);
    QMetaObject::invokeMethod(storageWorker_, [host, epoch, self, android] {
        const auto opened = host->begin(android);
        if (!self) return;
        QMetaObject::invokeMethod(self.data(), [self, epoch, opened] {
            if (!self || self->storageEpoch_ != epoch || self->state_ != "storageOpening") return;
#ifdef Q_OS_WIN
            if (Win::lockState() != Win::LockState::Unlocked) { self->wire_.refuse(SessionFailure::CapabilityUnavailable); return; }
#endif
            if (!opened || !self->wire_.approveLocally(Policy::Storage))
                self->wire_.refuse(SessionFailure::CapabilityUnavailable);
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
        const auto action = request.value("action").toString();
        auto response = host->command(request);
        const bool progressed = response.value("ok").toBool() && (action == "write"
            || (action == "read" && !response.value("data").toString().isEmpty()));
        if (!self) return;
        QMetaObject::invokeMethod(self.data(), [self, epoch, progressed, response = std::move(response)] {
            if (!self || self->storageEpoch_ != epoch || self->state_ != "storageSharing") return;
            self->storageServing_ = false;
#ifdef Q_OS_WIN
            if (Win::lockState() != Win::LockState::Unlocked) { self->stop(); return; }
#endif
            if (progressed) {
                self->storageAge_.restart();
                self->wire_.noteStorageProgress();
            }
            if (!self->wire_.sendStorageReply(response)) self->stop();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

bool DeviceCompanion::sendStorage(const QString &action, const QJsonObject &args) {
    if (state_ != "storageBrowsing" || storageBusy()) return false;
    // A comparison refers to one immutable browsing snapshot, not a later response.
    clearStorageComparison();
    if (action == "list" || action == "enter" || action == "back") {
        storageListingReady_ = false;
        storageTransfer_ = {};
        clearStorageDrag();
    }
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

bool DeviceCompanion::storageRename(const QString &name, const QString &target) {
    if (!storageRenameAvailable() || storageBusy() || storageVolumeList_ || name == target) return false;
    return sendStorage("rename", {{"name", name}, {"target", target}});
}

void DeviceCompanion::clearStorageComparison()
{
#ifdef Q_OS_ANDROID
    if (storageCompareAndroidPending_) {
        QJniObject::callStaticMethod<void>(activity, "cancelComparisonFolder", "(J)V", jlong(storageComparisonToken_));
        storageCompareAndroidPending_ = false;
    }
#endif
    ++storageComparisonToken_;
    storageComparisonAge_.invalidate();
    if (storageComparisonState_.isEmpty() && storageComparisonRows_.isEmpty()) return;
    storageComparisonRows_.clear();
    storageComparisonState_.clear();
    emit storageComparisonChanged();
}

void DeviceCompanion::finishStorageComparison(quint64 token, const QVariantList &local, bool partial, bool available)
{
    if (storageComparisonToken_ != token || !storageComparisonAvailable()) return;
    storageComparisonAge_.invalidate();
    const auto here = NearlineFolderCompare::fromRows(local, partial);
    const auto there = NearlineFolderCompare::fromRows(storageRows_, storageListingPartial_);
    storageComparisonRows_ = available ? NearlineFolderCompare::compare(here, there) : QVariantList{};
    storageComparisonState_ = !available || !here.available || !there.available ? "unavailable"
        : (here.partial || there.partial ? "partial" : "ready");
    emit storageComparisonChanged();
}

void DeviceCompanion::compareStorageFolder(const QUrl &folder)
{
#ifndef Q_OS_ANDROID
    if (!storageComparisonAvailable() || !folder.isLocalFile()) return;
    const auto path = folder.toLocalFile();
    clearStorageComparison();
    const auto token = storageComparisonToken_;
    storageComparisonState_ = "working";
    emit storageComparisonChanged();
    auto *self = this;
    QMetaObject::invokeMethod(storageWorker_, [self, token, path] {
        // The companion destructor waits for the storage thread; delivery is
        // context-bound, so callbacks cannot run after the companion is gone.
        const auto snapshot = NearlineFolderCompare::readLocal(path);
        QVariantList rows;
        for (auto it = snapshot.entries.cbegin(); it != snapshot.entries.cend(); ++it)
            rows.append(QVariantMap{{"name", it.key()}, {"directory", it->directory}, {"size", it->size}});
        QMetaObject::invokeMethod(self, [self, token, rows = std::move(rows),
                                          partial = snapshot.partial, available = snapshot.available] {
            self->finishStorageComparison(token, rows, partial, available);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
#else
    Q_UNUSED(folder)
#endif
}

void DeviceCompanion::pickAndroidStorageComparisonFolder()
{
#ifdef Q_OS_ANDROID
    if (!storageComparisonAvailable()) return;
    clearStorageComparison();
    const auto token = storageComparisonToken_;
    storageCompareAndroidPending_ = QJniObject::callStaticMethod<jboolean>(
        activity, "requestComparisonFolder", "(J)Z", jlong(token));
    if (!storageCompareAndroidPending_) { finishStorageComparison(token, {}, false, false); return; }
    storageComparisonState_ = "working";
    storageComparisonAge_.start();
    emit storageComparisonChanged();
    pollStorageComparisonFolder(token);
#endif
}

void DeviceCompanion::pollStorageComparisonFolder(quint64 token)
{
#ifdef Q_OS_ANDROID
    if (storageComparisonToken_ != token || !storageCompareAndroidPending_) return;
    const auto reply = QJniObject::callStaticObjectMethod(activity, "takeComparisonFolder", "(J)[B", jlong(token));
    if (!reply.isValid()) {
        if (storageComparisonAge_.isValid() && storageComparisonAge_.elapsed() < 60 * 1000) {
            QTimer::singleShot(200, this, [this, token] { pollStorageComparisonFolder(token); });
        } else {
            QJniObject::callStaticMethod<void>(activity, "cancelComparisonFolder", "(J)V", jlong(token));
            storageCompareAndroidPending_ = false;
            finishStorageComparison(token, {}, false, false);
        }
        return;
    }
    storageCompareAndroidPending_ = false;
    QJniEnvironment jni;
    const auto array = reply.object<jbyteArray>();
    const auto size = jni->GetArrayLength(array);
    if (size <= 0 || size > 384 * 1024) { finishStorageComparison(token, {}, false, false); return; }
    QByteArray bytes(size, char(0));
    jni->GetByteArrayRegion(array, 0, size, reinterpret_cast<jbyte *>(bytes.data()));
    const auto value = QJsonDocument::fromJson(bytes).object();
    const auto rows = value.value("entries");
    finishStorageComparison(token, rows.toArray().toVariantList(), value.value("partial").toBool(), rows.isArray());
#else
    Q_UNUSED(token)
#endif
}

QVariantMap DeviceCompanion::storageTransfer() const {
    if (storageTransfer_.name.isEmpty() || state_ != "storageBrowsing") return {};
    return {{"name", storageTransfer_.name}, {"location", storageTransfer_.location},
            {"bytes", storageTransfer_.bytes}, {"total", storageTransfer_.total},
            {"upload", storageTransfer_.upload}, {"retry", storageTransfer_.retry}, {"drag", storageTransfer_.drag},
            {"finalizing", storageAction_ == "write-close"},
            {"batchCount", storageBatch_.count}, {"batchPosition", storageBatch_.copied + 1}};
}

void DeviceCompanion::retryStorageTransfer() {
    if (state_ != "storageBrowsing" || storageBusy() || !storageListingReady_ || storageVolumeList_
            || !storageTransfer_.retry || storageTransfer_.location != storageLocation_) return;
    const auto attempt = storageTransfer_;
    if (attempt.upload) storageUpload(attempt.source);
    else if (attempt.drag) prepareStorageDrag(attempt.name);
    else storageDownload(attempt.name);
}

QString DeviceCompanion::storageDragName() const {
    return storageDragFile_.isEmpty() ? QString() : QFileInfo(storageDragFile_).fileName();
}

bool DeviceCompanion::nativeStorageDrag() const {
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

#ifdef Q_OS_WIN
struct DeviceCompanion::NativeStorageDrag {
    QString leaf, location;
    QByteArray pin;
    quint64 epoch = 0, generation = 0;
    qint64 size = -1, available = 0;
    bool active = true, started = false, opened = false, complete = false, waiting = false;
    HANDLE spool = INVALID_HANDLE_VALUE;
    ~NativeStorageDrag() { closeSpool(); }
    void closeSpool() {
        if (spool != INVALID_HANDLE_VALUE) CloseHandle(std::exchange(spool, INVALID_HANDLE_VALUE));
    }
    bool openSpool() {
        const auto path = QDir::toNativeSeparators(QDir::temp().filePath(
            QStringLiteral("Nearline-shell-copy-") + QUuid::createUuid().toString(QUuid::WithoutBraces))).toStdWString();
        spool = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        return spool != INVALID_HANDLE_VALUE;
    }
    bool seekSpool(qint64 offset) const {
        LARGE_INTEGER position{};
        position.QuadPart = offset;
        return spool != INVALID_HANDLE_VALUE && SetFilePointerEx(spool, position, nullptr, FILE_BEGIN);
    }
    bool push(qint64 offset, const QByteArray &data) const {
        if (data.isEmpty()) return true;
        DWORD written = 0;
        return seekSpool(offset) && WriteFile(spool, data.constData(), DWORD(data.size()), &written, nullptr)
            && written == DWORD(data.size());
    }
    bool pull(qint64 offset, void *target, ULONG count) const {
        DWORD read = 0;
        return seekSpool(offset) && ReadFile(spool, target, DWORD(count), &read, nullptr) && read == DWORD(count);
    }
};

bool DeviceCompanion::nativeDragCurrent(const NativeStorageDrag &drag) const {
    return drag.active && nativeDrag_.get() == &drag && storageEpoch_ == drag.epoch
        && storageDragGeneration_ == drag.generation && state_ == "storageBrowsing"
        && storageListingReady_ && !storageVolumeList_ && storageLocation_ == drag.location
        && !drag.pin.isEmpty() && wire_.peerFingerprint() == drag.pin;
}

bool DeviceCompanion::sendNativeDragRead(const QString &action, const QJsonObject &args) {
    if (!nativeDrag_ || !nativeDragCurrent(*nativeDrag_) || !storageAction_.isEmpty()) return false;
    auto request = args;
    request.insert("action", action);
    if (!wire_.sendStorageRequest(request)) return false;
    storageAction_ = action;
    storageRequestAge_.start();
    emit changed();
    return true;
}

void DeviceCompanion::receiveNativeDragRead(const QString &action, const QJsonObject &response) {
    const auto drag = nativeDrag_;
    if (!drag || !nativeDragCurrent(*drag)) return;
    if (!response.value("ok").toBool()) {
        drag->active = false;
    } else if (action == "read-open") {
        drag->opened = response.value("size").toInteger(-1) == drag->size;
        drag->active = drag->opened;
    } else {
        const auto data = QByteArray::fromBase64Encoding(response.value("data").toString().toLatin1(),
                                            QByteArray::AbortOnBase64DecodingErrors);
        const bool done = response.value("done").toBool();
        const auto remaining = drag->size - drag->available;
        if (!data || data.decoded.size() > LinkedStorageHost::Chunk || data.decoded.size() > remaining
                || (data.decoded.isEmpty() && !done) || (done && data.decoded.size() != remaining)
                || (!done && data.decoded.size() == remaining)
                || !drag->push(drag->available, data.decoded)) {
            drag->active = false;
        } else {
            drag->available += data.decoded.size();
            drag->complete = done;
            storageTransfer_.bytes = drag->available;
            storageAge_.restart();
            wire_.noteStorageProgress();
        }
    }
    emit changed();
}
#endif

void DeviceCompanion::startNativeStorageDrag(const QString &name) {
#ifdef Q_OS_WIN
    if (state_ != "storageBrowsing" || storageBusy() || !storageListingReady_ || storageVolumeList_
            || !nearline::explorer::validPart(name) || !(GetKeyState(VK_LBUTTON) & 0x8000)) return;
    qint64 bytes = -1;
    for (const auto &row : storageRows_) {
        const auto info = row.toMap();
        if (info.value("name").toString() == name && !info.value("directory").toBool()) {
            bool sizeOk = false;
            const auto candidate = info.value("size").toLongLong(&sizeOk);
            if (sizeOk) bytes = candidate;
            break;
        }
    }
    if (bytes < 0 || wire_.peerFingerprint().isEmpty()) return;
    clearStorageDrag();
    auto drag = std::make_shared<NativeStorageDrag>();
    drag->leaf = name;
    drag->location = storageLocation_;
    drag->pin = wire_.peerFingerprint();
    drag->size = bytes;
    drag->epoch = storageEpoch_;
    drag->generation = storageDragGeneration_;

    const QPointer<DeviceCompanion> self(this);
    auto *const owner = QThread::currentThread();
    const auto current = [self, drag, owner] {
        // Standard COM marshaling returns calls to the originating STA.
        // Never access Qt state if a target calls directly from another thread.
        return QThread::currentThread() == owner && self && self->nativeDragCurrent(*drag);
    };
    const auto request = [self, drag, current](const QString &action, const QJsonObject &args = {}) {
        if (!current() || drag->waiting) return false;
        QScopedValueRollback<bool> waiting(drag->waiting, true);
        QEventLoop loop;
        QObject::connect(self.data(), &DeviceCompanion::changed, &loop, [&] {
            if (!current() || self->storageAction_.isEmpty()) loop.quit();
        });
        QTimer::singleShot(15000, &loop, &QEventLoop::quit);
        if (!self->sendNativeDragRead(action, args)) return false;
        if (current() && !self->storageAction_.isEmpty()) loop.exec();
        return current() && self->storageAction_.isEmpty();
    };

    using namespace NearlineWindowsVirtualFile;
    const auto opened = [self, drag, current, request](IStream **stream) -> HRESULT {
        if (!current() || drag->waiting) return STG_E_REVERTED;
        if (!drag->started) {
            // This callback cannot run during hover. No temp file or network
            // read exists until the copy gesture has actually been released.
            if (!drag->openSpool()) return STG_E_MEDIUMFULL;
            drag->started = true;
            self->storageTransfer_ = {drag->leaf, drag->location, {}, drag->size, 0, false, false, false};
            if (!request(QStringLiteral("read-open"), {{QStringLiteral("name"), drag->leaf}})
                    || !drag->opened) return STG_E_REVERTED;
            if (drag->size == 0 && (!request(QStringLiteral("read")) || !drag->complete))
                return STG_E_READFAULT;
        }
        if (!drag->opened) return STG_E_REVERTED;
        return createStream(drag->leaf.toStdWString(), std::uint64_t(drag->size),
            [drag, current, request](std::uint64_t at, void *target, ULONG count, ULONG *out) -> HRESULT {
                *out = 0;
                if (!current() || drag->waiting) return STG_E_REVERTED;
                const auto end = qint64(at + count); // bounded against advertised signed file size by IStream
                while (drag->available < end && !drag->complete)
                    if (!request(QStringLiteral("read"))) return STG_E_READFAULT;
                if (!current() || drag->available < end || (end == drag->size && !drag->complete)
                        || !drag->pull(qint64(at), target, count))
                    return STG_E_READFAULT;
                *out = count;
                return S_OK;
            }, stream);
    };
    const auto initialized = OleInitialize(nullptr);
    if (FAILED(initialized)) return;
    nativeDrag_ = drag;
    storageDragging_ = true;
    IDataObject *data = nullptr;
    IDropSource *source = nullptr;
    const auto creation = createDrag(name.toStdWString(), std::uint64_t(bytes), opened, current, &data, &source);
    DWORD result = DROPEFFECT_NONE;
    HRESULT outcome = creation;
    if (SUCCEEDED(creation)) {
        outcome = DoDragDrop(data, source, DROPEFFECT_COPY, &result);
        source->Release();
        data->Release();
    }
    OleUninitialize();
    if (!self || self->nativeDrag_ != drag) return;
    const bool success = drag->active && drag->complete && outcome == DRAGDROP_S_DROP && result == DROPEFFECT_COPY;
    const bool incomplete = drag->started && !drag->complete;
    drag->active = false;
    drag->closeSpool();
    self->nativeDrag_.reset();
    self->storageDragging_ = false;
    self->storageTransfer_ = {};
    if (incomplete) {
        self->stop(); // host owns a sequential handle until eof or disconnect
        self->setState("idle", tr("The Explorer copy stopped before the file was read. Reopen Device Storage to retry."));
    } else if (self->state_ == "storageBrowsing") {
        self->setState("storageBrowsing", success ? tr("Windows accepted the copy. Check the destination in Explorer.")
            : tr("No Explorer copy completed. The original wasn’t moved."));
    }
#else
    Q_UNUSED(name)
#endif
}

void DeviceCompanion::clearStorageDrag() {
#ifdef Q_OS_WIN
    if (nativeDrag_) {
        nativeDrag_->active = false;
        nativeDrag_->closeSpool();
        nativeDrag_.reset();
        storageDragging_ = false;
    } else if (storageDragging_) QDrag::cancel();
#endif
    ++storageDragGeneration_;
    storagePreparingDrag_ = false;
    storageDragFile_.clear();
    storageDragDir_.reset();
}

void DeviceCompanion::discardStorageDrag() {
    if (storageBusy() || storageDragging_) return;
    const bool ready = !storageDragFile_.isEmpty();
    clearStorageDrag();
    if (ready && state_ == "storageBrowsing") message_ = tr("Temporary drag copy discarded.");
    emit changed();
}

bool DeviceCompanion::prepareStorageDrag(const QString &name) {
#ifdef Q_OS_WIN
    if (state_ != "storageBrowsing" || storageBusy() || !storageListingReady_ || storageVolumeList_
            || storageDragging_ || storageDragHandOffs_ >= 4) return false;
    static const QRegularExpression reserved(QStringLiteral(
        "^((CON|PRN|AUX|NUL|CONIN[$]|CONOUT[$]|COM[1-9¹²³]|LPT[1-9¹²³]))$"),
        QRegularExpression::CaseInsensitiveOption);
    if (!nearline::explorer::validPart(name)
            || reserved.match(name.section(u'.', 0, 0).trimmed()).hasMatch()) {
        setState("storageBrowsing", tr("This file name cannot be used in Windows Explorer."));
        return false;
    }
    bool regular = false;
    for (const auto &row : storageRows_) {
        const auto info = row.toMap();
        if (info.value("name").toString() == name && !info.value("directory").toBool()) {
            regular = true;
            break;
        }
    }
    if (!regular) return false;
    clearStorageDrag();
    storageDragDir_ = std::make_shared<QTemporaryDir>(QDir::temp().filePath(QStringLiteral("Nearline-copy-XXXXXX")));
    if (!storageDragDir_->isValid()) {
        clearStorageDrag();
        setState("storageBrowsing", tr("Could not prepare a temporary file for dragging."));
        return false;
    }
    const auto folder = storageDragDir_->path();
    beginStorageDownload(name, folder, true);
    if (storagePreparingDrag_) return true;
    clearStorageDrag();
#else
    Q_UNUSED(name)
#endif
    return false;
}

void DeviceCompanion::startStorageDrag() {
#ifdef Q_OS_WIN
    if (state_ != "storageBrowsing" || storageBusy() || storageDragging_ || !storageDragDir_
            || storageDragFile_.isEmpty() || storageDragHandOffs_ >= 4
            || !(QGuiApplication::mouseButtons() & Qt::LeftButton)) return;
    const auto file = QFileInfo(storageDragFile_);
    if (!file.isFile() || file.isSymLink() || file.absolutePath() != storageDragDir_->path()) {
        discardStorageDrag();
        return;
    }
    // Hold the explicit temporary copy while the native target reads it.
    auto payloadStorage = storageDragDir_;
    const auto generation = storageDragGeneration_;
    auto *drag = new QDrag(this);
    auto *data = new QMimeData;
    data->setUrls({QUrl::fromLocalFile(file.filePath())});
    drag->setMimeData(data);
    storageDragging_ = true;
    emit changed();
    const auto outcome = drag->exec(Qt::CopyAction, Qt::CopyAction);
    storageDragging_ = false;
    if (outcome == Qt::CopyAction) {
        ++storageDragHandOffs_;
        QTimer::singleShot(5 * 60 * 1000, this, [this, payloadStorage] {
            --storageDragHandOffs_;
            emit changed();
        });
    }
    if (generation == storageDragGeneration_) {
        clearStorageDrag();
        if (state_ == "storageBrowsing")
            message_ = outcome == Qt::CopyAction ? tr("Windows accepted the copy. Check the destination in Explorer.")
                : tr("Drag canceled. The temporary copy was discarded.");
    }
    emit changed();
#endif
}

void DeviceCompanion::storageDownload(const QString &name) {
    if (state_ != "storageBrowsing" || storageBusy() || storageDragging_) return;
    clearStorageDrag();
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
    beginStorageDownload(name, dir, false);
}

void DeviceCompanion::beginStorageDownload(const QString &name, const QString &dir, bool forDrag) {
    if (state_ != "storageBrowsing" || storageBusy() || !storageListingReady_ || storageVolumeList_
        || name.isEmpty() || name.size() > 180
        || name == "." || name == ".." || name.contains(u'/') || name.contains(u'\\')
        || name.contains(u':') || name.contains(QChar(0))) return;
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
    storageTransfer_ = {name, storageLocation_, {}, -1, 0, false, false, forDrag};
    storagePreparingDrag_ = forDrag;
    if (forDrag) storageDragFile_.clear();
    message_.clear();
    if (!sendStorage("read-open", {{"name", name}})) {
        storageDownload_.reset();
        storageTransfer_ = {};
        if (forDrag) clearStorageDrag();
        emit changed();
    }
}

bool DeviceCompanion::storageUpload(const QUrl &source) {
    if (state_ != "storageBrowsing" || storageBusy() || !storageListingReady_ || storageVolumeList_) return false;
    const auto path = source.isLocalFile() ? source.toLocalFile()
#ifdef Q_OS_ANDROID
        : source.scheme() == "content" ? source.toString(QUrl::FullyEncoded)
#endif
        : QString();
    const QFileInfo sourceInfo(path);
    if (source.isLocalFile() && (!sourceInfo.isFile() || sourceInfo.isSymLink())) {
        setState("storageBrowsing", withCode(DiagnosticCode::LinkedTransferSourceUnreadable,
            tr("Choose a regular local file, not a folder or a shortcut.")));
        return false;
    }
    QString name = sourceInfo.fileName();
#ifdef Q_OS_ANDROID
    if (source.scheme() == "content") {
        const auto uri = QJniObject::fromString(path);
        name = QJniObject::callStaticObjectMethod(activity, "documentName",
            "(Ljava/lang/String;)Ljava/lang/String;", uri.object<jstring>()).toString();
    }
#endif
    if (path.isEmpty() || name.isEmpty() || name.size() > 180) return false;
    auto input = std::make_unique<QFile>(path);
    if (!input->open(QIODevice::ReadOnly)) {
        setState("storageBrowsing", withCode(DiagnosticCode::LinkedTransferSourceUnreadable,
            tr("Nearline could not open that file for reading.")));
        return false;
    }
    const auto size = input->size();
    if (size < 0) {
        setState("storageBrowsing", withCode(DiagnosticCode::LinkedTransferInvalidLength,
            tr("Nearline could not determine the file size. Choose a local copy.")));
        return false;
    }
    storageRemaining_ = size;
    storageUpload_ = std::move(input);
    storageTransfer_ = {name, storageLocation_, source, size, 0, true, false};
    message_.clear();
    if (sendStorage("write-open", {{"name", name}, {"size", storageRemaining_}})) return true;
    storageUpload_.reset();
    storageTransfer_ = {};
    emit changed();
    return false;
}

bool DeviceCompanion::storageUploadBatch(const QVariantList &sources) {
    if (state_ != "storageBrowsing" || storageBusy() || !storageListingReady_ || storageVolumeList_
            || storageBatch_.count || sources.isEmpty()) return false;
    constexpr int batchLimit = 32;
    QList<QUrl> queue;
    QSet<QString> names;
    if (sources.size() <= batchLimit) {
        for (const auto &source : sources) {
            const auto url = source.toUrl();
            if (!url.isLocalFile() || !url.host().isEmpty() || url.hasQuery() || url.hasFragment()) break;
            const QFileInfo file(url.toLocalFile());
            const auto name = file.fileName();
            if (!file.isFile() || file.isSymLink() || name.isEmpty() || name.size() > 180
                    || names.contains(name.toCaseFolded())) break;
            names.insert(name.toCaseFolded());
            queue.append(url);
        }
    }
    if (queue.size() != sources.size()) {
        setState("storageBrowsing", withCode(DiagnosticCode::LinkedTransferInvalidSelection,
            tr("Choose up to 32 regular local files with different names. The selection was not copied.")));
        return false;
    }
    if (queue.size() == 1) return storageUpload(queue.constFirst());
    storageBatch_ = {queue, storageLocation_, int(queue.size()), 0};
    const auto first = storageBatch_.remaining.takeFirst();
    if (storageUpload(first)) return true;
    storageBatch_ = {};
    return false;
}

void DeviceCompanion::nextUpload() {
    if (!storageUpload_) { stop(); return; }
    if (!storageRemaining_) {
        if (!storageUpload_->atEnd()) { stop(); return; }
        sendStorage("write-close");
        return;
    }
    const auto data = storageUpload_->read(qMin<qint64>(LinkedStorageHost::Chunk, storageRemaining_));
    if (data.isEmpty()) {
        stop();
        setState("idle", withCode(DiagnosticCode::LinkedTransferSourceUnreadable,
            tr("The source file became unavailable or changed during the upload.")));
        return;
    }
    storageRemaining_ -= data.size();
    sendStorage("write", {{"data", QString::fromLatin1(data.toBase64())}});
}

void DeviceCompanion::receiveStorage(const QJsonObject &response) {
    if (state_ != "storageBrowsing" || storageAction_.isEmpty()) { stop(); return; }
    const auto action = storageAction_;
    storageAction_.clear();
#ifdef Q_OS_WIN
    if (nativeDrag_ && (action == "read" || action == "read-open")) {
        receiveNativeDragRead(action, response);
        return;
    }
#endif
    if (action.startsWith("explorer-")) {
        const auto bytes = QJsonDocument(response).toJson(QJsonDocument::Compact) + '\n';
        if (!explorerWorker_ || bytes.size() > 64 * 1024 || explorerWorker_->bytesToWrite() != 0
                || explorerWorker_->write(bytes) != bytes.size()) { stop(); return; }
        emit changed();
        return;
    }
    if (!response.value("ok").toBool()) {
        storageCompletion_.clear();
        if (storagePreparingDrag_) clearStorageDrag();
        const auto batch = std::exchange(storageBatch_, StorageBatch{});
        const auto stopped = batch.count > 1
            ? tr("Batch stopped after %1 of %2 files were copied. ").arg(batch.copied).arg(batch.count) : QString{};
        const bool streaming = action == "read" || action == "write" || action == "write-close";
        storageUpload_.reset(); storageDownload_.reset();
        if (streaming) {
            stop();
            setState("idle", withCode(DiagnosticCode::LinkedFolderLostDuringTransfer, stopped + tr("Transfer stopped because the shared location became unavailable.")));
        } else {
            const bool browsing = action == "list" || action == "enter" || action == "back";
            if ((action == "read-open" || action == "write-open") && !storageTransfer_.name.isEmpty())
                storageTransfer_.retry = true;
            const auto reason = response.value("error").toString();
            if (action == "rename") {
                if (reason == "rename-invalid")
                    setState("storageBrowsing", withCode(DiagnosticCode::StorageRenameInvalid,
                        tr("The item is no longer listed or the new name is invalid. Refresh and try again.")));
                else if (reason == "rename-exists")
                    setState("storageBrowsing", withCode(DiagnosticCode::StorageRenameExists,
                        tr("That name is already in use. Nothing was replaced.")));
                else if (reason == "rename-unsupported")
                    setState("storageBrowsing", withCode(DiagnosticCode::StorageRenameUnsupported,
                        tr("This storage cannot rename without replacing files. Nothing was changed.")));
                else setState("storageBrowsing", withCode(DiagnosticCode::StorageRenameFailed,
                    tr("Could not rename this item. Check that it is still available and writable on the linked device.")));
            } else if ((action == "read-open" || action == "write-open") && reason == "invalid-file-length")
                setState("storageBrowsing", withCode(DiagnosticCode::LinkedTransferInvalidLength,
                    stopped + tr("The linked device could not determine the file size.")));
            else if (browsing && reason == "windows-volume-unavailable")
                setState("storageBrowsing", withCode(DiagnosticCode::WindowsVolumeUnavailable,
                    tr("That drive is no longer available. Check it on the PC, then refresh the drive list.")));
            else if (browsing && reason == "windows-browse-denied")
                setState("storageBrowsing", withCode(DiagnosticCode::WindowsOwnerAccessDenied,
                    tr("Windows denied access. Check that the signed-in user can open this drive in File Explorer.")));
            else if (browsing && reason == "windows-volume-identity")
                setState("storageBrowsing", withCode(DiagnosticCode::WindowsVolumeUnverified,
                    tr("Nearline could not verify this local drive. Mapped, redirected, or recently changed drives cannot be opened.")));
            else if (browsing && reason == "windows-enumeration")
                setState("storageBrowsing", withCode(DiagnosticCode::WindowsBrowseFailed,
                    tr("Windows could not read this folder listing. Open it on the PC to check that it is available.")));
            else setState("storageBrowsing", withCode(DiagnosticCode::StorageOperationFailed,
                stopped + tr("The shared device could not complete that operation. Check the file or folder and try again.")));
        }
        return;
    }
    if (action == "write" || (action == "read" && !response.value("data").toString().isEmpty())) {
        storageAge_.restart();
        wire_.noteStorageProgress();
    }
    if (action == "list" || action == "enter" || action == "back") {
        const auto rowsValue = response.value("rows");
        const auto rows = rowsValue.toArray();
        if (!rowsValue.isArray() || rows.size() > NearlineFolderCompare::EntryLimit) { stop(); return; }
        storageRows_ = rows.toVariantList();
        storageLocation_ = response.value("location").toString().left(2300);
        storageCanGoBack_ = response.value("back").toBool();
        storageVolumeList_ = response.value("volumes").toBool(false);
        storageRenameAvailable_ = response.value("rename").toBool(false) && !storageVolumeList_;
        storageListingReady_ = !storageLocation_.isEmpty();
        storageListingPartial_ = response.value("truncated").toBool();
        // A successful retry must clear the prior drive/list error.
        message_ = !storageCompletion_.isEmpty() ? storageCompletion_
            : storageListingPartial_ ? tr("This preview shows up to 120 entries per folder.")
            : storageVolumeList_ ? tr("Choose a drive or storage volume.") : QString{};
        storageCompletion_.clear();
    } else if (action == "read-open") {
        storageRemaining_ = response.value("size").toInteger(-1);
        if (storageRemaining_ < 0) {
            stop();
            setState("idle", withCode(DiagnosticCode::LinkedTransferInvalidLength,
                tr("The linked device sent an invalid file size.")));
            return;
        }
        storageTransfer_.total = storageRemaining_;
        sendStorage("read");
    } else if (action == "read") {
        const auto data = QByteArray::fromBase64Encoding(response.value("data").toString().toLatin1(),
                                            QByteArray::AbortOnBase64DecodingErrors);
        const auto done = response.value("done").toBool();
        if (!data || !storageDownload_ || data.decoded.size() > LinkedStorageHost::Chunk
            || data.decoded.size() > storageRemaining_ || (data.decoded.isEmpty() && !done)) { stop(); return; }
        if (storageDownload_->write(data.decoded) != data.decoded.size()) {
            stop();
            setState("idle", withCode(DiagnosticCode::LinkedTransferDestinationWrite,
                tr("Could not write the download. Check free space and folder access.")));
            return;
        }
        storageRemaining_ -= data.decoded.size();
        storageTransfer_.bytes += data.decoded.size();
        if (done) {
            if (storageRemaining_ != 0 || !storageDownload_->flush() || !storageDownload_->rename(storageDestination_)) {
                stop();
                setState("idle", withCode(DiagnosticCode::LinkedDownloadWouldOverwrite, tr("Download not saved. An existing file was not overwritten.")));
                return;
            }
            storageDownload_->setAutoRemove(false);
            storageDownload_.reset();
            storageTransfer_ = {};
            if (storagePreparingDrag_ && storageDragDir_) {
                storagePreparingDrag_ = false;
                storageDragFile_ = storageDestination_;
                const auto expiry = storageDragGeneration_;
                QTimer::singleShot(2 * 60 * 1000, this, [this, expiry] {
                    if (expiry == storageDragGeneration_ && !storageDragging_) discardStorageDrag();
                });
                setState("storageBrowsing", tr("Temporary copy is ready to drag to File Explorer."));
            } else {
                setState("storageBrowsing", tr("Saved to %1").arg(QDir::toNativeSeparators(storageDestination_)));
            }
        } else sendStorage("read");
    } else if (action == "write-open" || action == "write") {
        storageTransfer_.bytes = storageTransfer_.total - storageRemaining_;
        nextUpload();
    } else if (action == "write-close" || action == "mkdir" || action == "remove" || action == "rename") {
        if (action == "rename") storageCompletion_ = tr("Item renamed on the linked device.");
        storageUpload_.reset();
        if (action == "write-close" && storageBatch_.count > 1) {
            ++storageBatch_.copied;
            if (!storageBatch_.remaining.isEmpty()) {
                const auto next = storageBatch_.remaining.takeFirst();
                if (storageBatch_.location == storageLocation_ && storageUpload(next)) return;
                const auto batch = std::exchange(storageBatch_, StorageBatch{});
                storageTransfer_ = {};
                if (state_ == "storageBrowsing")
                    setState("storageBrowsing", tr("Batch stopped after %1 of %2 files were copied. %3")
                        .arg(batch.copied).arg(batch.count).arg(message_));
                return;
            }
            storageCompletion_ = tr("Copied %1 files to the linked device.").arg(storageBatch_.copied);
            storageBatch_ = {};
        } else if (action == "write-close" && !storageTransfer_.name.isEmpty()) {
            storageCompletion_ = tr("Copied %1 to the linked device.").arg(storageTransfer_.name);
        }
        storageRefresh();
    }
    emit changed();
}

void DeviceCompanion::resetStorage() {
    stopExplorerWorker();
    ++storageEpoch_;
    clearStorageComparison();
    storageListingPartial_ = storageListingReady_ = false;
#ifdef Q_OS_ANDROID
    if (requestedStorage() && storageAndroidSession_)
        QJniObject::callStaticMethod<void>(activity, "stopDeviceStorage", "(J)V", jlong(storageAndroidSession_));
#endif
    storageServing_ = storageCanGoBack_ = false;
    storageVolumeList_ = true;
    storageRenameAvailable_ = false;
    storageRows_.clear(); storageAction_.clear(); storageLocation_.clear(); storageDestination_.clear();
    storageRemaining_ = 0;
    storageBatch_ = {};
    storageTransfer_ = {};
    storageCompletion_.clear();
    storageDownload_.reset(); storageUpload_.reset();
    clearStorageDrag();
    storageAge_.invalidate(); storageRequestAge_.invalidate();
    auto host = storageHost_;
    if (storageWorker_ && storageThread_.isRunning())
        QMetaObject::invokeMethod(storageWorker_, [host] { host->stop(); }, Qt::QueuedConnection);
}
