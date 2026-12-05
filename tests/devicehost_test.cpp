#include "devicehost.h"
#include "privatehost.h"
#include "relayclient.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QNetworkProxy>

#include <array>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>

template<typename Predicate>
bool waitFor(Predicate predicate, int ms = 10000) {
    QDeadlineTimer until(ms);
    while (!until.hasExpired()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        if (predicate()) return true;
        QThread::msleep(8);
    }
    return predicate();
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir storage;
    if (!storage.isValid()) return 1;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, storage.path());
    app.setOrganizationName(QStringLiteral("NearlineTests"));
    app.setApplicationName(QStringLiteral("DeviceHost"));
    const auto room = QStringLiteral("device-room");
    const auto aliceName = QStringLiteral("Alice");
    // External tools or another listener can reserve the preferred port even
    // when the selected private interface is healthy. Occupy the entire range
    // first to prove the app emits a port error rather than declaring it online.
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, QStringLiteral("127.0.0.1"), 9));
    std::array<QTcpServer, PrivateHost::lastPort - PrivateHost::port + 1> blockers;
    for (quint16 port = PrivateHost::port; port <= PrivateHost::lastPort; ++port) {
        auto &blocker = blockers.at(static_cast<size_t>(port - PrivateHost::port));
        blocker.setProxy(QNetworkProxy::NoProxy);
        if (!blocker.listen(QHostAddress::LocalHost, port)) {
            qCritical("Could not reserve local test port %u: %s", unsigned(port), qPrintable(blocker.errorString()));
            return 15;
        }
    }
    DeviceHost host(true);
    if (host.start(room) || host.active() || !host.error().contains(QString::number(PrivateHost::lastPort))) {
        qCritical("All-port collision did not produce the expected diagnostics: %s", qPrintable(host.error()));
        return 16;
    }
    if (host.start(room, QStringLiteral("192.0.2.1")) || host.active()
        || !host.error().contains(QStringLiteral("Refresh"))) return 17;
    blockers.at(1).close();
    if (!host.start(room)) {
        qCritical("%s", qPrintable(host.error()));
        return 2;
    }
    const QUrl server(host.address());
    if (server.port() != PrivateHost::port + 1 || !host.usingAlternatePort()
        || !host.error().isEmpty()) return 18;
    const QString key = host.key();
    const QString owner = host.ownerKey();
    if (!PrivateHost::address(QUrl("http://192.168.10.2:54759"))
        || PrivateHost::address(QUrl("http://8.8.8.8:54759"))) return 3;
    RelayClient alice(true), bob(true);
    QObject::connect(&alice, &RelayClient::statusTextChanged, &app, [&] { qInfo("Alice %s: %s", qPrintable(alice.state()), qPrintable(alice.statusText())); });
    QObject::connect(&bob, &RelayClient::statusTextChanged, &app, [&] { qInfo("Bob %s: %s", qPrintable(bob.state()), qPrintable(bob.statusText())); });
    if (!alice.connectToRelay(server, room, key, aliceName)
        || !bob.connectToRelay(server, room, key, QStringLiteral("Bob"))) return 4;
    alice.setRoomOwnerKey(owner);
    if (!waitFor([&] { return alice.state() == "online" && bob.state() == "online"
                && !alice.peers().isEmpty() && !bob.peers().isEmpty(); })) return 5;
    alice.selectPeer(alice.peers().first().toMap().value("id").toString());
    bob.selectPeer(bob.peers().first().toMap().value("id").toString());
    // Reproduce the reported order: group chat works; the invited device sends
    // the FIRST direct message, before any direct traffic from the owner.
    if (!bob.sendRoomText("Guest to whole room") || !waitFor([&] {
        return !alice.roomMessages().isEmpty()
            && alice.roomMessages().last().toMap().value("text") == "Guest to whole room";
    })) return 11;
    QElapsedTimer latency;
    latency.start();
    if (!bob.send("Guest's first DM to the host") || !waitFor([&] {
        return !alice.messages().isEmpty()
            && alice.messages().last().toMap().value("text") == "Guest's first DM to the host";
    }) || latency.elapsed() > 3500) return 12;
    qInfo("Guest-to-host message observed locally after %lld ms", static_cast<long long>(latency.elapsed()));
    if (!waitFor([&] { return alice.roomOwner(); })
        || !alice.updateRoomOptions("Renamed private room", "Still the same invite ID", true, false)
        || !waitFor([&] { return bob.roomTitle() == "Renamed private room"
                                  && bob.roomVoiceNotes() && !bob.roomGroupCalls(); })) return 13;
    const auto message = QStringLiteral("Hello from the native host!");
    if (!alice.send(message) || !waitFor([&] {
        return !bob.messages().isEmpty()
            && bob.messages().last().toMap().value("text").toString() == message;
    })) return 6;
    host.stop();
    if (!waitFor([&] { return bob.state() == "offline"; })) return 7;
    blockers.front().close(); // prefer the already-shared backup where it is still available
    if (!host.start(room) || host.key() != key || host.ownerKey() != owner || host.address() != server.toString()
        || host.inviteEndpointChanged()) return 8;
    if (!waitFor([&] {
        return alice.state() == "online" && bob.state() == "online"
            && !bob.peers().isEmpty() && bob.peers().first().toMap().value("online").toBool()
            && bob.roomTitle() == "Renamed private room" && bob.roomVoiceNotes() && !bob.roomGroupCalls()
            && alice.roomOwner();
    })) return 9;
    if (!bob.send(QStringLiteral("Back online")) || !waitFor([&] {
        return !alice.messages().isEmpty()
            && alice.messages().last().toMap().value("text").toString() == QStringLiteral("Back online");
    })) return 10;
    return 0;
}
