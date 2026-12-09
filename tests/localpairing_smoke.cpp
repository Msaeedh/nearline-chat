#include "localpairing.h"
#include "peerhub.h"
#include "localtasksync.h"
#include "taskstore.h"
#include "devicesessionwire.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTimer>
#include <QVariantMap>
#include <cstdio>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    app.setApplicationName("NearlineLocalPairingSmoke");
    const auto args = app.arguments();
    if (args.size() != 4) return 2;
    const auto role = args[1];
    const QDir coordination(args[2]);
    const bool phone = role == "phone";
    const auto own = phone ? QStringLiteral("fixture-phone") : QStringLiteral("fixture-pc");
    const auto other = phone ? QStringLiteral("fixture-pc") : QStringLiteral("fixture-phone");
    const bool handshake = args[3] == "pair" || args[3] == "cancel";
    const bool cancel = args[3] == "cancel";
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
    options.savePreferences = options.saveHistory = false;
    options.loopbackSimulatedPhone = phone;
    PeerHub hub(options);
    if (handshake && !fileWrite(own + ".id", hub.localTransferIdentity().toLatin1())) return 33;
    const auto selfId = QString::fromLatin1(fileRead(own + ".id"));
    LocalPairing pairing;
    pairing.useNearby(&hub);
    pairing.setSelf(selfId, QStringLiteral("Saeed"), phone ? QStringLiteral("phone") : QStringLiteral("pc"));
    const auto selfPin = NearlineSecurity::deviceFingerprint();
    if (selfPin.size() != 32 || !fileWrite(own + ".pin", selfPin.toHex())) return 3;
    if (args[3] == "tasks") {
        const auto peerPin = QByteArray::fromHex(fileRead(other + ".pin"));
        if (pairing.verifiedPeer(peerPin) != QString::fromLatin1(fileRead(other + ".id"))) return 16;
        TaskStore tasks(coordination.filePath(own + ".tasks.json"));
        if (!tasks.save({}, own, {})) return 17;
        LocalTaskSync sync(&tasks, &pairing);
        sync.setEnabled(true);
        if (!sync.port() || !fileWrite(own + ".task-port", QByteArray::number(sync.port()))) return 18;
        QTimer poll;
        poll.setInterval(50);
        bool configured = false, finished = false;
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            if (!configured) {
                const auto port = fileRead(other + ".task-port").toInt();
                if (port <= 0) return;
                sync.setRoutes({QVariantMap{{"address", QStringLiteral("127.0.0.1")},
                                            {"port", port}, {"fingerprint", peerPin}}});
                configured = true;
            }
            if (!finished && tasks.tasks().size() == 2) {
                finished = true;
                if (!fileWrite(own + ".tasks-ready", "ok")) { app.exit(19); return; }
            }
            if (finished && fileRead(other + ".tasks-ready") == "ok") {
                poll.stop();
                QTimer::singleShot(300, &app, [&] { app.exit(0); });
            }
        });
        poll.start();
        QTimer::singleShot(11000, &app, [&] { app.exit(20); });
        return app.exec();
    }
    if (args[3] == "lock") {
        using LockState = NearlineDeviceLock::State;
        using namespace NearlineDeviceLock;
        const auto peerPin = QByteArray::fromHex(fileRead(other + ".pin"));
        if (pairing.verifiedPeer(peerPin) != QString::fromLatin1(fileRead(other + ".id"))) return 21;
        if (visibleState(LockState::Unlocked, 11999, true) != LockState::Unlocked
                || visibleState(LockState::Unlocked, 12000, true) != LockState::Unknown
                || visibleState(LockState::Unlocked, 0, false) != LockState::Unknown
                || canRequest(LockState::Unknown, true) || canRequest(LockState::Locked, true)
                || canRequest(LockState::Unlocked, false) || !canRequest(LockState::Unlocked, true)
                || decode(3) || decode(-1)) return 22;
        DeviceSessionWire wire(&pairing);
        const LockState states[] = {LockState::Unknown, LockState::Unlocked, LockState::Locked};
        int count = 0;
        bool inFlight = false, didReply = false;
        QObject::connect(&wire, &DeviceSessionWire::incomingOffer, &app, [&] { app.exit(23); });
        QObject::connect(&wire, &DeviceSessionWire::sessionStarted, &app, [&] { app.exit(24); });
        QObject::connect(&wire, &DeviceSessionWire::lockProbeRequested, &app, [&] {
            if (!phone || count >= 3 || !wire.sendLockState(states[count++])) app.exit(25);
        });
        QObject::connect(&wire, &DeviceSessionWire::lockStateReceived, &app, [&](LockState state) {
            if (phone || count >= 3 || state != states[count]
                    || wire.peerFingerprint() != peerPin) { app.exit(26); return; }
            ++count;
            didReply = true;
        });
        QObject::connect(&wire, &DeviceSessionWire::lockProbeFinished, &app, [&] {
            if (phone || !inFlight || !didReply) { app.exit(27); return; }
            inFlight = didReply = false;
            if (count == 3) {
                if (!fileWrite("lock-ready", "ok")) { app.exit(28); return; }
                app.exit(0);
            }
        });
        if (phone && (!wire.listenForOffers() || !fileWrite("lock-port", QByteArray::number(wire.port()))))
            return 29;
        QTimer poll;
        poll.setInterval(75);
        QObject::connect(&poll, &QTimer::timeout, &app, [&] {
            if (phone) {
                if (fileRead("lock-ready") == "ok") app.exit(count == 3 ? 0 : 30);
            } else if (count < 3 && !inFlight) {
                const auto port = fileRead("lock-port").toInt();
                if (port <= 0) return;
                const QHostAddress address(QHostAddress::LocalHost);
                if (wire.probeLockState(address, quint16(port), QByteArray(32, 'x'))
                    || !wire.probeLockState(address, quint16(port), peerPin)) { app.exit(31); return; }
                inFlight = true;
            }
        });
        poll.start();
        QTimer::singleShot(10000, &app, [&] { app.exit(32); });
        return app.exec();
    }
    if (args[3] == "reload") {
        const auto pin = QByteArray::fromHex(fileRead(other + ".pin"));
        const auto otherId = QString::fromLatin1(fileRead(other + ".id"));
        return pairing.verifiedPeer(pin) == otherId && pairing.forget(otherId) && pairing.devices().isEmpty() ? 0 : 4;
    }
    hub.setDisplayName(QStringLiteral("Saeed"));
    QObject::connect(&hub, &PeerHub::peersChanged, &app, [&] {
        pairing.setRoutes(hub.offlinePairingRoutes());
    });
    hub.setActive(true);
    bool began = false, didType = false, didCancel = false;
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
            if (!phone && !hub.nearbyPairingPeer(otherId).isEmpty() && route.value("port").toInt() > 0) found = true;
        }
        if (!began && (phone || found)) {
            began = true;
            if (phone ? !pairing.enablePhonePairing() : !pairing.begin(otherId)) { app.exit(5); return; }
        }
        if (phone && pairing.state() == "showCode" && !fileWrite("code", pairing.code().toLatin1())) {
            app.exit(7); return;
        }
        if (phone && pairing.state() == "confirmPhone") {
            if (cancel) { didCancel = true; pairing.cancel(); app.exit(pairing.devices().isEmpty() ? 0 : 8); return; }
            if (!pairing.approvePhone()) { app.exit(9); return; }
        }
        if (!phone && pairing.state() == "enterCode" && !didType) {
            const auto code = QString::fromLatin1(fileRead("code"));
            if (code.size() != 6) return;
            if (pairing.confirm(code == "000000" ? "999999" : "000000") || pairing.state() != "enterCode"
                    || !pairing.message().contains("NL-1123")
                    || !pairing.devices().isEmpty()) { app.exit(10); return; }
            didType = true;
            if (!pairing.confirm(code)) { app.exit(11); return; }
        }
        if (pairing.state() == "paired") {
            app.exit(!cancel && pairing.verifiedPeer(otherPin) == otherId && pairing.devices().size() == 1 ? 0 : 12);
            return;
        }
        if (!phone && cancel && didType && pairing.state() == "idle") {
            app.exit(pairing.devices().isEmpty() ? 0 : 13); return;
        }
        if (began && !didCancel && pairing.state() == "idle") {
            std::fprintf(stderr, "%s: %s\n", qPrintable(role), qPrintable(pairing.message()));
            app.exit(14);
        }
    });
    tick.start();
    QTimer::singleShot(10000, &app, [&] {
        std::fprintf(stderr, "%s timed out in %s: %s\n", qPrintable(role),
                qPrintable(pairing.state()), qPrintable(pairing.message()));
        app.exit(15);
    });
    return app.exec();
}
