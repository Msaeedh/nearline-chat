#include "relayclient.h"
#include "voiceclient.h"

#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QHostAddress>
#include <QProcess>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>

#include <functional>

namespace {
bool await(const std::function<bool()> &condition, int timeout = 10000) {
    QElapsedTimer clock;
    clock.start();
    while (!condition()) {
        QCoreApplication::processEvents();
        if (clock.elapsed() > timeout) return false;
        QThread::msleep(10);
    }
    return true;
}
QString peer(const RelayClient &relay, const QString &name) {
    for (const auto &row : relay.peers()) {
        const auto m = row.toMap();
        if (m.value("name").toString() == name && m.value("online").toBool()) return m.value("id").toString();
    }
    return {};
}
}

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 3) return 2;
    QTemporaryDir tmp;
    QFile config(tmp.filePath(QStringLiteral("rooms.json")));
    if (!tmp.isValid() || !config.open(QIODevice::WriteOnly)) return 3;
    const QString key = QStringLiteral("integration_47Pz8vYng20Gm6sCRaF91OwD");
    config.write(QStringLiteral("{\"test-room\":\"%1\"}").arg(key).toUtf8());
    config.close();
    QTcpServer reserve;
    if (!reserve.listen(QHostAddress::LocalHost, 0)) return 4;
    const QString port = QString::number(reserve.serverPort());
    const QUrl url(QStringLiteral("http://127.0.0.1:") + port);
    reserve.close();
    QProcess server;
    const auto exercise = [&] {
        server.start(args.at(1), {args.at(2), QStringLiteral("--config"), config.fileName(),
                                  QStringLiteral("--port"), port});
        if (!server.waitForStarted(2000) || !server.waitForReadyRead(2000)
            || !server.readAllStandardOutput().contains("Nearline relay listening")) return 5;
        RelayClient a(true), b(true), c(true);
        const auto room = QStringLiteral("test-room");
        if (!a.connectToRelay(url, room, key, QStringLiteral("Mina"))
            || !b.connectToRelay(url, room, key, QStringLiteral("Saeed"))
            || !c.connectToRelay(url, room, key, QStringLiteral("Niloofar"))
            || !await([&] { return !peer(a, QStringLiteral("Saeed")).isEmpty()
                                && !peer(b, QStringLiteral("Mina")).isEmpty()
                                && !peer(c, QStringLiteral("Mina")).isEmpty(); })) return 6;
        VoiceClient av, bv, cv;
        av.setMuted(true); bv.setMuted(true); cv.setMuted(true);
        av.setRelay(&a); bv.setRelay(&b); cv.setRelay(&c);
        av.dial(peer(a, QStringLiteral("Saeed")));
        if (!await([&] { return av.state() == QStringLiteral("outgoing")
                                && bv.state() == QStringLiteral("incoming"); })) return 7;
        if (bv.peerName() != QStringLiteral("Mina") || cv.state() != QStringLiteral("idle")) return 8;
        bv.accept();
        if (!await([&] { return av.state() == QStringLiteral("active")
                                && bv.state() == QStringLiteral("active"); })) return 9;
        if (av.mode() != QStringLiteral("direct") || av.participants().size() != 1) return 10;
        av.leave();
        if (!await([&] { return av.state() == QStringLiteral("idle")
                                && bv.state() == QStringLiteral("idle"); })) return 11;
        av.joinGroup();
        if (!await([&] { return av.state() == QStringLiteral("active")
                                && bv.groupActive() && cv.groupActive(); })) return 12;
        bv.joinGroup(); cv.joinGroup();
        if (!await([&] { return av.participants().size() == 2 && bv.participants().size() == 2
                                && cv.participants().size() == 2; })) return 13;
        if (av.mode() != QStringLiteral("group") || !av.muted()) return 14;
        bv.suspend();
        if (!await([&] { return av.participants().size() == 1 && bv.state() == QStringLiteral("idle"); })) return 15;
        bv.resume();
        if (!await([&] { return bv.groupActive(); }) || bv.state() != QStringLiteral("idle")) return 16;
        cv.setRelay(nullptr);
        if (!await([&] { return av.participants().isEmpty(); })) return 17;
        av.leave();
        if (!await([&] { return av.state() == QStringLiteral("idle") && !bv.groupActive(); })) return 18;
        return 0;
    };
    const int status = exercise();
    if (server.state() != QProcess::NotRunning) {
        server.kill();
        server.waitForFinished(2000);
    }
    if (status) qCritical("Voice integration failed at check %d", status);
    return status;
}
