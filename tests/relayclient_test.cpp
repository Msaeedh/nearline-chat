#include "relayclient.h"
#include "localtransfers.h"
#include "peerhub.h"
#include "attachmentpayload.h"

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>
#include <QUuid>
#include <QEventLoop>
#include <QTimer>
#include <QFile>
#include <QHostAddress>
#include <QProcess>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QSettings>

#include <functional>

namespace {
bool await(const std::function<bool()> &condition, int timeout = 12000) {
    if (condition()) return true;
    bool passed = false;
    QEventLoop loop;
    QTimer poll;
    poll.setInterval(12);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
        if ((passed = condition())) loop.quit();
    });
    QTimer::singleShot(timeout, &loop, &QEventLoop::quit);
    poll.start();
    loop.exec();
    return passed;
}
bool contains(const RelayClient &client, const QString &kind, const QString &text,
              bool outgoing, const QString &payload = {}) {
    for (const auto &row : client.messages()) {
        const auto m = row.toMap();
        if (m.value("kind").toString() == kind && m.value("text").toString() == text
            && m.value("outgoing").toBool() == outgoing
            && (!outgoing || m.value("delivery").toString() == QStringLiteral("accepted"))
            && m.value("data").toString() == payload) return true;
    }
    return false;
}
QString onlinePeer(const RelayClient &client) {
    for (const auto &row : client.peers()) {
        const auto m = row.toMap();
        if (m.value("online").toBool()) return m.value("id").toString();
    }
    return {};
}
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 3) {
        qCritical("Usage: NearlineRelayTest PYTHON RELAY_SCRIPT");
        return 2;
    }
    QTemporaryDir tmp;
    QCoreApplication::setOrganizationName(QStringLiteral("NearlineTests"));
    QCoreApplication::setApplicationName(QStringLiteral("Relay-")
        + QUuid::createUuid().toString(QUuid::Id128).left(12));
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    qputenv("XDG_DATA_HOME", tmp.path().toUtf8());
#else
    QStandardPaths::setTestModeEnabled(true);
#endif
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.path());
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
    const auto launch = [&] {
        server.start(args.at(1), {args.at(2), QStringLiteral("--config"), config.fileName(),
                                  QStringLiteral("--port"), port});
        return server.waitForStarted(2000) && server.waitForReadyRead(2000)
            && server.readAllStandardOutput().contains("Nearline relay listening");
    };
    const auto stop = [&] {
        if (server.state() != QProcess::NotRunning) {
            server.kill();
            server.waitForFinished(2000);
        }
    };
    const auto exercise = [&] {
        if (!launch()) return 5;
        RelayClient production;
        if (production.connectToRelay(url, QStringLiteral("test-room"), key, QStringLiteral("No HTTP"))) return 6;
        RelayClient denied(true);
        if (!denied.connectToRelay(url, QStringLiteral("test-room"), QString(40, u'x'), QStringLiteral("Denied"))
            || !await([&] { return denied.state() == QStringLiteral("rejected"); })) return 7;
        RelayClient left(true, nullptr, true), right(true);
        if (!left.connectToRelay(url, QStringLiteral("test-room"), key, QStringLiteral("Mina"))
            || !right.connectToRelay(url, QStringLiteral("test-room"), key, QStringLiteral("Saeed"))
            || !await([&] { return !onlinePeer(left).isEmpty() && !onlinePeer(right).isEmpty(); })) return 8;
        left.selectPeer(onlinePeer(left));
        right.selectPeer(onlinePeer(right));
        if (left.selectedPeerName() != QStringLiteral("Saeed") || right.selectedPeerName() != QStringLiteral("Mina"))
            return 9;
        const QString greeting = QString::fromUtf8("Hello! سلام");
        const QString file = QStringLiteral("example.txt");
        const QString fileData = QStringLiteral("UGhvdG9zCg==");
        const QString voice = QStringLiteral("voice.wav");
        // Relay transports encoded bytes opaquely; actual media encoding belongs to the audio recorder.
        const QString voiceData = QStringLiteral("dm9pY2Utbm90ZQ==");
        bool voiceUploadReported = false, fileUploadReported = false;
        QObject::connect(&left, &RelayClient::attachmentUploadChanged, &left, [&] {
            const auto active = left.attachmentUpload();
            if (active.value("kind").toString() == "voice"
                && active.value("peer").toString() == left.selectedPeerId()
                && active.value("percent").toInt() == 100)
                voiceUploadReported = true;
        });
        QObject::connect(&right, &RelayClient::attachmentUploadChanged, &right, [&] {
            const auto active = right.attachmentUpload();
            if (active.value("kind").toString() == "file"
                && active.value("peer").toString() == right.selectedPeerId()
                && active.value("percent").toInt() == 100)
                fileUploadReported = true;
        });
        if (!left.send(greeting) || !right.sendPayload({{"kind", "file"}, {"name", file}, {"data", fileData}})
            || !left.sendPayload({{"kind", "voice"}, {"name", voice}, {"data", voiceData}})
            || left.sendPayload({{"kind", "file"}, {"name", QStringLiteral("../escape.txt")}, {"data", fileData}}))
            return 10;
        const auto canceled = QStringLiteral("cancel-before-send.txt");
        if (!left.sendPayload({{"kind", "file"}, {"name", canceled}, {"data", fileData}})) return 20;
        const auto staged = left.messages().last().toMap();
        const auto canceledId = staged.value("messageId").toString();
        if (!staged.value("canCancel").toBool() || !left.cancelQueuedAttachment(canceledId)
            || left.cancelQueuedAttachment(canceledId)
            || left.messages().last().toMap().value("delivery").toString() != QStringLiteral("canceled")) return 21;
        if (!await([&] {
            return contains(right, QStringLiteral("text"), greeting, false)
                && contains(left, QStringLiteral("text"), greeting, true)
                && contains(left, QStringLiteral("file"), file, false, fileData)
                && contains(right, QStringLiteral("file"), file, true, fileData)
                && contains(right, QStringLiteral("voice"), voice, false, voiceData)
                && contains(left, QStringLiteral("voice"), voice, true, voiceData);
        })) return 11;
        if (!voiceUploadReported || !fileUploadReported
            || !left.attachmentUpload().isEmpty() || !right.attachmentUpload().isEmpty()) return 50;
        if (left.messages().size() != 4 || right.messages().size() != 3
            || contains(right, QStringLiteral("file"), canceled, false, fileData)) return 12;
        const auto findMessage = [](const QVariantList &rows, const QString &text) {
            for (const auto &entry : rows) {
                const auto row = entry.toMap();
                if (row.value("text").toString() == text) return row;
            }
            return QVariantMap{};
        };
        if (!left.messageActivitySupported() || !right.messageActivitySupported()) return 40;
        const auto directId = findMessage(right.messages(), greeting).value("messageId").toString();
        if (directId.isEmpty() || findMessage(left.messages(), greeting).value("seenCount").toInt() != 0
            || left.markMessageSeen(directId, false) || !right.markMessageSeen(directId, false)
            || !right.setMessageReaction(directId, QStringLiteral("👍"), false)) return 41;
        if (!await([&] {
            const auto sent = findMessage(left.messages(), greeting);
            const auto seen = sent.value("seenBy").toList();
            const auto reactions = sent.value("reactions").toList();
            return seen.size() == 1 && seen.first().toMap().value("name").toString() == "Saeed"
                && reactions.size() == 1 && reactions.first().toMap().value("count").toInt() == 1
                && reactions.first().toMap().value("emoji").toString() == QStringLiteral("👍");
        })) return 42;
        const auto roomText = QStringLiteral("Room activity test");
        if (!left.sendRoomText(roomText) || !await([&] { return !findMessage(right.roomMessages(), roomText).isEmpty(); }))
            return 43;
        const auto groupId = findMessage(right.roomMessages(), roomText).value("messageId").toString();
        if (!right.markMessageSeen(groupId, true) || !right.setMessageReaction(groupId, QStringLiteral("🎉"), true))
            return 44;
        if (!await([&] {
            const auto row = findMessage(left.roomMessages(), roomText);
            return row.value("seenCount").toInt() == 1 && row.value("reactions").toList().size() == 1;
        })) return 45;
        if (!right.setMessageReaction(groupId, {}, true) || !await([&] {
            return findMessage(left.roomMessages(), roomText).value("reactions").toList().isEmpty();
        })) return 46;
        const auto roomClearDraft = QStringLiteral("Cleared before the relay receives it");
        if (!right.sendRoomText(roomClearDraft) || !right.clearRoomChat()
            || !right.roomMessages().isEmpty() || right.state() != QStringLiteral("online")
            || findMessage(left.roomMessages(), roomText).isEmpty()) return 47;
        const auto afterClear = QStringLiteral("Room still receives new messages");
        if (!left.sendRoomText(afterClear) || !await([&] {
            return !findMessage(right.roomMessages(), afterClear).isEmpty();
        }) || right.roomMessages().size() != 1
           || !findMessage(left.roomMessages(), roomClearDraft).isEmpty()) return 48;
        // A Room may have more than twelve texts waiting while the relay
        // is catching up. Keep them cancellable until their first attempt.
        constexpr int queuedTexts = 20;
        for (int i = 0; i < queuedTexts; ++i) {
            const auto draft = QStringLiteral("Room queued cancellation regression %1").arg(i);
            if (!left.sendRoomText(draft)) return 101;
        }
        for (int i = 0; i < queuedTexts; ++i) {
            const auto row = findMessage(left.roomMessages(), QStringLiteral("Room queued cancellation regression %1").arg(i));
            const auto id = row.value("messageId").toString();
            if (id.isEmpty() || !row.value("canCancel").toBool() || !left.cancelQueuedMessage(id)
                || left.cancelQueuedMessage(id)) return 102;
        }
        const auto roomFilesBefore = left.roomMessages().size();
        const auto roomFile = [&](const QString &name) {
            return QVariantMap{{"kind", "file"}, {"name", name}, {"data", fileData}};
        };
        if (!left.roomFilesSupported() || !right.roomFilesSupported()
            || left.sendRoomFiles({roomFile("would-not-send.txt"), roomFile("../unsafe.txt")})
            || left.roomMessages().size() != roomFilesBefore
            || left.sendRoomFiles({roomFile("1"), roomFile("2"), roomFile("3"), roomFile("4"), roomFile("5"), roomFile("6"),
                                   roomFile("7"), roomFile("8"), roomFile("9"), roomFile("10"), roomFile("11")}))
            return 60;
        const QString fileA = QStringLiteral("room-a.txt"), fileB = QStringLiteral("room-b.txt");
        QVariantList tenRoomFiles{roomFile(fileA), roomFile(fileB)};
        for (int i = 3; i <= 10; ++i)
            tenRoomFiles.push_back(roomFile(QStringLiteral("Room file %1.txt").arg(i)));
        const auto tenth = QStringLiteral("Room file 10.txt");
        if (!left.sendRoomFiles(tenRoomFiles) || !await([&] {
            auto a = findMessage(right.roomMessages(), fileA);
            auto b = findMessage(right.roomMessages(), fileB);
            return a.value("kind").toString() == QLatin1String("file") && a.value("data").toString() == fileData
                && b.value("kind").toString() == QLatin1String("file") && b.value("data").toString() == fileData
                && findMessage(left.roomMessages(), fileA).value("delivery").toString() == QLatin1String("accepted")
                && findMessage(left.roomMessages(), fileB).value("delivery").toString() == QLatin1String("accepted")
                && findMessage(left.roomMessages(), tenth).value("delivery").toString() == QLatin1String("accepted")
                && findMessage(right.roomMessages(), tenth).value("data") == fileData;
        })) return 61;
        if (findMessage(right.messages(), fileA).contains("kind")) return 62;
        const QString canceledRoomFile = QStringLiteral("cancel-room-file.txt");
        if (!left.sendRoomFiles({roomFile(canceledRoomFile)})) return 63;
        const auto roomFileRow = findMessage(left.roomMessages(), canceledRoomFile);
        const auto roomFileId = roomFileRow.value("messageId").toString();
        if (!roomFileRow.value("canCancel").toBool() || !left.cancelQueuedAttachment(roomFileId)
            || left.cancelQueuedAttachment(roomFileId)
            || findMessage(left.roomMessages(), canceledRoomFile).value("delivery").toString() != QLatin1String("canceled"))
            return 64;
        const auto lpeer = left.selectedPeerId();
        const auto rpeer = right.selectedPeerId();
        const auto leftOffer = [&] { return left.externalShareState(lpeer).value("offerState").toString(); };
        const auto rightOffer = [&] { return right.externalShareState(rpeer).value("incomingState").toString(); };
        const auto sharedName = QStringLiteral("private-share.txt");
        const auto privateFile = QVariantMap{{"name", sharedName}, {"data", fileData}};
        if (!left.externalSharingSupported() || !right.externalSharingSupported() || left.externalShareAutoApprove()
            || right.requestExternalShare(rpeer) || !left.offerExternalShare(lpeer, privateFile)
            || left.resolveExternalShare(lpeer, true)
            || !await([&] { return rightOffer() == QStringLiteral("offered"); })) return 50;
        if (!right.requestExternalShare(rpeer) || right.requestExternalShare(rpeer)
            || !await([&] { return leftOffer() == QStringLiteral("requested"); })
            || contains(right, QStringLiteral("file"), sharedName, false, fileData)
            || left.resolveExternalShare(QStringLiteral("different-peer"), true)) return 51;
        left.setExternalShareAutoApprove(true);
        // Authorizing future offers must not silently approve an existing request.
        RelayClient readsStoredOptIn(true);
        if (!readsStoredOptIn.externalShareAutoApprove() || leftOffer() != QStringLiteral("requested")
            || !left.resolveExternalShare(lpeer, true)
            || !await([&] { return contains(right, QStringLiteral("file"), sharedName, false, fileData)
                    && rightOffer() == QStringLiteral("sent"); })) return 52;
        const auto automaticName = QStringLiteral("automatic-share.txt");
        if (!left.offerExternalShare(lpeer, {{"name", automaticName}, {"data", fileData}})
            || !await([&] { return rightOffer() == QStringLiteral("offered"); }) || !right.requestExternalShare(rpeer)
            || !await([&] { return contains(right, QStringLiteral("file"), automaticName, false, fileData)
                    && rightOffer() == QStringLiteral("sent"); })) return 53;
        left.setExternalShareAutoApprove(false);
        if (readsStoredOptIn.externalShareAutoApprove()
            || !left.offerExternalShare(lpeer, {{"name", QStringLiteral("withdraw.txt")}, {"data", fileData}})
            || !await([&] { return rightOffer() == QStringLiteral("offered"); })
            || !left.withdrawExternalShare(lpeer)
            || !await([&] { return rightOffer() == QStringLiteral("withdraw"); })
            || right.requestExternalShare(rpeer)
            || contains(right, QStringLiteral("file"), QStringLiteral("withdraw.txt"), false, fileData)) return 54;
        PeerHub localHub;
        LocalTransfers catalog(&localHub, tmp.filePath(QStringLiteral("local-downloads")), false);
        QFile source(tmp.filePath(QStringLiteral("catalog.txt")));
        if (!source.open(QIODevice::WriteOnly) || source.write("original") != 8) return 55;
        source.close();
        if (!catalog.addShare(QUrl::fromLocalFile(source.fileName()))) return 55;
        const auto entry = catalog.shares().first().toMap().value("id").toString();
        if (!left.offerExternalCatalogShare(lpeer, &catalog, entry)
            || !await([&] { return rightOffer() == QStringLiteral("offered"); }) || !source.remove()
            || !right.requestExternalShare(rpeer)
            || !await([&] { return leftOffer() == QStringLiteral("requested"); })
            || !left.resolveExternalShare(lpeer, true)
            || !await([&] { return rightOffer() == QStringLiteral("unavailable"); })
            || !catalog.shares().isEmpty()
            || !findMessage(right.messages(), QStringLiteral("catalog.txt")).isEmpty()) return 56;
        stop();
        if (!await([&] { return left.state() == QStringLiteral("retrying")
                               && right.state() == QStringLiteral("retrying"); })) return 13;
        if (!onlinePeer(left).isEmpty() || left.send(QStringLiteral("Do not start offline"))) return 14;
        const auto offlineFile = QStringLiteral("offline-relay.txt");
        const auto offlineVoice = QStringLiteral("offline-relay.wav");
        const auto discardedOffline = QStringLiteral("offline-canceled.txt");
        if (!left.sendPayload({{"kind", "file"}, {"name", offlineFile}, {"data", fileData}})
            || !left.sendPayload({{"kind", "voice"}, {"name", offlineVoice}, {"data", voiceData}})
            || !left.sendPayload({{"kind", "file"}, {"name", discardedOffline}, {"data", fileData}})) return 67;
        const auto pending = findMessage(left.messages(), offlineFile);
        const auto cancel = findMessage(left.messages(), discardedOffline).value("messageId").toString();
        if (pending.value("delivery") != QStringLiteral("queued") || !pending.value("canCancel").toBool()) return 68;
        left.disconnectRelay();
        if (!left.connectToRelay(url, QStringLiteral("test-room"), key, QStringLiteral("Mina"))) return 69;
        left.selectPeer(lpeer);
        const auto recovered = findMessage(left.messages(), offlineFile);
        if (recovered.value("delivery") != QStringLiteral("queued") || !recovered.value("canCancel").toBool()
            || recovered.value("messageId") != pending.value("messageId") || !left.cancelQueuedAttachment(cancel))
            return 70;
        if (!launch() || !await([&] {
            return left.state() == QStringLiteral("online") && right.state() == QStringLiteral("online")
                && !onlinePeer(left).isEmpty() && !onlinePeer(right).isEmpty();
        })) return 15;
        if (!await([&] {
            return contains(right, QStringLiteral("file"), offlineFile, false, fileData)
                && contains(right, QStringLiteral("voice"), offlineVoice, false, voiceData)
                && findMessage(left.messages(), offlineFile).value("delivery") == QStringLiteral("accepted")
                && findMessage(left.messages(), offlineVoice).value("delivery") == QStringLiteral("accepted");
        }) || !findMessage(right.messages(), discardedOffline).isEmpty()
            || findMessage(left.messages(), discardedOffline).value("delivery") != QStringLiteral("canceled")) return 71;
        if (!right.send(QStringLiteral("Reconnected")) || !await([&] {
            return contains(left, QStringLiteral("text"), QStringLiteral("Reconnected"), false);
        })) return 16;
        const auto largeName = QStringLiteral("50-MB.bin");
        {
            const auto oversized = QString::fromLatin1(QByteArray(NearlineAttachment::maxBytes + 1, 'z').toBase64());
            if (right.sendPayload({{"kind", "file"}, {"name", largeName}, {"data", oversized}})) return 18;
        }
        right.selectPeer(onlinePeer(right));
        left.selectPeer(onlinePeer(left));
        const auto largeData = QString::fromLatin1(QByteArray(NearlineAttachment::maxBytes, 'y').toBase64());
        if (!right.sendPayload({{"kind", "file"}, {"name", largeName}, {"data", largeData}})
            || !await([&] {
                return contains(right, QStringLiteral("file"), largeName, true, largeData)
                    && contains(left, QStringLiteral("file"), largeName, false, largeData);
            }, 70000)) return 19;
        const auto previousPeer = left.selectedPeerId();
        if (previousPeer.isEmpty() || !left.clearSelectedChat()
            || left.selectedPeerId() != previousPeer || !left.messages().isEmpty()) return 49;
        const auto unsent = QStringLiteral("Removed with chat before syncing");
        if (!left.send(unsent) || !left.deleteSelectedChat() || !left.selectedPeerId().isEmpty()
            || !left.messages().isEmpty()) return 22;
        left.selectPeer(previousPeer);
        if (!left.messages().isEmpty() || !left.send(QStringLiteral("A fresh chat"))
            || !await([&] { return contains(right, QStringLiteral("text"), QStringLiteral("A fresh chat"), false); })
            || contains(right, QStringLiteral("text"), unsent, false)) return 23;
        left.disconnectRelay();
        if (!left.peers().isEmpty() || !left.messages().isEmpty() || left.state() != QStringLiteral("disconnected"))
            return 17;
        return 0;
    };
    const auto status = exercise();
    stop();
    if (status != 0) qCritical("Nearline relay integration failed at check %d", status);
    QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).removeRecursively();
    return status;
}
