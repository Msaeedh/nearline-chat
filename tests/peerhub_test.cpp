#include <QSslSocket>
#include "transportsecurity.h"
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
#include <QStandardPaths>
#include <QDir>
#include <QThread>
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
QVariantMap details(PeerHub &hub, const QString &id) {
    for (const auto &row : hub.peers()) {
        const auto peer = row.toMap();
        if (peer.value("id").toString() == id) return peer;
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

int resumeWithoutDiscovery() {
    // Traffic crosses a test UDP relay until both peers are verified. We can
    // then simulate a suspend plus a link that still permits direct TCP but
    // filters every broadcast/directed discovery datagram.
    QUdpSocket aPort, bPort, bridge;
    CHECK(aPort.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
    CHECK(bPort.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
    CHECK(bridge.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
    PeerHub::DiscoveryOptions aSettings, bSettings;
    aSettings.bindPort = aPort.localPort();
    bSettings.bindPort = bPort.localPort();
    aPort.close();
    bPort.close();
    aSettings.loopbackTargets = bSettings.loopbackTargets = {bridge.localPort()};
    aSettings.heartbeatMs = bSettings.heartbeatMs = 100;
    aSettings.expiryMs = bSettings.expiryMs = 650;
    aSettings.savePreferences = bSettings.savePreferences = false;
    aSettings.saveHistory = bSettings.saveHistory = false;
    bool forwardUdp = true;
    QObject::connect(&bridge, &QUdpSocket::readyRead, &bridge, [&] {
        while (bridge.hasPendingDatagrams()) {
            const auto packet = bridge.receiveDatagram();
            if (!forwardUdp) continue;
            const quint16 destination = packet.senderPort() == aSettings.bindPort ? bSettings.bindPort
                : packet.senderPort() == bSettings.bindPort ? aSettings.bindPort : 0;
            if (destination) bridge.writeDatagram(packet.data(), QHostAddress::LocalHost, destination);
        }
    });
    PeerHub alice(aSettings), bob(bSettings);
    alice.setDisplayName("Alice");
    bob.setDisplayName("Bob");
    CHECK(until([&] { return !peerId(alice, "Bob").isEmpty() && !peerId(bob, "Alice").isEmpty(); }));
    const auto aliceId = peerId(bob, "Alice"), bobId = peerId(alice, "Bob");
    alice.selectPeer(bobId);
    bob.selectPeer(aliceId);
    CHECK(until([&] { return alice.statusText().startsWith("Encrypted direct chat") && bob.statusText().startsWith("Encrypted direct chat"); }));

    CHECK(until([&] { return alice.nearbyOnlineMilliseconds(bobId) > 400; }));

    forwardUdp = false;
    QThread::msleep(aSettings.expiryMs + 160);
    alice.refresh();
    bob.refresh();
    CHECK(peerId(alice, "Bob").isEmpty() && peerId(bob, "Alice").isEmpty());
    CHECK(alice.nearbyOnlineMilliseconds(bobId) == -1);
    CHECK(alice.send("Queued while reconnecting from Alice"));
    CHECK(bob.send("Queued while reconnecting from Bob"));
    CHECK(message(alice, 0).value("delivery") == "queued" && message(bob, 0).value("delivery") == "queued");
    CHECK(until([&] {
        return peerId(alice, "Bob") == bobId && peerId(bob, "Alice") == aliceId
            && message(alice, 0).value("delivery") == "sent" && message(bob, 0).value("delivery") == "sent"
            && message(alice, 1).value("text") == "Queued while reconnecting from Bob"
            && message(bob, 1).value("text") == "Queued while reconnecting from Alice";
    }));
    CHECK(alice.messages().size() == 2 && bob.messages().size() == 2);
    CHECK(alice.nearbyOnlineMilliseconds(bobId) >= 0);
    CHECK(details(alice, bobId).value("connectionStatus") == "direct");
    bob.setActive(false);
    CHECK(until([&] { return peerId(alice, "Bob").isEmpty(); }));
    CHECK(alice.nearbyOnlineMilliseconds(bobId) == -1);
    CHECK(details(alice, bobId).value("connectionStatus") == "offline");
    CHECK(details(alice, bobId).value("lanAddress").toString().isEmpty());
    CHECK(alice.send("Do not report sent while the other peer is gone"));
    CHECK(message(alice, 2).value("delivery") == "queued");
    std::cout << "Foreground recovery without UDP discovery, bidirectional delivery and real offline state passed\n";
    return 0;
}


int missingDeliveryAcknowledgement() {
    // A compatible-looking peer can still fail a message connection. A
    // pending row must not become "sent" just because UDP says "online".
    QUdpSocket discovery, sink, bound;
    CHECK(discovery.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
    CHECK(sink.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
    CHECK(bound.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
    NearlineSecurity::BoundedTlsServer listener;
    NearlineSecurity::configureDirectServer(listener, &listener);
    CHECK(listener.listen(QHostAddress::LocalHost, 0));
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto session = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto expectedPin = NearlineSecurity::deviceFingerprint();
    CHECK(expectedPin.size() == 32);
    QByteArray advertised = expectedPin;
    PeerHub::DiscoveryOptions options;
    options.bindPort = bound.localPort();
    bound.close();
    options.loopbackTargets = {sink.localPort()};
    options.heartbeatMs = 100;
    options.expiryMs = 650;
    options.savePreferences = options.saveHistory = false;
    bool respond = false;
    int attempts = 0;
    QObject::connect(&listener, &QTcpServer::pendingConnectionAvailable, &listener, [&] {
        while (auto *socket = listener.nextPendingConnection()) {
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            const auto read = [&, socket] {
                if (!socket->canReadLine()) return;
                const auto message = QJsonDocument::fromJson(socket->readLine()).object();
                const bool proof = message.value("type") == QStringLiteral("nearby-probe");
                if (!proof) ++attempts;
                if (proof || respond) {
                    QJsonObject answer{{"protocol", "nearline/1"}, {"type", proof ? "nearby-proof" : "ack"},
                        {"from", id}, {"to", message.value(proof ? "id" : "from")}, {"messageId", message.value("messageId")}};
                    answer.insert(proof ? "probeToken" : "fromToken", session);
                    socket->write(QJsonDocument(answer).toJson(QJsonDocument::Compact) + '\n');
                }
                socket->disconnectFromHost();
            };
            QObject::connect(socket, &QTcpSocket::readyRead, socket, read);
            if (socket->bytesAvailable()) read();
        }
    });
    QTimer beacon;
    QJsonValue advertisedType;
    QObject::connect(&beacon, &QTimer::timeout, &beacon, [&] {
        QJsonObject announcement{{"protocol", "nearline/1"}, {"id", id},
            {"name", "Quiet peer"}, {"port", listener.serverPort()}, {"probeToken", session},
            {"sessionAcks", true}, {"tlsCertificate", QString::fromLatin1(advertised.toHex())}};
        if (!advertisedType.isNull()) announcement.insert("deviceType", advertisedType);
        const auto packet = QJsonDocument(announcement).toJson(QJsonDocument::Compact);
        discovery.writeDatagram(packet, QHostAddress::LocalHost, options.bindPort);
        while (discovery.hasPendingDatagrams()) discovery.receiveDatagram();
    });
    beacon.start(70);
    PeerHub alice(options);
    alice.setDisplayName("Alice");
    CHECK(until([&] { return peerId(alice, "Quiet peer") == id; }));
    CHECK(details(alice, id).value("deviceType").toString().isEmpty());
    CHECK(details(alice, id).value("lanAddress") == "127.0.0.1");
    CHECK(until([&] { return details(alice, id).value("connectionStatus") == "direct"; }));
    advertisedType = QStringLiteral("mobile");
    CHECK(until([&] { return details(alice, id).value("deviceType") == "mobile"; }));
    advertisedType = QStringLiteral("<b>unsupported</b>");
    CHECK(until([&] { return details(alice, id).value("deviceType").toString().isEmpty(); }));
    CHECK(until([&] { return alice.nearbyOnlineMilliseconds(id) >= 150; }));
    alice.selectPeer(id);
    CHECK(alice.send("Wait for a real acknowledgement"));
    CHECK(until([&] { return attempts >= 2 && alice.statusText().contains("hasn’t confirmed delivery"); }));
    CHECK(peerId(alice, "Quiet peer") == id && message(alice, 0).value("delivery") == "queued");
    CHECK(details(alice, id).value("connectionStatus") == "no-ack");
    respond = true;
    CHECK(until([&] { return message(alice, 0).value("delivery") == "sent"; }));
    CHECK(alice.statusText().startsWith("Encrypted direct chat") && alice.messages().size() == 1);
    CHECK(details(alice, id).value("connectionStatus") == "direct");
    CHECK(!details(alice, id).contains("fingerprint"));
    CHECK(alice.nearbyPinnedCertificate(id) == expectedPin);
    advertised = QByteArray(32, 'w');
    CHECK(until([&] { return details(alice, id).value("connectionStatus") == "identity-changed"; }));
    CHECK(!details(alice, id).contains("fingerprint") && alice.nearbyPinnedCertificate(id) == expectedPin);
    std::cout << "Online peer without acknowledgement stays queued with a diagnostic; valid retry clears it\n";
    return 0;
}

int contactMetadataPersists() {
    // Separate profile identity/cache from the test's main instance.
    const auto testName = QCoreApplication::applicationName();
    QCoreApplication::setApplicationName(QStringLiteral("Nearline-contact-") + QUuid::createUuid().toString(QUuid::WithoutBraces));
    const auto cache = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QUdpSocket left, right;
    CHECK(left.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
    CHECK(right.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
    PeerHub::DiscoveryOptions x, y;
    x.bindPort = left.localPort();
    y.bindPort = right.localPort();
    x.loopbackTargets = {y.bindPort};
    y.loopbackTargets = {x.bindPort};
    x.heartbeatMs = y.heartbeatMs = 90;
    x.expiryMs = y.expiryMs = 750;
    y.savePreferences = y.saveHistory = false;
    left.close();
    right.close();
    auto alice = std::make_unique<PeerHub>(x);
    PeerHub bob(y);
    alice->setDisplayName("Alice");
    bob.setDisplayName("Bob (persistent)");
    QImage first(80, 80, QImage::Format_RGB32);
    first.fill(QColor("#115594"));
    const auto original = SharedAvatar::encode(first);
    CHECK(!original.isEmpty());
    bob.setSharedProfilePhoto(original);
    const auto bid = bob.localTransferIdentity();
    CHECK(until([&] { return details(*alice, bid).value("photo").toUrl() == SharedAvatar::url(original); }));
    alice->selectPeer(bid);
    CHECK(alice->send("Persist the contact details with this chat"));
    CHECK(until([&] { return message(*alice, 0).value("delivery") == "sent"; }));
    const auto firstSeen = alice->nearbyLastSeenMilliseconds(bid);
    CHECK(firstSeen > 0);
    bob.setActive(false);
    CHECK(until([&] { return details(*alice, bid).value("connectionStatus") == "offline"; }));
    alice.reset();
    alice = std::make_unique<PeerHub>(x);
    CHECK(details(*alice, bid).value("photo").toUrl() == SharedAvatar::url(original));
    CHECK(details(*alice, bid).value("appVersion") == "1.4.0");
    CHECK(alice->nearbyLastSeenMilliseconds(bid) >= firstSeen);
    CHECK(!details(*alice, bid).value("online").toBool());
    first.fill(QColor("#bc4166"));
    const auto replacement = SharedAvatar::encode(first);
    bob.setSharedProfilePhoto(replacement);
    bob.setActive(true);
    CHECK(until([&] { return details(*alice, bid).value("photo").toUrl() == SharedAvatar::url(replacement); }));
    bob.setSharedProfilePhoto({});
    CHECK(until([&] { return details(*alice, bid).value("photo").toUrl().isEmpty(); }));
    alice->selectPeer(bid);
    CHECK(alice->deleteSelectedChat());
    alice.reset();
    QSettings().clear();
    QDir(cache).removeRecursively();
    QCoreApplication::setApplicationName(testName);
    return 0;
}

}

int nearbySecurePairingInvitation() {
    QUdpSocket left, right;
    CHECK(left.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
    CHECK(right.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
    PeerHub::DiscoveryOptions x, y;
    x.bindPort = left.localPort();
    y.bindPort = right.localPort();
    x.loopbackTargets = {y.bindPort};
    y.loopbackTargets = {x.bindPort};
    x.heartbeatMs = y.heartbeatMs = 100;
    x.expiryMs = y.expiryMs = 1300;
    x.savePreferences = y.savePreferences = x.saveHistory = y.saveHistory = false;
    y.loopbackSimulatedPhone = true;
    left.close();
    right.close();
    PeerHub pc(x), phone(y);
    pc.setDisplayName("Matching name");
    phone.setDisplayName("Different name");
    const auto pid = pc.localTransferIdentity(), aid = phone.localTransferIdentity();
    const QString service = "https://account.example.invalid";
    const QString token(43, QLatin1Char('A'));
    CHECK(until([&] { return !pc.nearbyPairingPeer(aid).isEmpty()
        && !phone.nearbyPairingPeer(pid).isEmpty(); }));
    CHECK(!pc.sendNearbyPairingInvite(aid, service, token, "Matching name"));
    phone.setDisplayName("Matching name");
    CHECK(until([&] { return pc.nearbyPairingPeer(aid).value("name").toString() == "Matching name"; }));
    int invitations = 0;
    bool ack = false;
    QObject::connect(&phone, &PeerHub::nearbyPairingInviteReceived, &phone,
        [&](const QString &id, const QString &name, const QString &url, const QString &invite) {
            if (id == pid && name == "Matching name" && url == service && invite == token) ++invitations;
        });
    QObject::connect(&pc, &PeerHub::nearbyPairingInviteDelivered, &pc,
        [&](const QString &id, bool ok) { if (id == aid) ack = ok; });
    CHECK(pc.sendNearbyPairingInvite(aid, service, token, "Matching name"));
    CHECK(until([&] { return invitations == 1 && ack; }));
    CHECK(!phone.sendNearbyPairingInvite(pid, service, token, "Matching name"));
    return 0;
}

int nearbyTemporaryProfile() {
    QUdpSocket left, right;
    CHECK(left.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
    CHECK(right.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
    PeerHub::DiscoveryOptions a, b;
    a.bindPort = left.localPort();
    b.bindPort = right.localPort();
    a.loopbackTargets = {b.bindPort};
    b.loopbackTargets = {a.bindPort};
    a.heartbeatMs = b.heartbeatMs = 100;
    a.expiryMs = b.expiryMs = 1300;
    a.savePreferences = b.savePreferences = a.saveHistory = b.saveHistory = false;
    b.loopbackSimulatedPhone = true;
    left.close();
    right.close();
    PeerHub pc(a), phone(b);
    const auto pcId = pc.localTransferIdentity();
    const auto phoneId = phone.localTransferIdentity();
    QImage photo(20, 20, QImage::Format_RGB32);
    photo.fill(Qt::red);
    const auto pcPhoto = SharedAvatar::encode(photo);
    photo.fill(Qt::blue);
    const auto phonePhoto = SharedAvatar::encode(photo);
    CHECK(!pcPhoto.isEmpty() && !phonePhoto.isEmpty() && pcPhoto != phonePhoto);
    pc.setDisplayName(QStringLiteral("Owner PC"));
    phone.setDisplayName(QStringLiteral("My phone"));
    pc.setSharedProfilePhoto(pcPhoto);
    phone.setSharedProfilePhoto(phonePhoto);

    CHECK(until([&] { return !phone.nearbyPinnedCertificate(pcId).isEmpty(); }));
    const auto pcPin = phone.nearbyPinnedCertificate(pcId);
    CHECK(!phone.borrowLinkedProfile(pcId, QByteArray(32, 'x')) && !phone.temporaryProfile());
    CHECK(until([&] { return phone.borrowLinkedProfile(pcId, pcPin)
        && phone.temporaryProfilePhoto() == SharedAvatar::url(pcPhoto); }));
    CHECK(phone.temporaryProfile() && phone.displayName() == "Owner PC"
        && phone.savedDisplayName() == "My phone");
    CHECK(until([&] {
        for (const auto &row : pc.peers()) {
            const auto v = row.toMap();
            if (v.value("id").toString() == phoneId)
                return v.value("name") == "Owner PC" && v.value("photo").toUrl() == SharedAvatar::url(pcPhoto);
        }
        return false;
    }));
    phone.setDisplayName(QStringLiteral("My new local name"));
    photo.fill(Qt::green);
    const auto editedPhonePhoto = SharedAvatar::encode(photo);
    CHECK(!editedPhonePhoto.isEmpty() && editedPhonePhoto != phonePhoto);
    phone.setSharedProfilePhoto(editedPhonePhoto);
    CHECK(phone.displayName() == "Owner PC" && phone.effectiveProfilePhoto() == pcPhoto);
    pc.setDisplayName(QStringLiteral("Renamed PC"));
    pc.setSharedProfilePhoto({});
    CHECK(until([&] { return phone.borrowLinkedProfile(pcId, pcPin)
        && phone.displayName() == "Renamed PC" && phone.temporaryProfilePhoto().isEmpty(); }));
    pc.setActive(false);
    CHECK(until([&] { return !phone.borrowLinkedProfile(pcId, pcPin); }));
    phone.clearLinkedProfile();
    CHECK(phone.displayName() == "My new local name" && phone.savedDisplayName() == "My new local name"
        && phone.effectiveProfilePhoto() == editedPhonePhoto && !phone.temporaryProfile());
    pc.setActive(true);
    CHECK(until([&] { return phone.borrowLinkedProfile(pcId, pcPin); }));
    CHECK(phone.displayName() == "Renamed PC" && phone.savedDisplayName() == "My new local name");
    return 0;
}

int nearbyLinkedProfileContact() {
    // Third-party observation; sharing a name/avatar alone must not identify
    // anyone. Use actual Nearby TLS probes between four loopback hubs.
    QUdpSocket sockets[4];
    QList<quint16> ports;
    for (auto &slot : sockets) {
        CHECK(slot.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
        ports.append(slot.localPort());
    }
    for (auto &slot : sockets) slot.close();
    const auto settings = [&](int i, bool phone) {
        PeerHub::DiscoveryOptions options;
        options.bindPort = ports[i];
        options.loopbackTargets = ports;
        options.loopbackTargets.removeAll(ports[i]);
        options.heartbeatMs = 100;
        // Four TLS peers contend for the same Windows CI runner. Leave
        // enough room for a fresh proof to stay valid between polls.
        options.expiryMs = 5000;
        options.savePreferences = options.saveHistory = false;
        options.loopbackSimulatedPhone = phone;
        options.loopbackLegacyTextLimit = (i == 3);
        return options;
    };
    PeerHub pc(settings(0, false)), phone(settings(1, true)), observer(settings(2, false)), unrelated(settings(3, false));
    const auto pcId = pc.localTransferIdentity();
    const auto phoneId = phone.localTransferIdentity();
    const auto unrelatedId = unrelated.localTransferIdentity();
    const auto observerId = observer.localTransferIdentity();
    pc.setDisplayName("Shared name");
    phone.setDisplayName("Phone before borrowing");
    // Complete the owner's direct TLS proof before introducing the other
    // two peers. A pin alone can also come from an incoming probe and
    // does not imply the outgoing route is ready for profile borrowing.
    const auto direct = [](PeerHub &hub, const QString &id) {
        return details(hub, id).value("connectionStatus").toString() == QStringLiteral("direct")
            && hub.nearbyPinnedCertificate(id).size() == 32;
    };
    CHECK(until([&] { return direct(phone, pcId) && direct(pc, phoneId); }, 8000));
    const auto pcPin = phone.nearbyPinnedCertificate(pcId);
    const auto phonePin = pc.nearbyPinnedCertificate(phoneId);
    const auto roster = [&](const QByteArray &pin) {
        return QVariantList{QVariantMap{{"device_id", phoneId}, {"device_type", "phone"}, {"fingerprint", pin}}};
    };
    const auto linked = [&] { return details(observer, phoneId).value("linkedProfileOwner").toString(); };
    pc.setLinkedProfileMembers(roster(QByteArray(32, 'x')));
    CHECK(!phone.borrowLinkedProfile(pcId, QByteArray(32, 'x')));
    CHECK(until([&] { return phone.borrowLinkedProfile(pcId, pcPin); }, 8000));
    observer.setDisplayName("Observer");
    unrelated.setDisplayName("Shared name");
    CHECK(until([&] {
        return direct(observer, pcId) && direct(observer, phoneId) && direct(observer, unrelatedId)
            && details(observer, phoneId).value("name").toString() == "Shared name";
    }, 8000));
    CHECK(linked().isEmpty());
    pc.setLinkedProfileMembers(roster(phonePin));
    CHECK(until([&] { return linked() == pcId; }, 5000));
    CHECK(details(observer, unrelatedId).value("linkedProfileOwner").toString().isEmpty());
    CHECK(observer.peers().size() == 3);  // only the top-level UI list folds the contact
    observer.selectPeer(unrelatedId);
    CHECK(!observer.send(QString(8192, u'x')) && observer.messages().isEmpty());
    CHECK(observer.statusText().contains("newer Nearline"));
    observer.selectPeer(phoneId);
    CHECK(observer.send("Existing phone chat stays reachable"));
    CHECK(until([&] {
        phone.selectPeer(observerId);
        return message(phone, 0).value("text") == "Existing phone chat stays reachable";
    }));
    pc.setLinkedProfileMembers({});
    CHECK(until([&] { return linked().isEmpty(); }, 5000));
    CHECK(details(observer, phoneId).value("online").toBool());
    pc.setLinkedProfileMembers(roster(phonePin));
    CHECK(until([&] { return linked() == pcId; }, 5000));
    phone.clearLinkedProfile();
    CHECK(until([&] { return linked().isEmpty(); }, 5000));
    CHECK(message(observer, 0).value("text") == "Existing phone chat stays reachable");
    return 0;
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (app.arguments().contains(QStringLiteral("--nearby-pairing"))) return nearbySecurePairingInvitation();
    if (app.arguments().contains(QStringLiteral("--temporary-profile"))) return nearbyTemporaryProfile();
    if (app.arguments().contains(QStringLiteral("--linked-profile-contact"))) return nearbyLinkedProfileContact();
    app.setApplicationName("Nearline Chat Test");
    app.setApplicationVersion("1.4.0");
    app.setOrganizationName("Nearline Test");
    QTemporaryDir preferences;
    CHECK(preferences.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());

    if (app.arguments().contains("--resume-no-discovery")) {
        const auto resumed = resumeWithoutDiscovery();
        return resumed ? resumed : missingDeliveryAcknowledgement();
    }

    if (!app.arguments().contains("--broadcast") && !app.arguments().contains("--one-way-beacon")) {
        const auto persistent = contactMetadataPersists();
        if (persistent) return persistent;
    }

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
    CHECK(details(a, bId).value("deviceType") == "desktop");
    CHECK(details(*b, aId).value("deviceType") == "desktop");
    CHECK(until([&] { return details(a, bId).value("appVersion") == "1.4.0"
        && details(*b, aId).value("appVersion") == "1.4.0"; }));
    CHECK(a.nearbyLastSeenMilliseconds(bId) > 0 && b->nearbyLastSeenMilliseconds(aId) > 0);
    CHECK(!details(a, bId).contains("fingerprint"));
    if (!runBroadcast) CHECK(details(a, bId).value("lanAddress") == "127.0.0.1");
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
    CHECK(details(a, bId).value("photo").toUrl() == SharedAvatar::url(jpeg));
    b->setSharedProfilePhoto({});
    CHECK(until([&] { return !a.peers().first().toMap().value("hasPhoto").toBool(); }));
    a.requestProfilePhoto(bId);
    CHECK(photoReplies == 3 && photo.isEmpty());
    CHECK(details(a, bId).value("photo").toUrl().isEmpty());
    CHECK(!a.send("no peer selected"));
    b->selectPeer(aId);
    CHECK(a.sendTo(bId, "Hello from Alice 🖐"));
    CHECK(a.selectedPeerId().isEmpty()); // forwarding does not change the open chat
    a.selectPeer(bId);
    CHECK(a.selectedPeerName() == "بهرام" && b->selectedPeerName() == "Alice");
    CHECK(until([&] { return message(a, 0).value("delivery").toString() == "sent"
        && message(*b, 0).value("text").toString() == "Hello from Alice 🖐"; }));
    CHECK(message(a, 0).value("outgoing").toBool());
    CHECK(!message(*b, 0).value("outgoing").toBool());
    CHECK(details(a, bId).value("lastActivity").toLongLong() > 0);
    CHECK(details(a, bId).value("lastText") == QStringLiteral("Hello from Alice 🖐"));
    CHECK(details(a, bId).value("unread").toInt() == 0);
    CHECK(details(*b, aId).value("unread").toInt() == 1);
    b->markHomeRead(message(*b, 0).value("messageId").toString());
    CHECK(details(*b, aId).value("unread").toInt() == 0);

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
            const auto pin = NearlineSecurity::deviceFingerprint();
            auto incorrectProbe = std::unique_ptr<QSslSocket>(NearlineSecurity::newDirectSocket(nullptr, pin));
            CHECK(incorrectProbe);
            bool connected = false;
            QByteArray reply;
            QObject::connect(incorrectProbe.get(), &QSslSocket::encrypted, &app, [&] {
                connected = true;
                const auto uuid = [] { return QUuid::createUuid().toString(QUuid::WithoutBraces); };
                const auto probe = QJsonDocument(QJsonObject{{"protocol", "nearline/1"}, {"type", "nearby-probe"},
                    {"id", uuid()}, {"to", bId}, {"name", "Unproved device"}, {"port", bPort},
                    {"probeToken", uuid()}, {"messageId", uuid()}, {"targetToken", uuid()},
                     {"tlsCertificate", QString::fromLatin1(pin.toHex())}})
                    .toJson(QJsonDocument::Compact) + '\n';
                incorrectProbe->write(probe);
            });
            QObject::connect(incorrectProbe.get(), &QTcpSocket::readyRead, &app, [&] { reply += incorrectProbe->readAll(); });
            incorrectProbe->connectToHostEncrypted(QStringLiteral("127.0.0.1"), quint16(bPort));
            CHECK(until([&] { return connected && incorrectProbe->state() == QAbstractSocket::UnconnectedState; }));
            CHECK(reply.isEmpty() && b->peers().size() == 1 && peerId(*b, "Unproved device").isEmpty());
        }
        const auto id = message(a, 0).value("messageId").toString();
        // Old plaintext clients receive no application reply. A matching UUID
        // does not bypass the TLS proof or permit a protocol downgrade.
        {
            QTcpSocket clear;
            QByteArray response;
            bool attempted = false;
            clear.setProxy(QNetworkProxy::NoProxy);
            QObject::connect(&clear, &QTcpSocket::connected, &app, [&] {
                attempted = true;
                clear.write(QJsonDocument(QJsonObject{{"protocol", "nearline/1"}, {"type", "message"},
                    {"from", aId}, {"to", bId}, {"messageId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                    {"fromToken", aToken}, {"targetToken", bToken}, {"text", "No plaintext fallback"}}).toJson(QJsonDocument::Compact) + '\n');
            });
            QObject::connect(&clear, &QTcpSocket::readyRead, &app, [&] { response += clear.readAll(); });
            clear.connectToHost(QHostAddress::LocalHost, quint16(bPort));
            CHECK(until([&] { return attempted && clear.state() == QAbstractSocket::UnconnectedState; }, 6000));
            CHECK(QJsonDocument::fromJson(response).isNull() && b->messages().size() == 1);
        }
        auto retry = std::unique_ptr<QSslSocket>(NearlineSecurity::newDirectSocket(nullptr, NearlineSecurity::deviceFingerprint()));
        CHECK(retry);
        QByteArray acknowledgment;
        QObject::connect(retry.get(), &QSslSocket::encrypted, &app, [&] {
            auto packet = QJsonDocument(QJsonObject{{"protocol", "nearline/1"}, {"type", "message"},
                {"from", aId}, {"to", bId}, {"messageId", id}, {"fromToken", aToken}, {"targetToken", bToken},
                {"text", "Hello from Alice 🖐"}}).toJson(QJsonDocument::Compact) + '\n';
            retry->write(packet);
        });
        QObject::connect(retry.get(), &QTcpSocket::readyRead, &app, [&] { acknowledgment += retry->readAll(); });
        retry->connectToHostEncrypted(QStringLiteral("127.0.0.1"), quint16(bPort));
        CHECK(until([&] { return acknowledgment.endsWith('\n'); }));
        const auto ack = QJsonDocument::fromJson(acknowledgment).object();
        CHECK(ack.value("type") == "ack" && ack.value("messageId") == id && ack.value("fromToken") == bToken);
        CHECK(b->messages().size() == 1);
        {
            // Same stable device ID, but a message intended for a different
            // running copy must not be stored or acknowledged by this copy.
            auto stale = std::unique_ptr<QSslSocket>(NearlineSecurity::newDirectSocket(nullptr, NearlineSecurity::deviceFingerprint()));
            CHECK(stale);
            QByteArray unexpected;
            bool connected = false;
            QObject::connect(stale.get(), &QSslSocket::encrypted, &app, [&] {
                connected = true;
                const auto other = QUuid::createUuid().toString(QUuid::WithoutBraces);
                const auto packet = QJsonDocument(QJsonObject{{"protocol", "nearline/1"}, {"type", "message"},
                    {"from", aId}, {"to", bId}, {"messageId", other}, {"fromToken", aToken},
                    {"targetToken", other}, {"text", "Keep this outside the current copy."}})
                    .toJson(QJsonDocument::Compact) + '\n';
                stale->write(packet);
            });
            QObject::connect(stale.get(), &QTcpSocket::readyRead, &app, [&] { unexpected += stale->readAll(); });
            stale->connectToHostEncrypted(QStringLiteral("127.0.0.1"), quint16(bPort));
            CHECK(until([&] { return connected && stale->state() == QAbstractSocket::UnconnectedState; }));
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
    CHECK(!a.send(QString(256 * 1024 + 1, 'x')) && !a.send("   "));
    CHECK(!a.send(QString("hidden") + QChar(0x001b)));

    CHECK(!a.sendPayload({{"kind","file"},{"name","../sample.zip"},{"data","YQ=="}}));
    CHECK(!a.sendPayload({{"kind","file"},{"name","sample.zip"},{"data","!!=="}}));
    CHECK(!a.sendPayload({{"kind","voice"},{"name","program.exe"},{"data","YQ=="}}));
    {
        const auto oversized = QString::fromLatin1(QByteArray(NearlineAttachment::maxBytes + 1, 'z').toBase64());
        CHECK(!a.sendPayload({{"kind","file"},{"name","oversized.zip"},{"data",oversized}}));
    }
    const auto sample = QString::fromLatin1(QByteArray(NearlineAttachment::maxBytes, 'x').toBase64());
    a.selectPeer({});
    CHECK(a.sendPayloadTo(bId, {{"kind","file"},{"name","sample.zip"},{"data",sample},
                              {"messageId","original-message"},{"senderName","Original Sender"}}));
    CHECK(a.selectedPeerId().isEmpty());
    a.selectPeer(bId);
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
    CHECK(!message(*b,2).contains("senderName") && message(*b,2).value("messageId") != "original-message");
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
    CHECK(a.selectedPeerSupportsMutation() && b->selectedPeerSupportsMutation());
    const QString longText = QStringLiteral("متن بلند \t \"sample\" \n test ").repeated(2600).trimmed();
    CHECK(longText.toUtf8().size() > 3072 && longText.toUtf8().size() < 256 * 1024);
    CHECK(a.send(longText));
    CHECK(until([&] { return message(a,4).value("delivery") == "sent"
        && message(*b,4).value("text") == longText; }, 8000));
    const auto mutationId = message(a,4).value("messageId").toString();
    CHECK(a.setMessagePinnedHere(mutationId, true));
    CHECK(message(a,4).value("pinnedLocal").toBool() && !message(*b,4).value("pinnedLocal").toBool());
    CHECK(!b->editMessageForEveryone(mutationId, "not my message") && !b->deleteMessageForEveryone(mutationId));
    const auto editedLong = longText + QStringLiteral(" — edited");
    CHECK(a.editMessageForEveryone(mutationId, editedLong));
    CHECK(until([&] { return message(*b,4).value("text") == editedLong
        && message(*b,4).value("messageEdited").toBool(); }));
    CHECK(a.deleteMessageForEveryone(mutationId));
    CHECK(until([&] { return a.messages().size() == 4 && b->messages().size() == 4; }));
    b.reset();
    CHECK(until([&] { return a.statusText().contains("offline"); }));
    CHECK(a.send("Offline test"));
    CHECK(a.messages().size() == 5 && a.peers().size() == 1);
    CHECK(message(a, 4).value("delivery") == "queued");
    std::cout << (runBroadcast ? "Default IPv4 LAN broadcast" : "Deterministic loopback UDP")
              << ", peer naming, bidirectional delivery, maximum-size attachment, LAN privacy toggle, bounds and offline pruning passed\n";
    return 0;
}
