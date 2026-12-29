#include "chathistory.h"
#include "peerhub.h"
#include "localtransfers.h"
#include <QCryptographicHash>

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
    // A linked chat must remain selectable after discovery disappears, in
    // either direction. A saved pairing record is not a new network route.
    const auto phonePair = QVariantList{QVariantMap{{"device_id", bobId}, {"device_name", "Bob"},
        {"device_type", "phone"}, {"fingerprint", a->nearbyPinnedCertificate(bobId)}}};
    const auto pcPair = QVariantList{QVariantMap{{"device_id", aliceId}, {"device_name", "Alice"},
        {"device_type", "pc"}, {"fingerprint", b->nearbyPinnedCertificate(aliceId)}}};
    a->setLinkedProfileMembers(phonePair);
    b->setLinkedProfileMembers(pcPair);
    a->setActive(false);
    CHECK(await([&] { return onlinePeer(*b, "Alice").isEmpty(); }));
    b->selectPeer(aliceId);
    CHECK(b->selectedPeerId() == aliceId && b->messages().size() == 2);
    CHECK(!b->localTransferAvailable(aliceId));
    a->setActive(true);
    CHECK(await([&] { return onlinePeer(*a, "Bob") == bobId && onlinePeer(*b, "Alice") == aliceId; }));
    a->setLinkedProfileMembers({});
    b->setLinkedProfileMembers({});
    // Queue while the recipient is unavailable, including across sender
    // restart, and deliver both in order against the same peer identity.
    b->setActive(false);
    CHECK(await([&] { return onlinePeer(*a, "Bob").isEmpty(); }));
    const auto queuedLongText = QStringLiteral("متن بلند برای ارسال آفلاین \n").repeated(300).trimmed();
    CHECK(queuedLongText.toUtf8().size() > 3072);
    CHECK(a->send(queuedLongText));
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
    a->setLinkedProfileMembers(phonePair);
    CHECK(a->selectedPeerId() == bobId && !a->localTransferAvailable(bobId)
          && QFile::exists(archived));
    a->setLinkedProfileMembers({});
    b->setActive(true);
    CHECK(await([&] {
        return b->messages().size() == 4
            && a->messages().last().toMap().value("delivery") == "sent";
    }));
    CHECK(b->messages().at(2).toMap().value("messageId") == firstId);
    CHECK(b->messages().at(2).toMap().value("text") == queuedLongText);
    CHECK(b->messages().at(3).toMap().value("text") == "Queued second");
    const auto separateCopy = QDir(preferences.path()).filePath("download.txt");
    CHECK(QFile::copy(archived, separateCopy));
    CHECK(loaded.value("_fileSize").toLongLong() == attachment.size());
    const auto inboundId = loaded.value("messageId").toString();
    CHECK(!a->forgetReceivedFiles(aliceId, {inboundId}));
    CHECK(QFile::exists(archived));
    CHECK(a->forgetReceivedFiles(bobId, {inboundId}));
    CHECK(!QFile::exists(archived) && QFile::exists(separateCopy));
    CHECK(a->messages().size() == 4 && a->messages().at(1).toMap().value("fileRemoved").toBool());
    CHECK(a->messages().at(1).toMap().value("archivePath").toString().isEmpty());
    a.reset();
    a = std::make_unique<PeerHub>(aOpts);
    a->selectPeer(bobId);
    CHECK(a->messages().size() == 4 && a->messages().at(1).toMap().value("fileRemoved").toBool());
    CHECK(a->messages().at(1).toMap().value("_fileSize").toLongLong() == attachment.size());
    CHECK(a->messages().at(1).toMap().value("archivePath").toString().isEmpty());
    CHECK(await([&] { return onlinePeer(*a, "Bob") == bobId; }));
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
    // The attachment outbox stores the actual bytes, not a transient picker
    // grant or source path. Restart the sender while all three items are queued.
    b->setActive(false);
    CHECK(await([&] { return onlinePeer(*a, "Bob").isEmpty(); }));
    const auto fileData = QString::fromLatin1(attachment.toBase64());
    const QString voiceData = QString::fromLatin1(QByteArray::fromHex(
        "524946462600000057415645666d74201000000001000100401f0000401f00000100080064617461020000008080").toBase64());
    CHECK(a->sendPayload({{"kind", "file"}, {"name", "offline-file.txt"}, {"data", fileData}}));
    CHECK(a->sendPayload({{"kind", "voice"}, {"name", "offline-voice.wav"}, {"data", voiceData}}));
    CHECK(a->sendPayload({{"kind", "file"}, {"name", "never-send.txt"}, {"data", fileData}}));
    const auto cancelId = a->messages().last().toMap().value("messageId").toString();
    const auto fileId = a->messages().at(1).toMap().value("messageId").toString();
    const auto voiceId = a->messages().at(2).toMap().value("messageId").toString();
    a.reset();
    a = std::make_unique<PeerHub>(aOpts);
    a->selectPeer(bobId);
    CHECK(a->messages().size() == 4);
    for (const auto &entry : a->messages().mid(1)) {
        const auto row = entry.toMap();
        CHECK(row.value("delivery") == QStringLiteral("queued") && row.value("canCancel").toBool()
            && row.value("data").toString().isEmpty() && QFile::exists(row.value("archivePath").toString()));
    }
    CHECK(a->cancelQueuedAttachment(cancelId));
    CHECK(a->messages().last().toMap().value("delivery") == QStringLiteral("canceled"));
    const auto receivedBefore = b->messages().size();
    b->setActive(true);
    CHECK(await([&] {
        return a->messages().at(1).toMap().value("delivery") == QStringLiteral("sent")
            && a->messages().at(2).toMap().value("delivery") == QStringLiteral("sent")
            && b->messages().size() == receivedBefore + 2;
    }, 12000));
    CHECK(b->messages().at(receivedBefore).toMap().value("messageId") == fileId
        && b->messages().at(receivedBefore).toMap().value("data") == fileData);
    CHECK(b->messages().at(receivedBefore + 1).toMap().value("messageId") == voiceId
        && b->messages().at(receivedBefore + 1).toMap().value("data") == voiceData);
    CHECK(a->send(QStringLiteral("After cancel")));
    CHECK(await([&] { return b->messages().size() == receivedBefore + 3; }));
    CHECK(b->messages().last().toMap().value("text") == QStringLiteral("After cancel"));

    {
        const auto source = QDir(preferences.path()).filePath(QStringLiteral("large-private.bin"));
        QFile original(source);
        CHECK(original.open(QIODevice::WriteOnly) && original.write("durable offline bytes") == 21
            && original.resize(100000001));
        original.close();
        const auto sha256 = [](const QString &path) {
            QFile file(path);
            QCryptographicHash hash(QCryptographicHash::Sha256);
            return file.open(QIODevice::ReadOnly) && hash.addData(&file) ? hash.result() : QByteArray();
        };
        const auto expected = sha256(source);
        CHECK(expected.size() == 32);
        auto aFiles = std::make_unique<LocalTransfers>(a.get(), preferences.filePath("sender"), false);
        LocalTransfers bFiles(b.get(), preferences.filePath("receiver"), false);
        CHECK(await([&] { return a->localTransferAvailable(bobId); }));
        b->setActive(false);
        CHECK(await([&] { return onlinePeer(*a, "Bob").isEmpty(); }));
        CHECK(aFiles->offer(bobId, QUrl::fromLocalFile(source)));
        const auto streamIndex = a->messages().size() - 1;
        const auto streamed = a->messages().at(streamIndex).toMap().value("messageId");
        CHECK(!streamed.toString().isEmpty());
        CHECK(aFiles->offer(bobId, QUrl::fromLocalFile(source)));
        const auto discardIndex = a->messages().size() - 1;
        const auto discarded = a->messages().at(discardIndex).toMap().value("messageId").toString();
        CHECK(!discarded.isEmpty());
        CHECK(await([&] {
            for (const auto i : {streamIndex, discardIndex}) {
                const auto row = a->messages().at(i).toMap();
                if (row.value("delivery") != QStringLiteral("queued")
                    || !row.value("canCancel").toBool() || !QFile::exists(row.value("archivePath").toString()))
                    return false;
            }
            return true;
        }, 12000));
        CHECK(QFile::remove(source)); // The outbox owns a snapshot, not an external URI.
        aFiles.reset();
        a.reset();
        a = std::make_unique<PeerHub>(aOpts);
        a->selectPeer(bobId);
        aFiles = std::make_unique<LocalTransfers>(a.get(), preferences.filePath("sender"), false);
        CHECK(a->messages().at(streamIndex).toMap().value("messageId") == streamed
            && a->messages().at(streamIndex).toMap().value("delivery") == QStringLiteral("queued"));
        const auto discardedCopy = a->messages().at(discardIndex).toMap().value("archivePath").toString();
        CHECK(QFile::exists(discardedCopy) && a->cancelQueuedAttachment(discarded));
        CHECK(a->messages().at(discardIndex).toMap().value("delivery") == QStringLiteral("canceled")
            && !QFile::exists(discardedCopy));
        b->setActive(true);
        CHECK(await([&] {
            for (const auto &entry : bFiles.tasks()) {
                const auto row = entry.toMap();
                if (row.value("id") == streamed && row.value("approve").toBool()
                    && row.value("moved").toLongLong() == 0) return true;
            }
            return false;
        }, 12000));
        CHECK(bFiles.downloads().isEmpty());
        bFiles.accept(streamed.toString());
        CHECK(await([&] {
            return bFiles.downloads().size() == 1
                && a->messages().at(streamIndex).toMap().value("delivery") == QStringLiteral("sent");
        }, 20000));
        const auto copy = bFiles.copyUrl(bFiles.downloads().first().toMap().value("id").toString());
        CHECK(sha256(copy.toLocalFile()) == expected);
    }
    // Lossless settled history, including original archive bytes and all saved peers.
    {
        app.setApplicationName(appA);
        ChatHistory retained(QStringLiteral("nearby-v1"));
        const auto olderPeer=QUuid::createUuid().toString(QUuid::WithoutBraces);
        QVariantMap attachmentRow{{"messageId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"kind","file"}, {"name","original.bin"}, {"outgoing",false},
            {"data",QString::fromLatin1(attachment.toBase64())}, {"delivery","sent"}};
        retained.archive(olderPeer, attachmentRow);
        const auto originalPath=attachmentRow.value("archivePath").toString();
        CHECK(QFile::exists(originalPath));
        QVariantList rows{attachmentRow};
        for(int i=0;i<180;++i) rows.append(QVariantMap{{"messageId",QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"kind","text"},{"text",QString("Settled %1").arg(i)},{"outgoing",false},{"delivery","sent"}});
        CHECK(retained.save(olderPeer,"Older conversation",rows));
        for(int i=0;i<50;++i) {
            const auto contact=QUuid::createUuid().toString(QUuid::WithoutBraces);
            CHECK(retained.save(contact,QString("Retained %1").arg(i),{QVariantMap{
                {"messageId",QUuid::createUuid().toString(QUuid::WithoutBraces)},{"kind","text"},{"text","Saved"}}}));
        }
        CHECK(retained.savedPeers().size()>48);
        CHECK(retained.load(olderPeer).size()==181);
        CHECK(!retained.save(olderPeer,"Older conversation",{rows.last()}));
        CHECK(retained.load(olderPeer).size()==181);
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
        // Sparse fixture: logical size >1GiB, no correspondingly large physical write.
        const auto sparseId=QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto sparsePath=retained.outgoingAttachmentPath(olderPeer,sparseId);
        QFile sparse(sparsePath);
        CHECK(sparse.open(QIODevice::WriteOnly)&&sparse.resize(1024LL*1024*1024+1));
        sparse.close();
        rows.append(QVariantMap{{"messageId",sparseId},{"kind","file"},{"name","sparse.bin"},
            {"outgoing",true},{"delivery","sent"},{"archivePath",sparsePath},{"_newArchive",true}});
        CHECK(retained.save(olderPeer,"Older conversation",rows));
        CHECK(QFile::exists(originalPath)&&QFile::exists(sparsePath));
#endif
        a.reset();
        a=std::make_unique<PeerHub>(aOpts);
        a->selectPeer(olderPeer);
        CHECK(a->messages().size()==rows.size());
        CHECK(a->send("New message after retaining all settled rows"));
        CHECK(a->messages().size()==rows.size()+1);
        a.reset();
        a=std::make_unique<PeerHub>(aOpts);
        a->selectPeer(olderPeer);
        CHECK(a->messages().size()==rows.size()+1);
        CHECK(a->messages().first().toMap().value("archivePath").toString()==originalPath);
        QFile savedFile(originalPath);
        CHECK(savedFile.open(QIODevice::ReadOnly)&&savedFile.readAll()==attachment);
        savedFile.close();
        CHECK(a->clearSelectedChat());
        CHECK(retained.load(olderPeer).isEmpty()&&!QFile::exists(originalPath));
        CHECK(retained.discardedIncoming(olderPeer).size()==181);
        a.reset();
        a=std::make_unique<PeerHub>(aOpts);
        a->selectPeer(olderPeer);
        CHECK(a->messages().isEmpty());
        CHECK(retained.clear(olderPeer));
        a->selectPeer(bobId);
    }
    // Exceed both the old enqueue (48) and in-memory history (120) limits.
    app.setApplicationName(appA);
    b->setActive(false);
    CHECK(await([&] { return onlinePeer(*a, "Bob").isEmpty(); }));
    CHECK(a->clearSelectedChat());
    constexpr int queueCount = 175;
    for (int i = 0; i < queueCount; ++i) CHECK(a->send(QStringLiteral("Outbox regression %1").arg(i)));
    const auto firstQueued = a->messages().first().toMap().value("messageId").toString();
    CHECK(a->messages().size() == queueCount && !firstQueued.isEmpty());
    a.reset();
    a = std::make_unique<PeerHub>(aOpts);
    a->selectPeer(bobId);
    CHECK(a->messages().size() == queueCount);
    for (const auto &entry : a->messages()) {
        const auto row = entry.toMap();
        CHECK(row.value("delivery") == QStringLiteral("queued") && row.value("canCancel").toBool());
    }
    CHECK(a->cancelQueuedMessage(firstQueued) && !a->cancelQueuedMessage(firstQueued));
    CHECK(a->messages().first().toMap().value("delivery") == QStringLiteral("canceled"));
    a.reset();
    a = std::make_unique<PeerHub>(aOpts);
    a->selectPeer(bobId);
    CHECK(a->messages().first().toMap().value("delivery") == QStringLiteral("canceled"));
    CHECK(!a->messages().first().toMap().value("canCancel").toBool());

    // A saved pending queue with real-size text may exceed the old 1 MiB
    // metadata ceiling. It must remain valid and preserve FIFO order.
    ChatHistory largeHistory(QStringLiteral("pending-byte-size-regression"));
    QVariantList savedText;
    for (int i = 0; i < 430; ++i) {
        savedText.push_back(QVariantMap{{"messageId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"kind", "text"}, {"text", QString(2700, u'x')}, {"outgoing", true}, {"delivery", "queued"},
            {"_nearbyQueued", true}});
    }
    CHECK(largeHistory.save(bobId, "Bob", savedText));
    const auto largeQueue = largeHistory.load(bobId);
    CHECK(largeQueue.size() == savedText.size() && largeQueue.first().toMap().value("messageId")
        == savedText.first().toMap().value("messageId"));
    CHECK(largeHistory.clear(bobId));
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
