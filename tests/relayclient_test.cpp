#include "relayclient.h"
#include "attachmentpayload.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <QFile>
#include <QHostAddress>
#include <QProcess>
#include <QTcpServer>
#include <QTemporaryDir>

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
        RelayClient left(true), right(true);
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
        stop();
        if (!await([&] { return left.state() == QStringLiteral("retrying")
                               && right.state() == QStringLiteral("retrying"); })) return 13;
        if (!onlinePeer(left).isEmpty() || left.send(QStringLiteral("Do not start offline"))) return 14;
        if (!launch() || !await([&] {
            return left.state() == QStringLiteral("online") && right.state() == QStringLiteral("online")
                && !onlinePeer(left).isEmpty() && !onlinePeer(right).isEmpty();
        })) return 15;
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
    return status;
}
