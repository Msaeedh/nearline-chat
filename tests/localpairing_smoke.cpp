#include "localpairing.h"
#include "linkedclipboard.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QImage>
#include <QStandardPaths>
#include "peerhub.h"
#include "localtasksync.h"
#include "taskstore.h"
#include "devicesessionwire.h"
#include "trusteddeviceaccess.h"
#include "linkedscheduleinbox.h"
#include "systemmicformat.h"
#include "presenterhost.h"
#include "presenterlink.h"
#include <QSslSocket>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTimer>
#include <QVariantMap>
#include <cstdio>

int main(int argc, char **argv) {
    std::unique_ptr<QCoreApplication> owner;
    if (argc == 4 && QByteArray(argv[3]) == "clipboard")
        owner = std::make_unique<QGuiApplication>(argc, argv);
    else owner = std::make_unique<QCoreApplication>(argc, argv);
    auto &app = *owner;
    app.setApplicationName("NearlineLocalPairingSmoke");
    app.setOrganizationName("NearlineTest");
    const auto args = app.arguments();
    if (args.size() != 4) return 2;
    if (args[3] == "clipboard" || args[3] == "clipboard-id")
        app.setOrganizationName("NearlineFixture");
    const auto role = args[1];
    const QDir coordination(args[2]);
    const bool phone = role.startsWith("phone");
    const auto own = QStringLiteral("fixture-") + role;
    const auto other = phone ? QStringLiteral("fixture-pc") : QStringLiteral("fixture-phone");
    const bool phoneCancel = args[3] == "cancel", pcCancel = args[3] == "cancel-pc";
    const bool expire = args[3] == "expire", unpairedReload = args[3] == "unpaired-reload";
    const bool cancel = phoneCancel || pcCancel || expire;
    const bool presenterTest = args[3] == "presenter-pair";
    const bool handshake = args[3] == "pair" || presenterTest || cancel;
    auto fileRead = [&](const QString &name) {
        QFile f(coordination.filePath(name));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
    };
    auto fileWrite = [&](const QString &name, const QByteArray &v) {
        QFile f(coordination.filePath(name));
        return f.open(QIODevice::WriteOnly) && f.write(v) == v.size();
    };
    PeerHub::DiscoveryOptions options;
    options.bindPort = qEnvironmentVariableIntValue(phone ? "PAIR_PHONE_UDP" : "PAIR_PC_UDP");
    options.loopbackTargets = {quint16(qEnvironmentVariableIntValue(phone ? "PAIR_PC_UDP" : "PAIR_PHONE_UDP"))};
    options.heartbeatMs = 150;
    options.expiryMs = 3500;
    options.savePreferences = options.saveHistory = args[3] == "clipboard" || args[3] == "clipboard-id";
    if (options.savePreferences) {
        options.bindPort = qEnvironmentVariableIntValue("CLIPBOARD_PORT");
        options.loopbackTargets.clear();
        for (const auto &port : qEnvironmentVariable("CLIPBOARD_TARGETS").split(','))
            if (const auto n = port.toUShort()) options.loopbackTargets.append(n);
    }
    options.loopbackSimulatedPhone = phone;
    PeerHub hub(options);
    if (args[3] == "clipboard-id") {
        const auto base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        const auto pin = NearlineSecurity::deviceFingerprint();
        return pin.size() == 32 && fileWrite(own + ".pin", pin.toHex())
            && fileWrite(own + ".id", hub.localTransferIdentity().toLatin1())
            && fileWrite(own + ".data", base.toUtf8()) ? 0 : 119;
    }
    if (handshake && !fileWrite(own + ".id", hub.localTransferIdentity().toLatin1())) return 33;
    const auto selfId = QString::fromLatin1(fileRead(own + ".id"));
    LocalPairing pairing;
    pairing.useNearby(&hub);
    if (phone && expire) pairing.shortenPhoneApprovalTimeoutForTest();
    const auto selfName = phone ? QStringLiteral("Phone owner profile") : QStringLiteral("Windows requester");
    const auto peerName = phone ? QStringLiteral("Windows requester") : QStringLiteral("Phone owner profile");
    pairing.setSelf(selfId, selfName, phone ? QStringLiteral("phone") : QStringLiteral("pc"));
    const auto selfPin = NearlineSecurity::deviceFingerprint();
    // Publish the expected identity once. Relaunch modes verify the existing
    // fixture instead of truncating the pin while the other process reads it.
    if (selfPin.size() != 32 || (handshake ? !fileWrite(own + ".pin", selfPin.toHex())
                                         : fileRead(own + ".pin") != selfPin.toHex())) return 3;
    if (unpairedReload) {
        const auto peerPin = QByteArray::fromHex(fileRead(other + ".pin"));
        const auto peerId = QString::fromLatin1(fileRead(other + ".id"));
        return pairing.devices().isEmpty() && pairing.verifiedPeer(peerPin).isEmpty()
            && pairing.pairingPermissions(peerId) == -1 ? 0 : 90;
    }
    if (args[3] == "tasks" || args[3] == "tasks-reconnect") {
        const auto peerPin = QByteArray::fromHex(fileRead(other + ".pin"));
        if (pairing.verifiedPeer(peerPin) != QString::fromLatin1(fileRead(other + ".id"))) return 16;
        TaskStore tasks(coordination.filePath(own + ".tasks.json"));
        const auto due = qint64(1797163200000LL);
        const bool reconnect = args[3] == "tasks-reconnect";
        const auto secondDue = due + 120000;
        if (reconnect) {
            // Previous processes exited. The same saved pairing and tasks
            // must survive while these two devices independently add work.
            if (tasks.tasks().size() != 2 || !tasks.takeDueReminders(due).isEmpty()
                || !tasks.saveWithReminder({}, own + "-timed", {}, secondDue, {}, {}, 0)
                || !tasks.saveWithReminder({}, own + "-no-alert", {}, 0, {}, {}, 0)) return 17;
        } else if (!tasks.saveWithReminder({}, own, {}, due, {}, {}, 0)) return 17;
        const auto round = reconnect ? ".reconnect" : ".first";
        LocalTaskSync sync(&tasks, &pairing);
        sync.setNotificationState(phone ? 1 : 2);
        sync.setEnabled(true);
        if (!sync.port() || !fileWrite(own + ".task-port" + round, QByteArray::number(sync.port()))) return 18;
        QTimer poll;
        poll.setInterval(50);
        bool configured = false, finished = false;
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            if (!configured) {
                const auto port = fileRead(other + ".task-port" + round).toInt();
                if (port <= 0) return;
                sync.setRoutes({QVariantMap{{"address", QStringLiteral("127.0.0.1")},
                                            {"port", port}, {"fingerprint", peerPin}, {"reminders", true}, {"taskStatus", true}}});
                configured = true;
            }
            const int expectedRows = reconnect ? 6 : 2;
            if (!finished && tasks.tasks().size() == expectedRows) {
                for (const auto &row : tasks.tasks()) {
                    const auto entry = row.toMap();
                    const auto title = entry.value("title").toString();
                    const auto expectedDue = title.endsWith("-no-alert") ? 0
                        : (title.endsWith("-timed") ? secondDue : due);
                    if (entry.value("reminder").toLongLong() != expectedDue) { app.exit(21); return; }
                }
                const auto expectedDue = reconnect ? secondDue : due;
                if (tasks.takeDueReminders(expectedDue - 1).size() != 0
                    || tasks.takeDueReminders(expectedDue).size() != 2
                    || !tasks.takeDueReminders(expectedDue).isEmpty()) { app.exit(22); return; }
                finished = true;
                if (!fileWrite(own + ".tasks-ready" + round, "ok")) { app.exit(19); return; }
            }
            const auto observed = sync.deviceStatuses().value(0).toMap().value("status").toString();
            const auto expected = phone ? QStringLiteral("ready") : QStringLiteral("off");
            // Another digest exchange after replay must confirm the same snapshot
            // and must not duplicate tasks or fire an already delivered reminder.
            if (finished && observed == expected && fileRead(other + ".tasks-ready" + round) == "ok") {
                if (tasks.tasks().size() != expectedRows || !tasks.takeDueReminders(secondDue).isEmpty()) { app.exit(23); return; }
                poll.stop();
                QTimer::singleShot(800, &app, [&] { app.exit(0); });
            }
        });
        poll.start();
        QTimer::singleShot(11000, &app, [&] { app.exit(20); });
        return app.exec();
    }
    if (args[3] == "reload") {
        const auto pin = QByteArray::fromHex(fileRead(other + ".pin"));
        const auto otherId = QString::fromLatin1(fileRead(other + ".id"));
        pairing.setSelf(selfId, QStringLiteral("Renamed after restart"), phone ? QStringLiteral("phone") : QStringLiteral("pc"));
        const auto row = pairing.devices().value(0).toMap();
        const bool restored = pairing.verifiedPeer(pin) == otherId && pairing.pairingPermissions(otherId) == (phone ? 0 : 32)
            && pairing.pairingScope(otherId).size() == 32
            && pairing.pairingScope(otherId).toHex() == fileRead(own + ".pair-scope")
            && row.value("device_name") == peerName
            && row.value("device_suffix").toString().size() == 4
            && row.value("device_suffix").toString().toLatin1() == fileRead(own + ".suffix")
            && row.value("device_label").toString().startsWith((phone ? peerName : QStringLiteral("My test phone")) + QStringLiteral(" ["))
            && !pairing.forget(otherId);
        if (!restored || !pairing.unpair(otherId) || !pairing.devices().isEmpty()
            || !pairing.knownDevices().isEmpty() || !pairing.verifiedPeer(pin).isEmpty()
            || !pairing.rememberedPeer(pin).isEmpty() || pairing.pairingPermissions(otherId) >= 0
            || !pairing.pairingScope(otherId).isEmpty())
            return 4;
        LocalPairing afterUnpair;
        afterUnpair.setSelf(selfId, selfName, phone ? QStringLiteral("phone") : QStringLiteral("pc"));
        const auto unpaired = afterUnpair.unpairedDevices().value(0).toMap();
        if (unpaired.value("device_id").toString() != otherId
            || unpaired.value("device_label") != row.value("device_label")
            || unpaired.contains("fingerprint") || !afterUnpair.verifiedPeer(pin).isEmpty()
            || !afterUnpair.forget(otherId) || !afterUnpair.unpairedDevices().isEmpty())
            return 5;
        LocalPairing afterForget;
        afterForget.setSelf(selfId, selfName, phone ? QStringLiteral("phone") : QStringLiteral("pc"));
        return afterForget.unpairedDevices().isEmpty() && afterForget.devices().isEmpty() ? 0 : 6;
    }
    hub.setDisplayName(selfName);
    QObject::connect(&hub, &PeerHub::peersChanged, &app, [&] {
        pairing.setRoutes(hub.offlinePairingRoutes());
    });
    hub.setActive(true);
    if (args[3] == "clipboard") {
        const auto otherId = QString::fromLatin1(fileRead(other + ".id"));
        const auto otherPin = QByteArray::fromHex(fileRead(other + ".pin"));
        if (otherPin.size() != 32 || pairing.verifiedPeer(otherPin) != otherId) return 120;
        hub.setDeviceSessionReady(true);
        const QByteArray text = "sample linked clipboard data";
        bool enabled = phone, canPaste = phone;
        LinkedClipboard clip(&pairing, &hub, [&] { return enabled; },
            [](const QString &) { return int(NearlineDeviceSession::Policy::Clipboard); },
            [&] { return canPaste; }, !phone, [&] { return phone ? otherId : QString(); });
        auto *system = QGuiApplication::clipboard();
        QImage photo(22, 23, QImage::Format_RGB32);
        photo.fill(Qt::cyan);
        const auto imageMatches = [&] {
            const auto received = system->image();
            return received.size() == photo.size() && received.pixelColor(0, 0) == photo.pixelColor(0, 0);
        };
        int phase = 0;
        QTimer poll;
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            if (role == "phone2") {
                if (phase == 0 && system->text().toUtf8() == text) {
                    if (clip.sendClipboard() || !fileWrite("clipboard-phone2-relayed", "ok")) { app.exit(121); return; }
                    ++phase;
                } else if (phase == 1 && imageMatches()) {
                    if (!fileWrite("clipboard-phone2-image", "ok")) { app.exit(122); return; }
                    app.exit(0);
                }
                return;
            }
            if (phone) {
                if (phase == 0 && hub.deviceSessionAvailability(otherId, otherPin) == PeerHub::NearbySessionFailure::Ready) {
                    system->setText(QString::fromUtf8(text));
                    if (!clip.sendClipboard()) { app.exit(124); return; }
                    ++phase;
                } else if (phase == 1 && !clip.sending()) {
                    if (clip.deliveries().value(0).toMap().value("status") != "Clipboard not allowed"
                        || !fileWrite("clipboard-denied", "ok")) { app.exit(125); return; }
                    ++phase;
                } else if (phase == 2 && fileRead("clipboard-owner-ready") == "ok") {
                    if (!clip.sendClipboard()) { app.exit(126); return; }
                    ++phase;
                } else if (phase == 3 && !clip.sending()) {
                    const auto rows = clip.deliveries();
                    if (rows.size() != 2 || rows.value(0).toMap().value("status") != "Ready to copy on device"
                            || rows.value(1).toMap().value("status") != "Ready to paste"
                            || fileRead("clipboard-phone2-relayed") != "ok") {
                        // Clipboard writing is synchronous; allow the other process to
                        // record its observed system clipboard before checking the marker.
                        if (rows.size() == 2 && rows.value(0).toMap().value("status") == "Ready to copy on device"
                                && rows.value(1).toMap().value("status") == "Ready to paste") return;
                        app.exit(127); return;
                    }
                    if (!fileWrite("clipboard-origin-verified", "ok")) { app.exit(128); return; }
                    ++phase;
                } else if (phase == 4 && imageMatches()) {
                    if (!fileWrite("clipboard-phone-image", "ok")) { app.exit(129); return; }
                    app.exit(0);
                }
                return;
            }
            if (phase == 0 && fileRead("clipboard-denied") == "ok") {
                const auto second = QString::fromLatin1(fileRead("fixture-phone2.id"));
                const auto secondPin = QByteArray::fromHex(fileRead("fixture-phone2.pin"));
                if (hub.deviceSessionAvailability(second, secondPin) != PeerHub::NearbySessionFailure::Ready) return;
                if (clip.pending() || !system->text().isEmpty() || fileRead("clipboard-phone2-relayed") == "ok") {
                    app.exit(130); return;
                }
                enabled = true;
                clip.syncPolicy();
                if (!fileWrite("clipboard-owner-ready", "ok")) { app.exit(131); return; }
                ++phase;
            } else if (phase == 1 && fileRead("clipboard-origin-verified") == "ok") {
                if (!clip.pending() || !system->text().isEmpty() || clip.copyReceived()) { app.exit(132); return; }
                canPaste = true;
                if (!clip.copyReceived() || system->text().toUtf8() != text || clip.sendClipboard()) {
                    app.exit(133); return;
                }
                system->setImage(photo);
                if (!clip.sendClipboard()) { app.exit(134); return; }
                ++phase;
            } else if (phase == 2 && !clip.sending() && fileRead("clipboard-phone-image") == "ok"
                       && fileRead("clipboard-phone2-image") == "ok") {
                for (const auto &row : clip.deliveries())
                    if (row.toMap().value("status") != "Ready to paste") { app.exit(135); return; }
                if (clip.deliveries().size() != 2) { app.exit(136); return; }
                app.exit(0);
            }
        });
        poll.start(35);
        QTimer::singleShot(20000, &app, [&] {
            std::fprintf(stderr, "%s clipboard timed out in phase %d: %s\n", qPrintable(role), phase, qPrintable(clip.status()));
            app.exit(137);
        });
        return app.exec();
    }
    std::unique_ptr<NearlinePresenter::Host> presenterHost;
    std::function<void()> launchPresenterTest;
    if (presenterTest) launchPresenterTest = [&] {
        // Only the Windows renderer is simulated. Real Nearby discovery,
        // saved pairing, authenticated sockets and Presentation Link run here.
        presenterHost = std::make_unique<NearlinePresenter::Host>();
        auto *host = presenterHost.get();
        auto *link = new NearlinePresenter::Link(&pairing, &hub, host, host);
        hub.setDeviceSessionReady(true);
        const auto peerId = QString::fromLatin1(fileRead(other + ".id"));
        const auto peerPin = QByteArray::fromHex(fileRead(other + ".pin"));
        auto phase = std::make_shared<int>(0);
        link->setPhonePermissionCheck([phase, peerId](const QString &id) { return id == peerId && *phase > 0 && *phase < 3; });
        auto *poll = new QTimer(link);
        poll->setInterval(45);
        QObject::connect(poll, &QTimer::timeout, &app, [&, phase, host, link, peerId, peerPin] {
            using Route = PeerHub::NearbySessionFailure;
            if (phone) {
                if (*phase == 0 && hub.deviceSessionAvailability(peerId, peerPin) == Route::Ready) {
                    if (!link->connectPc(peerId)) { app.exit(110); return; }
                    ++*phase;
                } else if (*phase == 1 && link->message().contains("allow Presentation control")) {
                    // A round trip is confirmed by the second wait state below.
                    if (!fileWrite("presenter-waiting-for-permission", "ok")) { app.exit(111); return; }
                    ++*phase;
                } else if (*phase == 2 && link->message().contains("Cover audience display")) {
                    if (link->connected() || !fileWrite("presenter-waiting-for-cover", "ok")) { app.exit(112); return; }
                    ++*phase;
                } else if (*phase == 3 && link->connected()) {
                    if (link->snapshot().value("page").toInt() != 1 || !link->control("jump", 2)) { app.exit(113); return; }
                    ++*phase;
                } else if (*phase == 4 && link->connected() && link->snapshot().value("page").toInt() == 2) {
                    auto *socket = link->findChild<QSslSocket *>();
                    if (!socket) { app.exit(114); return; }
                    socket->abort();
                    if (link->connected()) { app.exit(115); return; }
                    ++*phase;
                } else if (*phase == 5 && link->connected()) {
                    if (link->snapshot().value("page").toInt() != 2 || !fileWrite("presenter-reconnected", "ok")) {
                        app.exit(116); return;
                    }
                    ++*phase;
                } else if (*phase == 6 && !link->connected() && link->message().contains("allow Presentation control")) {
                    if (!fileWrite("presenter-grant-revoked", "ok")) { app.exit(117); return; }
                    app.exit(0);
                }
            } else {
                if (*phase == 0 && fileRead("presenter-waiting-for-permission") == "ok") {
                    ++*phase;
                } else if (*phase == 1 && fileRead("presenter-waiting-for-cover") == "ok") {
                    if (!host->openOutput("fixture output", 0)) { app.exit(118); return; }
                    host->stage({});
                    host->start();
                    host->jump(1);
                    ++*phase;
                } else if (*phase == 2 && fileRead("presenter-reconnected") == "ok") {
                    if (host->page() != 2 || !host->live()) { app.exit(119); return; }
                    ++*phase;
                    link->checkPhonePermission();
                } else if (*phase == 3 && fileRead("presenter-grant-revoked") == "ok") {
                    app.exit(0);
                }
            }
        });
        poll->start();
        QTimer::singleShot(10500, link, [&, phase, link] {
            std::fprintf(stderr, "%s presenter stalled at phase %d: %s\n", qPrintable(role), *phase, qPrintable(link->message()));
            app.exit(120);
        });
    };
    using Caps = NearlineDeviceSession::Policy;
    using LockState = NearlineDeviceLock::State;
    using Failure = DeviceSessionWire::Failure;
    DeviceSessionWire session(&pairing, &hub, true), probe(&pairing, &hub);
    DeviceSessionWire scheduleProbe(&pairing, &hub);
    DeviceSessionWire playback(&pairing, &hub), microphone(&pairing, &hub);
    DeviceSessionWire storage(&pairing, &hub);
    session.setAudioLanes(&playback, &microphone);
    session.setStorageLane(&storage);
    const QByteArray playbackFixture(3840, '\x27');
    bool playbackStarted = false, firstPlaybackReceived = false, lastPlaybackSent = false;
    bool lastPlaybackReceived = false;
    QObject::connect(&playback, &DeviceSessionWire::incomingOffer, &app, [&](const QString &id, quint32 caps) {
        if (phone || caps != Caps::Audio || id != QString::fromLatin1(fileRead(other + ".id"))
                || !playback.approveLocally(Caps::Audio)) app.exit(92);
    });
    QObject::connect(&playback, &DeviceSessionWire::sessionStarted, &app, [&](quint32 caps, bool producing) {
        if (caps != Caps::Audio || producing == phone
                || (!phone && !playback.sendPlayback(playbackFixture, 48000, 2))) app.exit(93);
    });
    QObject::connect(&playback, &DeviceSessionWire::playbackReceived, &app, [&](const QByteArray &pcm, int rate, int channels) {
        if (!phone || rate != 48000 || channels != 2 || pcm != playbackFixture) { app.exit(94); return; }
        if (!firstPlaybackReceived) firstPlaybackReceived = true;
        else if (fileRead("clipboard-round-trip") == "ok" && !lastPlaybackReceived) {
            lastPlaybackReceived = true;
            if (!fileWrite("playback-after-other-tools", "ok")) app.exit(95);
            else session.endVoluntarily();
        } else app.exit(96);
    });
    LinkedScheduleInbox inbox(coordination.filePath(own + ".schedule.json"));
    const qint64 scheduleNow = 1797163200000LL;
    const QJsonObject schedulePlan{{"id", "845dfef3-08db-4c12-930f-312f58d4ff49"},
        {"action", "rooms"}, {"at", scheduleNow + 60000}, {"revision", 1}, {"withdrawn", false}};
    if (phone) inbox.start(scheduleNow);
    bool scheduleStarted = false, scheduleDone = false, gotLock = false;
    int scheduleResponses = 0, scheduleAttempts = 0, lockAttempts = 0;
    inbox.setPermission([&](const QByteArray &pin, const QString &action) {
        return fileRead("schedule-owner-granted") == "ok" && action == "rooms" && pin == QByteArray::fromHex(fileRead(other + ".pin"));
    });
    if (phone) session.setScheduleReceiver([&](const QByteArray &pin, const QJsonObject &plan) {
        if (plan != schedulePlan || pin != QByteArray::fromHex(fileRead(other + ".pin"))) {
            app.exit(85); return QJsonObject{};
        }
        const auto ack = inbox.receive(pin, plan, scheduleNow);
        if (fileRead("schedule-owner-granted") != "ok") {
            if (ack.value("code") != QJsonValue("denied") || !inbox.rows().isEmpty()) app.exit(86);
        } else if (ack.value("code") != QJsonValue("recorded") ||
                   LinkedScheduleInbox(coordination.filePath(own + ".schedule.json")).rows().size() != 1) app.exit(87);
        return ack;
    });
    QObject::connect(&scheduleProbe, &DeviceSessionWire::scheduleReply, &app,
        [&](const QByteArray &pin, const QJsonObject &ack) {
            if (phone || pin != QByteArray::fromHex(fileRead(other + ".pin")) ||
                ack.value("id") != schedulePlan.value("id") || ack.value("revision") != schedulePlan.value("revision") ||
                ack.value("code") != QJsonValue(++scheduleResponses == 1 ? "denied" : "recorded"))
                app.exit(88);
        });
    const auto scheduleAttempt = [&] {
        ++scheduleAttempts;
        return scheduleProbe.submitSchedule(QString::fromLatin1(fileRead(other + ".id")),
                  QByteArray::fromHex(fileRead(other + ".pin")), schedulePlan);
    };
    QObject::connect(&scheduleProbe, &DeviceSessionWire::scheduleSubmissionFinished, &app, [&] {
        const auto failure = scheduleProbe.failure();
        // The real sender must keep this revision pending after a dropped
        // connection. Resend the identical request, not a new schedule.
        if (failure == DeviceSessionWire::Failure::ClosedBeforeApproval && scheduleAttempts < 3) {
            QTimer::singleShot(180, &app, [&] { if (!scheduleAttempt()) app.exit(90); });
            return;
        }
        if (phone || failure != DeviceSessionWire::Failure::None ||
            scheduleResponses < 1 || scheduleResponses > 2) {
            std::fprintf(stderr, "%s schedule request finished: failure=%d receipts=%d\n",
                qPrintable(role), int(failure), scheduleResponses);
            app.exit(89); return;
        }
        if (scheduleResponses == 1) {
            // Stand-in for the owner changing only this device's permission,
            // after the initial denial has actually made it back to the PC.
            if (!fileWrite("schedule-owner-granted", "ok")) { app.exit(93); return; }
            scheduleAttempts = 0;
            QTimer::singleShot(180, &app, [&] { if (!scheduleAttempt()) app.exit(90); });
        } else {
            scheduleDone = true;
            if (gotLock && !fileWrite("probe-confirmed", "ok")) app.exit(91);
        }
    });
    session.setLockStateProvider([] { return LockState::Unlocked; });
    bool sessionTest = false, startedOffer = false, localApproved = false;
    bool gotList = false, storageStopped = false, startedDecline = false, receivedDecline = false;
    int inboundOfferCount = 0;
    int shutdownOffers = 0, shutdownAttempts = 0, shutdownExecutions = 0;
    bool shutdownDenied = false, shutdownReceived = false, shutdownCompleted = false;
    bool micStarted = false, micReceived = false, micFinished = false;
    bool clipboardStarted = false, clipboardReceived = false;
    const auto phoneClipboard = QStringLiteral("Text from phone: \u0633\u0644\u0627\u0645");
    const auto pcClipboard = QStringLiteral("Text from PC\nSecond line");
    const QByteArray micFixture(NearlineSystemMic::PacketBytes, '\x47');
    QSettings shutdownPermissions(coordination.filePath(own + ".shutdown.ini"), QSettings::IniFormat);
    const auto shutdownGrant = [&] {
        return NearlineDeviceAccess::key(selfPin, QByteArray::fromHex(fileRead(other + ".pin")),
                                         QString::fromLatin1(fileRead(other + ".id")));
    };
    QObject::connect(&microphone, &DeviceSessionWire::incomingOffer, &app, [&](const QString &id, quint32 caps) {
        if (phone || caps != Caps::SystemMic || id != QString::fromLatin1(fileRead(other + ".id"))
                || shutdownExecutions != 1 || !microphone.approveLocally(Caps::SystemMic)) app.exit(73);
    });
    QObject::connect(&storage, &DeviceSessionWire::incomingOffer, &app, [&](const QString &id, quint32 caps) {
        if (!phone || id != QString::fromLatin1(fileRead(other + ".id")) || ++inboundOfferCount != 1
                || caps != Caps::Storage || !fileWrite("storage-offered", "ok")) app.exit(36);
        // Keep the offer open during an independent passive lock probe.
    });
    QObject::connect(&session, &DeviceSessionWire::incomingOffer, &app, [&](const QString &id, quint32 caps) {
        const auto otherId = QString::fromLatin1(fileRead(other + ".id"));
        if (caps == Caps::Clipboard) {
            if (phone || !micReceived || id != otherId ||
                    !NearlineDeviceAccess::allowed(Caps::Clipboard, caps)
                    || !session.approveLocally(Caps::Clipboard)) app.exit(78);
            return;
        }
        if (caps == Caps::Shutdown) {
            if (phone || !receivedDecline || id != otherId || ++shutdownOffers > 2) { app.exit(61); return; }
            const auto key = shutdownGrant();
            if (!NearlineDeviceAccess::allowed(NearlineDeviceAccess::configured(shutdownPermissions, key), caps)) {
                if (shutdownOffers != 1 || shutdownExecutions || key.isEmpty()) { app.exit(62); return; }
                // First request is denied for an otherwise authenticated pair.
                shutdownPermissions.setValue(key, Caps::Shutdown);
                session.refuse(Failure::PermissionNotConfigured);
            } else if (shutdownOffers != 2 || !session.approveLocally(Caps::Shutdown)) app.exit(63);
            return;
        }
        ++inboundOfferCount;
        if (!phone || id != otherId) { app.exit(35); return; }
        if (inboundOfferCount == 2 && caps == Caps::Pointer && localApproved && !storageStopped) {
            session.endVoluntarily();
        } else app.exit(37);
    });
    QObject::connect(&probe, &DeviceSessionWire::lockStateReceived, &app, [&](LockState state) {
        if (phone || localApproved || state != LockState::Unlocked || gotLock) { app.exit(38); return; }
        gotLock = true;
    });
    QObject::connect(&probe, &DeviceSessionWire::lockProbeFinished, &app, [&] {
        if (!gotLock && probe.failure() == Failure::ClosedBeforeApproval && lockAttempts < 3) {
            QTimer::singleShot(180, &app, [&] {
                ++lockAttempts;
                if (!probe.probeLockState(QString::fromLatin1(fileRead(other + ".id")),
                          QByteArray::fromHex(fileRead(other + ".pin")))) app.exit(39);
            });
            return;
        }
        if (!gotLock || probe.failure() != Failure::None) {
            std::fprintf(stderr, "%s lock probe finished: failure=%d gotLock=%d\n",
                qPrintable(role), int(probe.failure()), gotLock);
            app.exit(39);
        }
    });
    QObject::connect(&session, &DeviceSessionWire::sessionStarted, &app, [&](quint32 caps, bool producing) {
        if (caps == Caps::Clipboard) {
            if (producing == phone || (phone && (!clipboardStarted || session.sendClipboardText(QString(9000, 'x'))
                    || !session.sendClipboardText(phoneClipboard)))) app.exit(79);
            return;
        }
        if (caps == Caps::Shutdown) {
            if (producing == phone || (phone && shutdownAttempts != 2)
                    || (!phone && session.sendShutdownResult(true))) { app.exit(64); return; }
            if (phone && (!session.sendShutdownRequest() || session.sendShutdownRequest()))
                app.exit(65);
            return;
        }
        app.exit(40);
    });
    QObject::connect(&storage, &DeviceSessionWire::sessionStarted, &app, [&](quint32 caps, bool producing) {
        if (caps != Caps::Storage || producing != phone || fileRead("probe-confirmed") != "ok") {
            app.exit(40); return;
        }
        localApproved = true;
        // A primary input request can reach its own lane while the storage
        // session remains active; its rejection must not close that storage.
        if (!phone) {
            startedDecline = true;
            if (!session.connectToDevice(QString::fromLatin1(fileRead(other + ".id")),
                    QByteArray::fromHex(fileRead(other + ".pin")), Caps::Pointer)) app.exit(51);
        }
    });
    QObject::connect(&microphone, &DeviceSessionWire::sessionStarted, &app, [&](quint32 caps, bool producing) {
        if (caps != Caps::SystemMic) { app.exit(97); return; }
        if (producing == phone || (phone && !micStarted)
            || (phone && (microphone.sendSystemMic(micFixture.left(micFixture.size() - 2))
                          || microphone.sendPlayback(micFixture, 48000, 1)
                          || !microphone.sendSystemMic(micFixture)))
            || (!phone && microphone.sendSystemMic(micFixture))) app.exit(74);
    });
    QObject::connect(&storage, &DeviceSessionWire::storageRequestReceived, &app, [&](const QJsonObject &request) {
        if (!phone || !localApproved || request["operation"].toString() != "test-list"
                || !storage.sendStorageReply({{"operation", "test-list-result"}})) app.exit(42);
    });
    QObject::connect(&storage, &DeviceSessionWire::storageReplyReceived, &app, [&](const QJsonObject &reply) {
        if (phone || !localApproved || reply["operation"].toString() != "test-list-result") { app.exit(43); return; }
        gotList = true;
        storage.endVoluntarily();
    });
    QObject::connect(&session, &DeviceSessionWire::shutdownRequestReceived, &app, [&] {
        // Mock OS submission; no part of this test calls Windows shutdown.
        if (phone || shutdownOffers != 2 || ++shutdownExecutions != 1
                || !NearlineDeviceAccess::allowed(NearlineDeviceAccess::configured(shutdownPermissions, shutdownGrant()), Caps::Shutdown)
                || !session.sendShutdownResult(true) || session.sendShutdownResult(false)) { app.exit(66); return; }
        session.endVoluntarily();
    });
    QObject::connect(&session, &DeviceSessionWire::shutdownResultReceived, &app, [&](bool submitted) {
        if (!phone || shutdownAttempts != 2 || !submitted || shutdownReceived || !fileWrite("shutdown-received", "ok"))
            app.exit(67);
        shutdownReceived = true;
    });
    QObject::connect(&microphone, &DeviceSessionWire::systemMicReceived, &app, [&](const QByteArray &pcm) {
        if (phone || pcm != micFixture || micReceived || !fileWrite("mic-received", "ok")) { app.exit(75); return; }
        micReceived = true;
        microphone.endVoluntarily();
    });
    QObject::connect(&session, &DeviceSessionWire::clipboardTextReceived, &app, [&](const QString &text) {
        if (clipboardReceived || text != (phone ? pcClipboard : phoneClipboard)) { app.exit(80); return; }
        clipboardReceived = true;
        if (!phone) {
            if (!session.sendClipboardText(pcClipboard)) app.exit(81);
        } else {
            if (!fileWrite("clipboard-round-trip", "ok")) { app.exit(82); return; }
            // The playback handler closes clipboard after the final audio packet.
        }
    });
    QObject::connect(&microphone, &DeviceSessionWire::sessionStopped, &app, [&] {
        if (!phone) return;
        if (fileRead("mic-received") == "ok" && microphone.failure() == Failure::None) micFinished = true;
        else app.exit(76);
    });
    QObject::connect(&session, &DeviceSessionWire::sessionStopped, &app, [&] {
        if (clipboardStarted || (!phone && clipboardReceived)) {
            const bool afterStop = session.sendClipboardText("after-stop");
            const bool ok = clipboardReceived && fileRead("clipboard-round-trip") == "ok"
                && fileRead("playback-after-other-tools") == "ok"
                && session.failure() == Failure::None && !afterStop;
            if (!ok) std::fprintf(stderr, "%s clipboard stopped: received=%d failure=%d after-stop=%d\n",
                qPrintable(role), clipboardReceived, int(session.failure()), afterStop);
            QTimer::singleShot(150, &app, [&, ok] { app.exit(ok ? 0 : 83); });
            return;
        }
        if (phone && shutdownAttempts) {
            if (shutdownAttempts == 1 && session.failure() == Failure::PermissionNotConfigured) shutdownDenied = true;
            else if (shutdownAttempts == 2 && shutdownReceived && session.failure() == Failure::None) shutdownCompleted = true;
            else app.exit(68);
            return;
        }
        if (!phone && shutdownOffers) return;
        if (startedDecline && !phone) {
            receivedDecline = session.failure() == Failure::Declined;
            if (!receivedDecline || !storage.sendStorageRequest({{"operation", "test-list"}})) app.exit(44);
        }
    });
    QObject::connect(&storage, &DeviceSessionWire::sessionStopped, &app, [&] {
        if (!storageStopped) {
            if ((!phone && !gotList) || storage.failure() != Failure::None) {
                std::fprintf(stderr, "%s storage stopped: failure=%d approved=%d gotList=%d scheduleDone=%d\n",
                    qPrintable(role), int(storage.failure()), localApproved, gotList, scheduleDone);
                app.exit(45); return;
            }
            storageStopped = true;
            if (!phone && !fileWrite("decline-seen", "ok")) app.exit(44);
        }
    });
    bool began = false, didType = false, didCancel = false;
    QString completedId;
    QObject::connect(&pairing, &LocalPairing::linkEstablished, &app, [&](const QString &id) {
        if (cancel || !completedId.isEmpty()) { app.exit(58); return; }
        completedId = id;
    });
    QTimer tick;
    tick.setInterval(50);
    QObject::connect(&tick, &QTimer::timeout, &app, [&] {
        const auto otherPin = QByteArray::fromHex(fileRead(other + ".pin"));
        const auto otherId = QString::fromLatin1(fileRead(other + ".id"));
        if (otherPin.size() != 32 || otherId.isEmpty()) return;
        const auto routes = hub.offlinePairingRoutes();
        bool found = false;
        for (const auto &row : routes) {
            const auto route = row.toMap();
            if (route.value("id") != otherId) continue;
            if (!began && !phone && !hub.nearbyPairingPeer(otherId).isEmpty()) {
                const auto candidates = pairing.candidates();
                if (route.value("port").toInt() <= 0) {
                    if (!candidates.isEmpty() || !fileWrite("pc-saw-disabled", "ok")) { app.exit(56); return; }
                } else {
                    if (candidates.size() != 1 || candidates.first().toMap().value("name").toString() != peerName) {
                        app.exit(57); return;
                    }
                    found = true;
                }
            }
        }
        if (!began && (phone ? fileRead("pc-saw-disabled") == "ok" : found)) {
            began = true;
            if (phone ? !pairing.enablePhonePairing() : !pairing.begin(otherId)) { app.exit(5); return; }
        }
        if (phone && pairing.state() == "showCode" && (pairing.peerName() != peerName
            || !pairing.devices().isEmpty() || !fileWrite("code", pairing.code().toLatin1()))) {
            app.exit(7); return;
        }
        if (phone && pairing.state() == "confirmPhone") {
            if (phoneCancel) { didCancel = true; pairing.cancel(); }
            if (phoneCancel || expire) return;
            if (pairing.approvePhone(-1) || !pairing.devices().isEmpty() || !pairing.approvePhone(0)) { app.exit(9); return; }
        }
        if (!phone && pairing.state() == "enterCode" && !didType) {
            const auto code = QString::fromLatin1(fileRead("code"));
            if (code.size() != 6) return;
            if (pairing.confirm(code == "000000" ? "999999" : "000000", 0) || pairing.state() != "enterCode"
                    || !pairing.message().contains("NL-1123")
                    || !pairing.devices().isEmpty()) { app.exit(10); return; }
            didType = true;
            if (pairing.confirm(code, -1) || !pairing.devices().isEmpty()) { app.exit(11); return; }
            if (pcCancel) { didCancel = true; pairing.cancel(); return; }
            if (!pairing.setPairingNickname("My test phone")
                    || !pairing.savePairingTemplate(Caps::Storage)
                    || pairing.pairingTemplate() != int(Caps::Storage)
                    || !pairing.confirm(code, 32)) { app.exit(11); return; }
        }
        if (pairing.state() == "paired" && !sessionTest) {
            const auto suffix = pairing.devices().value(0).toMap().value("device_suffix").toString();
            if (cancel || completedId != otherId || pairing.verifiedPeer(otherPin) != otherId || pairing.devices().size() != 1
                    || pairing.pairingPermissions(otherId) != (phone ? 0 : 32)
                    || pairing.pairingScope(otherId).size() != 32
                    || !fileWrite(own + ".pair-scope", pairing.pairingScope(otherId).toHex())
                    || suffix.size() != 4 || !fileWrite(own + ".suffix", suffix.toLatin1()) || !session.listenForOffers()) { app.exit(12); return; }
            if (!phone) {
                const auto row = pairing.knownDevices().value(0).toMap();
                if (row.value("device_name").toString() != peerName
                        || row.value("device_nickname") != "My test phone"
                        || !row.value("device_label").toString().startsWith("My test phone")
                        || !pairing.setDeviceDisabled(otherId, true)
                        || !pairing.verifiedPeer(otherPin).isEmpty()
                        || !pairing.devices().isEmpty()
                        || pairing.rememberedPeer(otherPin) != otherId
                        || !pairing.knownDevices().value(0).toMap().value("device_disabled").toBool()
                        || session.connectToDevice(otherId, otherPin, Caps::Storage)) { app.exit(106); return; }
                LocalPairing reloaded;
                reloaded.setSelf(selfId, selfName, "pc");
                const auto stored = reloaded.knownDevices().value(0).toMap();
                if (stored.value("device_suffix").toString() != suffix
                        || stored.value("device_nickname") != "My test phone"
                        || !stored.value("device_disabled").toBool()
                        || !reloaded.verifiedPeer(otherPin).isEmpty()
                        || !pairing.setDeviceDisabled(otherId, false)
                        || pairing.verifiedPeer(otherPin) != otherId
                        || pairing.pairingPermissions(otherId) != 32) { app.exit(107); return; }
            }
            sessionTest = true;
            if (presenterTest) {
                tick.stop();
                launchPresenterTest();
            }
            return;
        }
        if (sessionTest) {
            if (phone) {
                if (micFinished && !clipboardStarted) {
                    if (session.sendClipboardText("before-session")
                        || !session.connectToDevice(otherId, otherPin, Caps::Clipboard)) { app.exit(84); return; }
                    clipboardStarted = true;
                    return;
                }
                if (shutdownCompleted && !playbackStarted) {
                    if (!playback.connectToDevice(otherId, otherPin, Caps::Audio)) { app.exit(98); return; }
                    playbackStarted = true;
                    return;
                }
                if (firstPlaybackReceived && !micStarted) {
                    if (microphone.sendSystemMic(micFixture)
                            || microphone.connectToDevice(otherId, otherPin, Caps::SystemMic | Caps::Audio)
                            || !microphone.connectToDevice(otherId, otherPin, Caps::SystemMic)) {
                        app.exit(77); return;
                    }
                    micStarted = true;
                    return;
                }
                if (!localApproved && fileRead("probe-confirmed") == "ok" && !storage.approveLocally(Caps::Storage)) {
                    app.exit(47); return;
                }
                if (fileRead("decline-seen") == "ok" && !shutdownAttempts) {
                    if (!storageStopped || inboundOfferCount != 2 || session.sendShutdownRequest()
                            || session.connectToDevice(otherId, QByteArray(32, 'x'), Caps::Shutdown)
                            || session.failure() != Failure::Identity
                            || session.connectToDevice(otherId, otherPin, Caps::Shutdown | Caps::Screen)
                            || !session.connectToDevice(otherId, otherPin, Caps::Shutdown)) { app.exit(70); return; }
                    shutdownAttempts = 1;
                } else if (shutdownDenied && shutdownAttempts == 1) {
                    shutdownAttempts = 2;
                    if (!session.connectToDevice(otherId, otherPin, Caps::Shutdown)) app.exit(71);
                }
            } else {
                if (clipboardReceived && !lastPlaybackSent && fileRead("clipboard-round-trip") == "ok") {
                    if (!playback.sendPlayback(playbackFixture, 48000, 2)) { app.exit(99); return; }
                    lastPlaybackSent = true;
                }
                if (!startedOffer && !hub.deviceSessionRoutes().isEmpty()) {
                    if (probe.probeLockState(otherId, QByteArray(32, 'x')) || probe.failure() != Failure::Identity
                        || !storage.connectToDevice(otherId, otherPin, Caps::Storage)) { app.exit(49); return; }
                    startedOffer = true;
                }
                if (gotLock && !scheduleStarted && fileRead("storage-offered") == "ok") {
                    if (scheduleProbe.submitSchedule(otherId, QByteArray(32, 'x'), schedulePlan) ||
                        scheduleProbe.failure() != Failure::Identity ||
                        !scheduleAttempt()) {
                        std::fprintf(stderr, "%s first schedule could not start: %d\n",
                            qPrintable(role), int(scheduleProbe.failure()));
                        app.exit(92); return;
                    }
                    scheduleStarted = true;
                }
                if (!gotLock && fileRead("storage-offered") == "ok" && fileRead("probe-sent") != "ok") {
                    ++lockAttempts;
                    if (!probe.probeLockState(otherId, otherPin) || !fileWrite("probe-sent", "ok")) { app.exit(50); return; }
                }
                if (micReceived && (!receivedDecline || shutdownOffers != 2 || shutdownExecutions != 1)) app.exit(69);
            }
            return;
        }
        if (began && cancel && pairing.state() == "idle") {
            const bool sawExpected = phone && expire ? pairing.message().contains("NL-1104")
                : didCancel || pairing.message().contains("NL-1117")
                    || pairing.message().contains("NL-1112");
            app.exit(sawExpected && pairing.devices().isEmpty() && pairing.verifiedPeer(otherPin).isEmpty()
                     && pairing.pairingPermissions(otherId) == -1 ? 0 : 13);
            return;
        }
        if (began && !didCancel && pairing.state() == "idle") {
            std::fprintf(stderr, "%s: %s\n", qPrintable(role), qPrintable(pairing.message()));
            app.exit(14);
        }
    });
    tick.start();
    QTimer::singleShot(presenterTest ? 15000 : 10000, &app, [&] {
        std::fprintf(stderr, "%s timed out in %s: %s\n", qPrintable(role),
                qPrintable(pairing.state()), qPrintable(pairing.message()));
        app.exit(15);
    });
    return app.exec();
}
