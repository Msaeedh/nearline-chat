#include "devicehost.h"
#include "privatehost.h"
#include "relayclient.h"
#include "roomhub.h"
#include "transportsecurity.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QNetworkProxy>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QJsonDocument>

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
    if (!PrivateHost::address(QUrl("https://192.168.10.2:54759"))
        || PrivateHost::address(QUrl("http://192.168.10.2:54759"))
        || PrivateHost::address(QUrl("https://8.8.8.8:54759"))
        || NearlineSecurity::inviteFingerprint(key) != NearlineSecurity::deviceFingerprint()) return 3;
    RelayClient rejectsOld;
    if (rejectsOld.connectToRelay(QUrl("http://192.168.10.2:54759"), room, key, aliceName)
        || rejectsOld.connectToRelay(QUrl("https://example.invalid"), room, key, aliceName)) return 34;
    RelayClient alice(true), bob(true);
    QObject::connect(&alice, &RelayClient::statusTextChanged, &app, [&] { qInfo("Alice %s: %s", qPrintable(alice.state()), qPrintable(alice.statusText())); });
    QObject::connect(&bob, &RelayClient::statusTextChanged, &app, [&] { qInfo("Bob %s: %s", qPrintable(bob.state()), qPrintable(bob.statusText())); });
    if (!alice.connectToRelay(server, room, key, aliceName)
        || !bob.connectToRelay(server, room, key, QStringLiteral("Bob"))) return 4;
    alice.setRoomOwnerKey(owner);
    if (!waitFor([&] { return alice.state() == "online" && bob.state() == "online"
                && !alice.peers().isEmpty() && !bob.peers().isEmpty(); })) return 5;
    {
        // A live voice endpoint must use the same local invite pin and room
        // credentials as chat; exercise the real TLS listener and /v1/voice.
        QNetworkAccessManager voice;
        voice.setProxy(QNetworkProxy::NoProxy);
        QNetworkRequest request(alice.voiceEndpoint());
        NearlineSecurity::configureHttps(request, true);
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        auto body = alice.voiceCredentials();
        body.insert("action", "poll");
        auto *reply = voice.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
        NearlineSecurity::verifyDeviceReply(reply, NearlineSecurity::inviteFingerprint(key));
        if (!waitFor([&] { return reply->isFinished(); })
            || reply->error() != QNetworkReply::NoError
            || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) return 36;
        reply->deleteLater();
    }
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
    const auto rollback = QObject::connect(&host, &DeviceHost::started, &app, [&] {
        host.abortNewRoom(host.room(), QStringLiteral("No membership slots"));
    });
    if (host.start(QStringLiteral("not-added")) || !host.online()
        || host.roomNames() != QStringList{room} || host.error() != "No membership slots") return 33;
    QObject::disconnect(rollback);
    const auto second = QStringLiteral("Device-room");
    if (!host.start(second) || host.address() != server.toString() || host.roomNames().size() != 2
        || host.key() == key || host.ownerKey() == owner) return 19;
    const auto secondKey = host.key(), secondOwner = host.ownerKey();
    if (host.start(second) || host.start(QStringLiteral("other-network"), QStringLiteral("192.0.2.1"))
        || !host.online() || host.roomNames().size() != 2 || host.address() != server.toString()) return 20;
    RoomHub verified(true);
    int joined = 0, rejected = 0;
    QObject::connect(&verified, &RoomHub::joinFinished, &verified, [&](bool ok) {
        if (ok) ++joined; else ++rejected;
    });
    if (verified.joinLocalVerified(QUrl("http://8.8.8.8:54759"), second, secondKey, "Guest")
        || verified.joinLocalVerified(server, "bad room", secondKey, "Guest")
        || !verified.statusText().endsWith(" [NL-1401]")) return 21;
    if (verified.roomCapacity() != 6
        || !verified.joinLocalVerified(server, second, secondKey, "Guest")) return 31;
    verified.cancelJoin();
    if (verified.joining() || !verified.roomList().isEmpty() || joined || rejected) return 32;
    if (!verified.joinLocalVerified(server, "missing-room", secondKey, "Guest") || !verified.joining()
        || !verified.roomList().isEmpty() || !waitFor([&] { return rejected == 1; })
        || verified.joining() || !verified.roomList().isEmpty()
        || !verified.statusText().contains("no longer exists") || !verified.statusText().endsWith(" [NL-1420]")) return 22;
    if (!verified.joinLocalVerified(server, second, key, "Guest")
        || !waitFor([&] { return rejected == 2; }) || !verified.roomList().isEmpty()
        || !verified.statusText().contains("invite key") || !verified.statusText().endsWith(" [NL-1408]")) return 23;
    const QUrl unreachable(QStringLiteral("https://127.0.0.2:%1").arg(server.port()));
    if (!verified.joinLocalVerified(unreachable, second, secondKey, "Guest")
        || !waitFor([&] { return rejected == 3; }) || !verified.roomList().isEmpty()
        || !verified.statusText().contains("Could not reach") || !verified.statusText().endsWith(" [NL-1409]")) return 24;
    if (!verified.joinLocalVerified(server, second, secondKey, "Guest")
        || !verified.roomList().isEmpty() || !waitFor([&] { return joined == 1; })
        || verified.roomList().size() != 1 || verified.active()->state() != "online"
        || !verified.active()->roomMessages().isEmpty()) return 25;
    RelayClient secondHost(true);
    if (!secondHost.connectToRelay(server, second, secondKey, "Host Two")) return 26;
    secondHost.setRoomOwnerKey(secondOwner);
    if (!waitFor([&] { return secondHost.roomOwner(); })
        || !secondHost.updateRoomOptions("Separate title", "A different room", false, true)
        || !waitFor([&] { return verified.active()->roomTitle() == "Separate title"; })
        || alice.roomTitle() != "Renamed private room") return 27;
    if (!secondHost.sendRoomText("Only room two")
        || !waitFor([&] { return !verified.active()->roomMessages().isEmpty(); })
        || alice.roomMessages().last().toMap().value("text") == "Only room two") return 28;
    if (!host.stopRoom(second) || !host.active() || host.roomNames() != QStringList{room}
        || !waitFor([&] { return verified.active()->state() == "offline"; })
        || alice.state() != "online") return 29;
    if (!host.start(second) || host.key() != secondKey || host.ownerKey() != secondOwner
        || !waitFor([&] { return verified.active()->state() == "online"
                              && verified.active()->roomTitle() == "Separate title"; })
        || alice.roomTitle() != "Renamed private room") return 30;
    // After using this same endpoint successfully, a changed invite pin must
    // cause a new authenticated handshake and block sending the old room key.
    auto wrong = key;
    wrong[4] = key.at(4) == u'A' ? u'B' : u'A';
    if (NearlineSecurity::inviteFingerprint(wrong).isEmpty()
        || !alice.connectToRelay(server, room, wrong, aliceName)
        || !waitFor([&] { return alice.state() == "rejected"; })
        || !alice.statusText().contains("secure identity")) return 35;
    return 0;
}
