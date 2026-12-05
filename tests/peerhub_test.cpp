#include "attachmentpayload.h"
#include "peerhub.h"
#include "sharedavatar.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkDatagram>
#include <QNetworkProxy>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QUdpSocket>
#include <QUuid>
#include <iostream>
#include <memory>

namespace {
template <typename Predicate> bool until(Predicate predicate, int timeoutMs = 2200) {
    if (predicate()) return true;
    QEventLoop loop;
    QTimer poll;
    const auto check = [&] { if (predicate()) loop.quit(); };
    QObject::connect(&poll, &QTimer::timeout, &loop, check);
    poll.start(10);
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    loop.exec();
    return predicate();
}
QString peerId(PeerHub &hub, const QString &name) {
    for (const auto &row : hub.peers()) {
        const auto peer = row.toMap();
        if (peer.value("name").toString() == name && peer.value("online").toBool())
            return peer.value("id").toString();
    }
    return {};
}
QVariantMap message(PeerHub &hub, int number) {
    const auto list = hub.messages();
    return list.size() > number ? list.at(number).toMap() : QVariantMap{};
}
#define CHECK(condition) do { if (!(condition)) { \
    std::cerr << "Failed at line " << __LINE__ << ": " #condition << '\n'; return 1; \
} } while (false)
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    app.setApplicationName("Nearline Chat Test");
    app.setOrganizationName("Nearline Test");
    QTemporaryDir preferences;
    CHECK(preferences.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());

    PeerHub::DiscoveryOptions aSettings, bSettings;
    QUdpSocket observer;
    const bool runBroadcast = app.arguments().contains("--broadcast");
    const bool oneWayBeacon = !runBroadcast && app.arguments().contains("--one-way-beacon");
    // Together with all-inbound-UDP filtering, exercise a nonfunctional
    // app-wide proxy. Local discovery and payloads must both stay direct.
    if (oneWayBeacon)
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::Socks5Proxy, "127.0.0.1", 1));
    if (!runBroadcast) {
        QUdpSocket aPort, bPort;
        aPort.setProxy(QNetworkProxy::NoProxy);
        bPort.setProxy(QNetworkProxy::NoProxy);
        observer.setProxy(QNetworkProxy::NoProxy);
        CHECK(aPort.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
        CHECK(bPort.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
        aSettings.bindPort = aPort.localPort();
        bSettings.bindPort = bPort.localPort();
        aSettings.loopbackTargets = {bSettings.bindPort};
        // In asymmetric mode B drops every incoming UDP packet, including
        // directed replies. It can only learn A through the challenge-checked
        // return-path probe after A sees B's normal outbound beacon.
        CHECK(observer.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
        aSettings.loopbackTargets.append(observer.localPort());
        bSettings.loopbackTargets = {aSettings.bindPort, observer.localPort()};
        bSettings.dropLoopbackDiscovery = oneWayBeacon;
    }
    aSettings.heartbeatMs = bSettings.heartbeatMs = 90;
    aSettings.expiryMs = bSettings.expiryMs = 480;
    aSettings.savePreferences = true;
    aSettings.saveHistory = false;
    bSettings.savePreferences = false;
    PeerHub a(aSettings);
    auto b = std::make_unique<PeerHub>(bSettings);
    a.setDisplayName(" Alice ");
    b->setDisplayName("بهرام");
    CHECK(a.displayName() == "Alice");
    CHECK(QSettings().value("discovery/displayName").toString() == "Alice");
    CHECK(until([&] { return !peerId(a, "بهرام").isEmpty() && !peerId(*b, "Alice").isEmpty(); }));
    CHECK(a.peers().size() == 1 && b->peers().size() == 1);
    if (oneWayBeacon) {
        QElapsedTimer stable;
        stable.start();
        CHECK(until([&] {
            return stable.elapsed() > 3 * aSettings.expiryMs;
        }, 2000));
        CHECK(!peerId(a, "بهرام").isEmpty() && !peerId(*b, "Alice").isEmpty());
    }

    const QString aId = peerId(*b, "Alice");
    const QString bId = peerId(a, "بهرام");
    QImage testPortrait(180, 180, QImage::Format_RGB32);
    testPortrait.fill(QColor("#116688"));
    const auto jpeg = SharedAvatar::encode(testPortrait);
    CHECK(!jpeg.isEmpty());
    CHECK(!a.peers().first().toMap().value("hasPhoto").toBool());
    QUrl photo;
    int photoReplies = 0;
    QObject::connect(&a, &PeerHub::profilePhotoReady, &app, [&](const QString &id, const QUrl &value) {
        if (id == bId) { photo = value; ++photoReplies; }
    });
    a.requestProfilePhoto(bId);
    CHECK(photoReplies == 1 && photo.isEmpty());
    b->setSharedProfilePhoto(jpeg);
    CHECK(until([&] { return a.peers().first().toMap().value("hasPhoto").toBool(); }));
    a.requestProfilePhoto(bId);
    CHECK(until([&] { return photoReplies == 2; }));
    CHECK(photo == SharedAvatar::url(jpeg));
    b->setSharedProfilePhoto({});
    CHECK(until([&] { return !a.peers().first().toMap().value("hasPhoto").toBool(); }));
    a.requestProfilePhoto(bId);
    CHECK(photoReplies == 3 && photo.isEmpty());
    CHECK(!a.send("no peer selected"));
    a.selectPeer(bId);
    b->selectPeer(aId);
    CHECK(a.selectedPeerName() == "بهرام" && b->selectedPeerName() == "Alice");
    CHECK(a.send("Hello from Alice 🖐"));
    CHECK(until([&] { return message(a, 0).value("delivery").toString() == "sent"
        && message(*b, 0).value("text").toString() == "Hello from Alice 🖐"; }));
    CHECK(message(a, 0).value("outgoing").toBool());
    CHECK(!message(*b, 0).value("outgoing").toBool());
    if (!runBroadcast) {
        // Simulate a sender retrying an already accepted message after losing
        // its acknowledgement: return a fresh ACK without adding another row.
        QJsonObject aBeacon, bBeacon;
        CHECK(until([&] {
            while (observer.hasPendingDatagrams()) {
                const auto beacon = QJsonDocument::fromJson(observer.receiveDatagram().data()).object();
                if (beacon.value("id").toString() == aId) aBeacon = beacon;
                if (beacon.value("id").toString() == bId) bBeacon = beacon;
            }
            return !aBeacon.isEmpty() && !bBeacon.isEmpty();
        }));
        const auto aToken = aBeacon.value("probeToken").toString();
        const auto bToken = bBeacon.value("probeToken").toString();
        const auto bPort = bBeacon.value("port").toInt();
        CHECK(!aToken.isEmpty() && !bToken.isEmpty() && bPort > 0 && bPort <= 65535);
        {
            // Merely opening a same-link TCP socket does not authorize a new
            // peer. A wrong advertised challenge returns no proof or data.
            QTcpSocket incorrectProbe;
            incorrectProbe.setProxy(QNetworkProxy::NoProxy);
            bool connected = false;
            QByteArray reply;
            QObject::connect(&incorrectProbe, &QTcpSocket::connected, &app, [&] {
                connected = true;
                const auto uuid = [] { return QUuid::createUuid().toString(QUuid::WithoutBraces); };
                const auto probe = QJsonDocument(QJsonObject{{"protocol", "nearline/1"}, {"type", "nearby-probe"},
                    {"id", uuid()}, {"to", bId}, {"name", "Unproved device"}, {"port", bPort},
                    {"probeToken", uuid()}, {"messageId", uuid()}, {"targetToken", uuid()}})
                    .toJson(QJsonDocument::Compact) + '\n';
                incorrectProbe.write(probe);
            });
            QObject::connect(&incorrectProbe, &QTcpSocket::readyRead, &app, [&] { reply += incorrectProbe.readAll(); });
            incorrectProbe.connectToHost(QHostAddress::LocalHost, quint16(bPort));
            CHECK(until([&] { return connected && incorrectProbe.state() == QAbstractSocket::UnconnectedState; }));
            CHECK(reply.isEmpty() && b->peers().size() == 1 && peerId(*b, "Unproved device").isEmpty());
        }
        const auto id = message(a, 0).value("messageId").toString();
        QTcpSocket retry;
        retry.setProxy(QNetworkProxy::NoProxy);
        QByteArray acknowledgment;
        QObject::connect(&retry, &QTcpSocket::connected, &app, [&] {
            auto packet = QJsonDocument(QJsonObject{{"protocol", "nearline/1"}, {"type", "message"},
                {"from", aId}, {"to", bId}, {"messageId", id}, {"fromToken", aToken}, {"targetToken", bToken},
                {"text", "Hello from Alice 🖐"}}).toJson(QJsonDocument::Compact) + '\n';
            retry.write(packet);
        });
        QObject::connect(&retry, &QTcpSocket::readyRead, &app, [&] { acknowledgment += retry.readAll(); });
        retry.connectToHost(QHostAddress::LocalHost, quint16(bPort));
        CHECK(until([&] { return acknowledgment.endsWith('\n'); }));
        const auto ack = QJsonDocument::fromJson(acknowledgment).object();
        CHECK(ack.value("type") == "ack" && ack.value("messageId") == id && ack.value("fromToken") == bToken);
        CHECK(b->messages().size() == 1);
        {
            // Same stable device ID, but a message intended for a different
            // running copy must not be stored or acknowledged by this copy.
            QTcpSocket stale;
            stale.setProxy(QNetworkProxy::NoProxy);
            QByteArray unexpected;
            bool connected = false;
            QObject::connect(&stale, &QTcpSocket::connected, &app, [&] {
                connected = true;
                const auto other = QUuid::createUuid().toString(QUuid::WithoutBraces);
                const auto packet = QJsonDocument(QJsonObject{{"protocol", "nearline/1"}, {"type", "message"},
                    {"from", aId}, {"to", bId}, {"messageId", other}, {"fromToken", aToken},
                    {"targetToken", other}, {"text", "Keep this outside the current copy."}})
                    .toJson(QJsonDocument::Compact) + '\n';
                stale.write(packet);
            });
            QObject::connect(&stale, &QTcpSocket::readyRead, &app, [&] { unexpected += stale.readAll(); });
            stale.connectToHost(QHostAddress::LocalHost, quint16(bPort));
            CHECK(until([&] { return connected && stale.state() == QAbstractSocket::UnconnectedState; }));
            CHECK(unexpected.isEmpty() && b->messages().size() == 1);
        }
    }
    CHECK(b->send("سلام، دریافت شد.\nخط دوم"));
    CHECK(until([&] { return message(*b, 1).value("delivery").toString() == "sent"
        && message(a, 1).value("text").toString() == "سلام، دریافت شد.\nخط دوم"; }));
    CHECK(a.messages().size() == 2 && b->messages().size() == 2);
    CHECK(a.selectedPeerSupportsInteractions() && b->selectedPeerSupportsInteractions());
    const auto firstId = message(a, 0).value("messageId").toString();
    const auto secondId = message(a, 1).value("messageId").toString();
    CHECK(message(a, 0).value("delivery") == "sent" && !message(a, 0).contains("seenBy"));
    b->notifyRead(secondId); // A receipt can acknowledge incoming messages only.
    CHECK(message(*b, 1).value("delivery") == "sent" && !message(*b, 1).contains("seenBy"));
    b->notifyRead(firstId);
    b->notifyRead(firstId);
    CHECK(until([&] { return message(a, 0).value("delivery") == "read"; }));
    CHECK(message(a, 0).value("seenBy").toStringList() == QStringList{"بهرام"});
    CHECK(message(*b, 1).value("delivery") == "sent" && !message(*b, 1).contains("seenBy"));
    CHECK(!a.react(firstId, "not an allowed emoji"));
    CHECK(a.react(firstId, "👍"));
    CHECK(until([&] { return message(*b, 0).value("peerReaction") == "👍"; }));
    CHECK(message(a, 0).value("myReaction") == "👍");
    CHECK(b->react(firstId, "❤️")); // Recipient can react to the same message.
    CHECK(until([&] { return message(a, 0).value("peerReaction") == "❤️"; }));
    CHECK(a.react(firstId, "😮") && a.react(firstId, {}));
    CHECK(until([&] { return !message(*b, 0).contains("peerReaction"); }));
    CHECK(!message(a, 0).contains("myReaction") && message(a, 0).value("peerReaction") == "❤️");
    CHECK(!a.send(QString(3073, 'x')) && !a.send("   "));
    CHECK(!a.send(QString("hidden") + QChar(0x001b)));

    CHECK(!a.sendPayload({{"kind","file"},{"name","../sample.zip"},{"data","YQ=="}}));
    CHECK(!a.sendPayload({{"kind","file"},{"name","sample.zip"},{"data","!!=="}}));
    CHECK(!a.sendPayload({{"kind","voice"},{"name","program.exe"},{"data","YQ=="}}));
    {
        const auto oversized = QString::fromLatin1(QByteArray(NearlineAttachment::maxBytes + 1, 'z').toBase64());
        CHECK(!a.sendPayload({{"kind","file"},{"name","oversized.zip"},{"data",oversized}}));
    }
    const auto sample = QString::fromLatin1(QByteArray(NearlineAttachment::maxBytes, 'x').toBase64());
    CHECK(a.sendPayload({{"kind","file"},{"name","sample.zip"},{"data",sample}}));
    const bool attachmentDelivered = until([&] {
        return message(a, 2).value("delivery").toString() == "sent"
            && message(*b, 2).value("kind").toString() == "file";
    }, 8000);
    if (!attachmentDelivered)
        std::cerr << "Inline file delivery state: " << message(a, 2).value("delivery").toString().toStdString()
                  << "; received kind: " << message(*b, 2).value("kind").toString().toStdString() << '\n';
    CHECK(attachmentDelivered);
    CHECK(message(*b,2).value("name").toString() == "sample.zip");
    CHECK(message(*b,2).value("data").toString() == sample);
    const QString voice = QString::fromLatin1(QByteArray::fromHex(
        "524946462600000057415645666d74201000000001000100401f0000401f00000100080064617461020000008080").toBase64());
    CHECK(b->sendPayload({{"kind","voice"},{"name","Voice note.wav"},{"data",voice}}));
    CHECK(until([&] { return message(a,3).value("kind").toString() == "voice"
        && message(*b,3).value("delivery").toString() == "sent"; }));
    CHECK(message(a,3).value("data").toString() == voice);
    const auto voiceId = message(a, 3).value("messageId").toString();
    const auto fileId = message(*b, 2).value("messageId").toString();
    CHECK(message(*b, 3).value("delivery") == "sent" && !message(*b, 3).contains("seenBy"));
    a.notifyRead(voiceId);
    b->notifyRead(fileId);
    CHECK(until([&] { return message(*b, 3).value("delivery") == "read"
        && message(a, 2).value("delivery") == "read"; }));
    CHECK(a.react(voiceId, "🎉") && b->react(fileId, "❤️"));
    CHECK(until([&] { return message(*b, 3).value("peerReaction") == "🎉"
        && message(a, 2).value("peerReaction") == "❤️"; }));


    a.setActive(false);
    CHECK(!a.active() && a.discoveryPort() == 0 && !a.send("LAN paused"));
    CHECK(until([&] { return peerId(*b, "Alice").isEmpty(); }));
    a.setActive(true);
    CHECK(until([&] { return peerId(a, "بهرام") == bId && peerId(*b, "Alice") == aId; }));

    b->setDisplayName("New name");
    CHECK(until([&] { return a.selectedPeerName() == "New name"; }));
    a.selectPeer("");
    CHECK(a.selectedPeerId().isEmpty() && a.messages().isEmpty());
    a.selectPeer(bId);
    CHECK(a.messages().size() == 4);
    b.reset();
    CHECK(until([&] { return a.statusText().contains("offline"); }));
    CHECK(a.send("Offline test"));
    CHECK(a.messages().size() == 5 && a.peers().size() == 1);
    CHECK(message(a, 4).value("delivery") == "queued");
    std::cout << (runBroadcast ? "Default IPv4 LAN broadcast" : "Deterministic loopback UDP")
              << ", peer naming, bidirectional delivery, maximum-size attachment, LAN privacy toggle, bounds and offline pruning passed\n";
    return 0;
}
