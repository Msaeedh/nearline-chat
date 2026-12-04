#include "devicehost.h"
#include "privatehost.h"
#include "relayclient.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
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
    DeviceHost host(true);
    if (!host.start(room)) {
        qCritical("%s", qPrintable(host.error()));
        return 2;
    }
    const QUrl server(host.address());
    const QString key = host.key();
    if (!PrivateHost::address(QUrl("http://192.168.10.2:54759"))
        || PrivateHost::address(QUrl("http://8.8.8.8:54759"))) return 3;
    RelayClient alice(true), bob(true);
    QObject::connect(&alice, &RelayClient::statusTextChanged, &app, [&] { qInfo("Alice %s: %s", qPrintable(alice.state()), qPrintable(alice.statusText())); });
    QObject::connect(&bob, &RelayClient::statusTextChanged, &app, [&] { qInfo("Bob %s: %s", qPrintable(bob.state()), qPrintable(bob.statusText())); });
    if (!alice.connectToRelay(server, room, key, aliceName)
        || !bob.connectToRelay(server, room, key, QStringLiteral("Bob"))) return 4;
    if (!waitFor([&] { return alice.state() == "online" && bob.state() == "online"
                && !alice.peers().isEmpty() && !bob.peers().isEmpty(); })) return 5;
    alice.selectPeer(alice.peers().first().toMap().value("id").toString());
    bob.selectPeer(bob.peers().first().toMap().value("id").toString());
    const auto message = QStringLiteral("Hello from the native host!");
    if (!alice.send(message) || !waitFor([&] {
        return !bob.messages().isEmpty()
            && bob.messages().last().toMap().value("text").toString() == message;
    })) return 6;
    host.stop();
    if (!waitFor([&] { return bob.state() == "offline"; })) return 7;
    if (!host.start(room) || host.key() != key || host.address() != server.toString()) return 8;
    if (!waitFor([&] {
        return alice.state() == "online" && bob.state() == "online"
            && !bob.peers().isEmpty() && bob.peers().first().toMap().value("online").toBool();
    })) return 9;
    if (!bob.send(QStringLiteral("Back online")) || !waitFor([&] {
        return !alice.messages().isEmpty()
            && alice.messages().last().toMap().value("text").toString() == QStringLiteral("Back online");
    })) return 10;
    return 0;
}
