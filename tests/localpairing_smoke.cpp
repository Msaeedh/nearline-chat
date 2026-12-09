#include "localpairing.h"
#include "localtasksync.h"
#include "taskstore.h"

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
    const bool cancel = args[3] == "cancel";
    auto fileRead = [&](const QString &name) {
        QFile f(coordination.filePath(name));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
    };
    auto fileWrite = [&](const QString &name, const QByteArray &v) {
        QFile f(coordination.filePath(name));
        return f.open(QIODevice::WriteOnly) && f.write(v) == v.size();
    };
    LocalPairing pairing;
    pairing.setSelf(own, QStringLiteral("Saeed"), phone ? QStringLiteral("phone") : QStringLiteral("pc"));
    const auto selfPin = NearlineSecurity::deviceFingerprint();
    if (selfPin.size() != 32 || !fileWrite(own + ".pin", selfPin.toHex())) return 3;
    if (args[3] == "tasks") {
        const auto peerPin = QByteArray::fromHex(fileRead(other + ".pin"));
        if (pairing.verifiedPeer(peerPin) != other) return 16;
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
    if (args[3] == "reload") {
        const auto pin = QByteArray::fromHex(fileRead(other + ".pin"));
        return pairing.verifiedPeer(pin) == other && pairing.forget(other) && pairing.devices().isEmpty() ? 0 : 4;
    }
    bool began = false, didType = false, didCancel = false;
    QTimer tick;
    tick.setInterval(50);
    QObject::connect(&tick, &QTimer::timeout, &app, [&] {
        const auto otherPin = QByteArray::fromHex(fileRead(other + ".pin"));
        if (otherPin.size() != 32) return;
        const auto port = fileRead("port").toInt();
        pairing.setRoutes({QVariantMap{{"id", other}, {"name", QStringLiteral("Saeed")},
            {"device_type", phone ? QStringLiteral("pc") : QStringLiteral("phone")},
            {"address", QStringLiteral("127.0.0.1")}, {"port", phone ? 0 : port}, {"fingerprint", otherPin}}});
        if (!began && (phone || port > 0)) {
            began = true;
            if (phone ? !pairing.enablePhonePairing() : !pairing.begin(other)) { app.exit(5); return; }
            if (phone && !fileWrite("port", QByteArray::number(pairing.port()))) { app.exit(6); return; }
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
                    || !pairing.devices().isEmpty()) { app.exit(10); return; }
            didType = true;
            if (!pairing.confirm(code)) { app.exit(11); return; }
        }
        if (pairing.state() == "paired") {
            app.exit(!cancel && pairing.verifiedPeer(otherPin) == other && pairing.devices().size() == 1 ? 0 : 12);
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
