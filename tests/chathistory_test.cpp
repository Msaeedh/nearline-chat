#include "chathistory.h"
#include "peerhub.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUdpSocket>
#include <QUuid>

#include <functional>
#include <iostream>
#include <memory>

namespace {
bool await(const std::function<bool()> &condition, int timeout = 4000) {
    if (condition()) return true;
    QEventLoop loop;
    QTimer poll;
    bool passed = false;
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if ((passed = condition())) loop.quit();
    });
    poll.start(10);
    QTimer::singleShot(timeout, &loop, &QEventLoop::quit);
    loop.exec();
    return passed;
}
QString onlinePeer(PeerHub &hub, const QString &name) {
    for (const auto &entry : hub.peers()) {
        const auto row = entry.toMap();
        if (row.value("name").toString() == name && row.value("online").toBool())
            return row.value("id").toString();
    }
    return {};
}
#define CHECK(predicate) do { if (!(predicate)) { \
    std::cerr << "Chat history failed at line " << __LINE__ << ": " #predicate << '\n'; \
    return 1; } } while (false)
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir preferences;
    CHECK(preferences.isValid());
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    qputenv("XDG_DATA_HOME", preferences.path().toUtf8());
#else
    QStandardPaths::setTestModeEnabled(true);
#endif
    app.setOrganizationName(QStringLiteral("NearlineTests"));
    // Keep Windows temporary paths short while isolating each run and peer.
    const auto run = QUuid::createUuid().toString(QUuid::Id128).left(12);
    const auto appA = QStringLiteral("A-") + run;
    const auto appB = QStringLiteral("B-") + run;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, preferences.path());
    PeerHub::DiscoveryOptions aOpts, bOpts;
    {
        QUdpSocket aPort, bPort;
        CHECK(aPort.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
        CHECK(bPort.bind(QHostAddress::LocalHost, 0, QUdpSocket::DontShareAddress));
        aOpts.bindPort = aPort.localPort();
        bOpts.bindPort = bPort.localPort();
    }
    aOpts.loopbackTargets = {bOpts.bindPort};
    bOpts.loopbackTargets = {aOpts.bindPort};
    aOpts.heartbeatMs = bOpts.heartbeatMs = 100;
    aOpts.expiryMs = bOpts.expiryMs = 550;

    app.setApplicationName(appA);
    auto a = std::make_unique<PeerHub>(aOpts);
    a->setDisplayName("Alice");
    app.setApplicationName(appB);
    auto b = std::make_unique<PeerHub>(bOpts);
    b->setDisplayName("Bob");

    CHECK(await([&] { return !onlinePeer(*a, "Bob").isEmpty() && !onlinePeer(*b, "Alice").isEmpty(); }));
    const auto aliceId = onlinePeer(*b, "Alice");
    const auto bobId = onlinePeer(*a, "Bob");
    a->selectPeer(bobId);
    b->selectPeer(aliceId);
    CHECK(b->send("Hello with persistent history"));
    CHECK(await([&] { return a->messages().size() == 1; }));
    const QByteArray attachment(123456, 'b');
    CHECK(b->sendPayload({{"kind", "file"}, {"name", "attachment.txt"}, {"data", QString::fromLatin1(attachment.toBase64())}}));
    CHECK(await([&] { return a->messages().size() == 2; }));
    const auto archived = a->messages().last().toMap().value("archivePath").toString();
    CHECK(QFile::exists(archived));
    const auto persistentId = a->messages().first().toMap().value("messageId").toString();
    a->notifyRead(persistentId);
    CHECK(a->react(persistentId, "❤️"));
    CHECK(await([&] {
        const auto row = b->messages().first().toMap();
        return row.value("delivery") == "read" && row.value("peerReaction") == "❤️";
    }));
    CHECK(b->messages().first().toMap().value("seenBy").toStringList() == QStringList{"Alice"});

    // Simulate process restart: recreate the hub and load its out-of-process
    // storage while the other peer retains a live identity and discovery route.
    a.reset();
    app.setApplicationName(appA);
    a = std::make_unique<PeerHub>(aOpts);
    a->selectPeer(bobId);
    CHECK(a->displayName() == "Alice");
    CHECK(a->messages().size() == 2);
    CHECK(a->messages().first().toMap().value("text") == "Hello with persistent history");
    CHECK(a->messages().first().toMap().value("myReaction") == "❤️");
    const auto loaded = a->messages().last().toMap();
    CHECK(loaded.value("data").toString().isEmpty() && loaded.value("archivePath").toString() == archived);
    QFile file(archived);
    CHECK(file.open(QIODevice::ReadOnly) && file.readAll() == attachment);
    file.close();
    CHECK(await([&] { return onlinePeer(*a, "Bob") == bobId && onlinePeer(*b, "Alice") == aliceId; }));
    // Queue while the recipient is unavailable, including across sender
    // restart, and deliver both in order against the same peer identity.
    b->setActive(false);
    CHECK(await([&] { return onlinePeer(*a, "Bob").isEmpty(); }));
    CHECK(a->send("Queued first"));
    CHECK(a->send("Queued second"));
    const auto queued = a->messages().mid(2);
    CHECK(queued.size() == 2 && queued.first().toMap().value("delivery") == "queued");
    const auto firstId = queued.first().toMap().value("messageId");
    CHECK(b->messages().size() == 2);
    a.reset();
    a = std::make_unique<PeerHub>(aOpts);
    a->selectPeer(bobId);
    CHECK(a->messages().size() == 4);
    CHECK(a->messages().at(2).toMap().value("delivery") == "queued");
    CHECK(a->messages().at(2).toMap().value("messageId") == firstId);
    b->setActive(true);
    CHECK(await([&] {
        return b->messages().size() == 4
            && a->messages().last().toMap().value("delivery") == "sent";
    }));
    CHECK(b->messages().at(2).toMap().value("messageId") == firstId);
    CHECK(b->messages().at(2).toMap().value("text") == "Queued first");
    CHECK(b->messages().at(3).toMap().value("text") == "Queued second");
    const auto separateCopy = QDir(preferences.path()).filePath("download.txt");
    CHECK(QFile::copy(archived, separateCopy));
    // Clearing the chat must not hide a device that Nearby still sees.
    CHECK(a->deleteSelectedChat());
    CHECK(a->selectedPeerId().isEmpty() && a->messages().isEmpty());
    CHECK(a->peers().size() == 1 && onlinePeer(*a, "Bob") == bobId);
    CHECK(a->statusText().startsWith("1 "));
    CHECK(!QFile::exists(archived) && QFile::exists(separateCopy));
    a->selectPeer(bobId);
    CHECK(a->selectedPeerId() == bobId && a->messages().isEmpty());
    CHECK(a->send("Fresh chat with an online device"));
    CHECK(await([&] {
        return b->messages().size() == 5 && a->messages().size() == 1
            && a->messages().first().toMap().value("delivery") == "sent";
    }));

    // Clearing a genuinely offline chat removes it and cancels its outbox.
    b->setActive(false);
    CHECK(await([&] { return onlinePeer(*a, "Bob").isEmpty(); }));
    CHECK(a->peers().size() == 1 && a->send("Never deliver this deleted draft"));
    CHECK(a->messages().last().toMap().value("delivery") == "queued");
    CHECK(a->deleteSelectedChat());
    CHECK(a->selectedPeerId().isEmpty() && a->messages().isEmpty() && a->peers().isEmpty());
    a->selectPeer(bobId);
    CHECK(a->selectedPeerId().isEmpty());

    // Upgrading from a build that persisted hidden IDs must not preserve that
    // filter. Re-discovery restores the device without restoring old history.
    QSettings().setValue("discovery/deletedChats", QStringList{bobId});
    a.reset();
    a = std::make_unique<PeerHub>(aOpts);
    CHECK(a->peers().isEmpty());
    b->setActive(true);
    CHECK(await([&] { return onlinePeer(*a, "Bob") == bobId && onlinePeer(*b, "Alice") == aliceId; }, 12000));
    CHECK(a->peers().size() == 1 && a->statusText().startsWith("1 "));
    a->selectPeer(bobId);
    CHECK(a->selectedPeerId() == bobId && a->messages().isEmpty());
    CHECK(b->send("A new conversation"));
    CHECK(await([&] {
        return a->messages().size() == 1 && b->messages().last().toMap().value("delivery") == "sent";
    }, 12000));
    CHECK(a->messages().first().toMap().value("text") == "A new conversation");
    CHECK(b->messages().size() == 6);

    // Keep an empty contact through restart; have the old sender re-queue a
    // previously accepted ID to exercise real TCP replay suppression.
    CHECK(a->clearSelectedChat());
    CHECK(a->selectedPeerId() == bobId && a->messages().isEmpty());
    a.reset();
    a = std::make_unique<PeerHub>(aOpts);
    CHECK(a->peers().size() == 1 && a->peers().first().toMap().value("id") == bobId);
    a->selectPeer(bobId);
    CHECK(a->selectedPeerId() == bobId && a->messages().isEmpty());
    CHECK(QFile::exists(separateCopy));
    b.reset();
    app.setApplicationName(appB);
    ChatHistory senderHistory(QStringLiteral("nearby-v1"));
    auto stored = senderHistory.load(aliceId);
    CHECK(stored.size() == 6);
    auto retransmit = stored.last().toMap();
    retransmit["delivery"] = "queued";
    retransmit["_nearbyQueued"] = true;
    stored.last() = retransmit;
    CHECK(senderHistory.save(aliceId, "Alice", stored));
    b = std::make_unique<PeerHub>(bOpts);
    b->selectPeer(aliceId);
    CHECK(await([&] {
        return b->messages().last().toMap().value("delivery") == "sent";
    }, 12000));
    CHECK(a->messages().isEmpty());
    CHECK(b->send("New after clear"));
    CHECK(await([&] {
        return a->messages().size() == 1
            && a->messages().first().toMap().value("text") == "New after clear";
    }, 12000));
    app.setApplicationName(appA);
    CHECK(ChatHistory(QStringLiteral("nearby-v1")).discardedIncoming(bobId)
          .contains(retransmit.value("messageId").toString()));
    const auto roomScope = QStringLiteral("room-clear-test");
    const auto roomPeer = QStringLiteral("@room");
    const auto firstRoomId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    ChatHistory oldRoom(roomScope);
    CHECK(oldRoom.clearContents(roomPeer, "Retained room", {firstRoomId}, 173));
    ChatHistory reopenedRoom(roomScope);
    CHECK(reopenedRoom.roomDiscardBefore() == 173 && reopenedRoom.load(roomPeer).isEmpty()
          && reopenedRoom.discardedIncoming(roomPeer).contains(firstRoomId));
    CHECK(reopenedRoom.resetRoomDiscardBefore());
    CHECK(reopenedRoom.roomDiscardBefore() == 0
          && reopenedRoom.discardedIncoming(roomPeer).contains(firstRoomId));
    const auto newRoomId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    CHECK(reopenedRoom.save(roomPeer, "Retained room", {QVariantMap{{"messageId", newRoomId}, {"text", "New"}}}));
    CHECK(reopenedRoom.load(roomPeer).size() == 1
          && reopenedRoom.discardedIncoming(roomPeer).contains(firstRoomId));
    a.reset();
    const auto aStore = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    b.reset();
    app.setApplicationName(appB);
    const auto bStore = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir(aStore).removeRecursively();
    QDir(bStore).removeRecursively();
    return 0;
}
