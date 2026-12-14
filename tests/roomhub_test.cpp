#include "roomhub.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QSettings>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>

#include <functional>

namespace {
bool await(const std::function<bool()> &predicate) {
    QElapsedTimer clock;
    clock.start();
    while (!predicate()) {
        QCoreApplication::processEvents();
        if (clock.elapsed() > 9000) return false;
        QThread::msleep(10);
    }
    return true;
}
bool voiceAction(QNetworkAccessManager &network, const RelayClient *client,
                 const QString &action, const QString &target = {}) {
    auto body = client->voiceCredentials();
    body.insert(QStringLiteral("action"), action);
    if (!target.isEmpty()) body.insert(QStringLiteral("to"), target);
    QNetworkRequest request(client->voiceEndpoint());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    auto *reply = network.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    const bool finished = await([&] { return reply->isFinished(); });
    const bool success = finished && reply->error() == QNetworkReply::NoError;
    if (!finished) reply->abort();
    reply->deleteLater();
    return success;
}
QString peer(const RelayClient *client, const QString &name) {
    for (const auto &row : client->peers()) {
        const auto item = row.toMap();
        if (item.value("online").toBool() && item.value("name").toString() == name)
            return item.value("id").toString();
    }
    return {};
}
QVariantMap roomInfo(const RoomHub &hub, const QString &room) {
    for (const auto &row : hub.roomList())
        if (row.toMap().value("room").toString() == room) return row.toMap();
    return {};
}
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 3) return 2;
    const auto firstRoom = QStringLiteral("alpha-room");
    const auto secondRoom = QStringLiteral("beta-room");
    const auto alphaKey = QString(42, u'a');
    const auto betaKey = QString(42, u'b');
    QTemporaryDir tmp;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.path());
    app.setOrganizationName(QStringLiteral("NearlineTests"));
    app.setApplicationName(QStringLiteral("RoomHub"));
    QFile config(tmp.filePath(QStringLiteral("rooms.json")));
    if (!tmp.isValid() || !config.open(QIODevice::WriteOnly)) return 3;
    config.write(QStringLiteral("{\"alpha-room\":\"%1\",\"beta-room\":\"%2\"}").arg(alphaKey, betaKey).toUtf8());
    config.close();
    QTcpServer reserve;
    if (!reserve.listen(QHostAddress::LocalHost, 0)) return 4;
    const auto port = QString::number(reserve.serverPort());
    const QUrl url(QStringLiteral("http://127.0.0.1:") + port);
    reserve.close();
    QProcess server;
    const auto exercise = [&] {
        server.start(args.at(1), {args.at(2), QStringLiteral("--config"), config.fileName(),
                                  QStringLiteral("--port"), port, QStringLiteral("--allow-room-create")});
        if (!server.waitForStarted(2000) || !server.waitForReadyRead(2000)
            || !server.readAllStandardOutput().contains("Nearline relay listening")) return 5;
        RoomHub publicMode;
        if (publicMode.active()->state() != QStringLiteral("disconnected")
            || publicMode.join(url, firstRoom, alphaKey, QStringLiteral("Blocked"))
            || publicMode.create(url, QStringLiteral("Blocked"))
            || !publicMode.roomList().isEmpty()) return 6;

        RoomHub left(true), right(true);
        int notifications = 0;
        QString sender, kind, inboundRoom;
        QObject::connect(&left, &RoomHub::incomingMessage, &left,
            [&](const QString &, const QString &room, const QString &who, const QString &type) {
                ++notifications;
                inboundRoom = room;
                sender = who;
                kind = type;
            });
        if (!left.join(url, firstRoom, alphaKey, QStringLiteral("Ali"))
            || !right.join(url, firstRoom, alphaKey, QStringLiteral("Mina"))
            || !await([&] { return !peer(left.active(), QStringLiteral("Mina")).isEmpty()
                                   && !peer(right.active(), QStringLiteral("Ali")).isEmpty(); })) return 7;
        auto *alpha = left.active();
        const auto alphaInfo = roomInfo(left, firstRoom);
        const auto alphaId = alphaInfo.value("id").toString();
        if (alphaId.isEmpty() || alphaInfo.contains("token") || alphaInfo.contains("key")
            || !left.inviteKey().isEmpty() || alpha->voiceEndpoint().path() != QStringLiteral("/v1/voice")
            || alpha->voiceCredentials().value("room").toString() != firstRoom) return 8;
        alpha->selectPeer(peer(alpha, QStringLiteral("Mina")));
        right.active()->selectPeer(peer(right.active(), QStringLiteral("Ali")));
        if (!left.join(url, secondRoom, betaKey, QStringLiteral("Ali"))
            || left.roomList().size() != 2 || alpha->state() != QStringLiteral("online")
            || left.active() == alpha) return 9;
        auto *beta = left.active();
        if (!right.active()->send(QStringLiteral("This stays in alpha"))
            || !await([&] { return notifications == 1; })
            || inboundRoom != firstRoom || sender != QStringLiteral("Mina") || kind != QStringLiteral("text")
            || roomInfo(left, firstRoom).value("unread").toInt() != 1
            || !beta->messages().isEmpty()) return 10;
        if (!left.activate(alphaId) || left.active() != alpha
            || alpha->messages().size() != 1 || alpha->selectedPeerName() != QStringLiteral("Mina")
            || roomInfo(left, firstRoom).value("unread").toInt() != 1
            || !left.markChatRead(alphaId, alpha->selectedPeerId())
            || roomInfo(left, firstRoom).value("unread").toInt() != 0) return 11;
        if (!left.join(url, firstRoom, alphaKey, QStringLiteral("Ali"))
            || left.active() != alpha || left.roomList().size() != 2 || alpha->messages().size() != 1) return 12;
        if (!left.showInvite(alphaId) || left.inviteKey() != alphaKey
            || !left.activate(roomInfo(left, secondRoom).value("id").toString())
            || !left.inviteKey().isEmpty()) return 13;
        if (!left.create(url, QStringLiteral("Ali"))
            || !await([&] { return !left.creating() && left.roomList().size() == 3
                                && left.active()->state() == QStringLiteral("online"); })) return 14;
        const auto freshRoom = left.inviteRoom(), freshKey = left.inviteKey();
        if (freshRoom.isEmpty() || freshKey.size() < 32 || left.inviteAddress().isEmpty()) return 15;
        if (!right.join(url, freshRoom, freshKey, QStringLiteral("Mina"))
            || !await([&] { return !peer(right.active(), QStringLiteral("Ali")).isEmpty()
                                && !peer(left.active(), QStringLiteral("Mina")).isEmpty(); })) return 16;
        if (!await([&] { return left.active()->roomOwner() && left.active()->roomChatSupported()
                                 && right.active()->roomChatSupported(); })
            || right.active()->roomOwner() || right.active()->updateRoomOptions("Fake name", "Forged")
            || !left.active()->updateRoomOptions("Weekend plans", "Everyone is welcome here.")
            || !await([&] { return right.active()->roomTitle() == "Weekend plans"
                                 && right.active()->roomDescription() == "Everyone is welcome here."; })) return 22;
        left.setViewedRoom(roomInfo(left, freshRoom).value("id").toString());
        if (!right.active()->sendRoomText("Hello to the whole room")
            || !await([&] {
                const auto groupRows = left.active()->roomMessages(), senderRows = right.active()->roomMessages();
                return groupRows.size() == 1 && senderRows.size() == 1
                    && groupRows.first().toMap().value("text") == "Hello to the whole room"
                    && senderRows.first().toMap().value("delivery") == "accepted";
            })
            || !left.active()->messages().isEmpty() || !alpha->roomMessages().isEmpty()
            || roomInfo(left, freshRoom).value("unread").toInt() != 1
            || !left.active()->markVisibleRead("@room", {left.active()->roomMessages().constFirst().toMap().value("messageId").toString()})
            || roomInfo(left, freshRoom).value("unread").toInt() != 0) return 23;
        const auto freshId = roomInfo(left, freshRoom).value("id").toString();
        int details = 0;
        QObject::connect(&left, &RoomHub::incomingMessageDetail, &left,
            [&](const QString &scope, const QString &, const QString &peer, const QString &who,
                const QString &type, const QString &body) {
                if (scope == freshId && peer == "@room" && who == "Mina" && type == "text"
                    && body == "Check this, @Ali!") ++details;
            });
        left.setNotificationMode(freshId, "mentions");
        const int before = notifications;
        if (!right.active()->sendRoomText("No mention; @Alice and name@Ali.example do not match.")
            || !await([&] { return left.active()->roomMessages().size() == 2; })
            || notifications != before || !left.mentions().isEmpty()) return 29;
        const auto quotedId = right.active()->roomMessages().first().toMap().value("messageId").toString();
        if (quotedId.isEmpty() || !right.active()->sendRoomReply("Check this, @Ali!", quotedId)
            || !await([&] { return left.active()->roomMessages().size() == 3 && details == 1; })
            || left.active()->roomMessages().last().toMap().value("replyTo") != quotedId
            || notifications != before + 1 || left.mentions().size() != 1
            || left.mentions().first().toMap().value("roomId") != freshId
            || left.mentions().first().toMap().value("messageId")
               != left.active()->roomMessages().last().toMap().value("messageId")) return 30;
        left.setNotificationMode(freshId, "muted");
        if (!right.active()->sendRoomText("@Ali, this must not notify.")
            || !await([&] { return left.active()->roomMessages().size() == 4; })
            || notifications != before + 1 || left.mentions().size() != 2) return 31;
        const auto firstMention = left.mentions().first().toMap().value("messageId").toString();
        const auto lastMention = left.mentions().last().toMap().value("messageId").toString();
        if (firstMention.isEmpty() || firstMention == lastMention || left.unreadMentions() != 2
            || !left.markMentionsSeen(freshId, {firstMention}) || left.unreadMentions() != 1
            || !left.markMentionsSeen(freshId, {lastMention}) || left.unreadMentions() != 0
            || left.mentions().size() != 2 || roomInfo(left, freshRoom).value("homeUnread").toInt() < 1) return 39;
        if (!RoomHub::mentionsName(QString::fromUtf8("سلام @سعید!"), QString::fromUtf8("سعید"))
            || !RoomHub::mentionsName(QStringLiteral("@New Ali hello"), QStringLiteral("New Ali"))
            || RoomHub::mentionsName(QStringLiteral("@New Alice"), QStringLiteral("New Ali"))) return 32;
        const auto groupRow = [&]() -> QVariantMap {
            for (const auto &row : left.active()->roomMessages())
                if (row.toMap().value("messageId") == quotedId) return row.toMap();
            return {};
        };
        if (left.active()->mutateRoomMessage(quotedId, true, "not my message", false)
            || !right.active()->mutateRoomMessage(quotedId, true, "Edited Room message", false)
            || !await([&] { return groupRow().value("text") == "Edited Room message"
                && groupRow().value("messageEdited").toBool(); })
            || !right.active()->mutateRoomMessage(quotedId, true, {}, true)
            || !await([&] { return groupRow().isEmpty() && left.active()->roomMessages().size() == 3; })) return 33;
        auto *freshRight = right.active();
        freshRight->selectPeer(peer(freshRight, "Ali"));
        left.active()->selectPeer(peer(left.active(), "Mina"));
        if (!freshRight->send("Private original")
            || !await([&] { return !left.active()->messages().isEmpty() && !freshRight->messages().isEmpty()
                && freshRight->messages().last().toMap().value("delivery") == "accepted"; })) return 34;
        const auto privateId = freshRight->messages().last().toMap().value("messageId").toString();
        if (privateId.isEmpty() || !freshRight->mutateRoomMessage(privateId, false, "Private edited", false)
            || !await([&] { return left.active()->messages().last().toMap().value("text") == "Private edited"; })
            || !freshRight->mutateRoomMessage(privateId, false, {}, true)
            || !await([&] { return left.active()->messages().isEmpty() && freshRight->messages().isEmpty(); })) return 35;
        left.setDisplayName(QStringLiteral("New Ali"));
        if (!await([&] { return !peer(right.active(), QStringLiteral("New Ali")).isEmpty(); })
            || alpha->displayName() != QStringLiteral("New Ali")) return 17;
        // A direct call to a joined but inactive room must arrive once in that room;
        // it must not switch the user's current chat view.
        int rings = 0, groupStarts = 0;
        QString calledRoom, caller;
        QNetworkAccessManager voice;
        QObject::connect(&left, &RoomHub::incomingCall, &left,
            [&](const QString &, const QString &room, const QString &person) {
                ++rings; calledRoom = room; caller = person;
            });
        QObject::connect(&left, &RoomHub::groupCallStarted, &left,
            [&](const QString &, const QString &room) {
                if (room == firstRoom) ++groupStarts;
            });
        if (!right.activate(roomInfo(right, firstRoom).value("id").toString())
            || !await([&] { return !peer(right.active(), QStringLiteral("New Ali")).isEmpty(); })
            || !voiceAction(voice, right.active(), QStringLiteral("dial"),
                            peer(right.active(), QStringLiteral("New Ali")))
            || !await([&] { return rings == 1; }) || calledRoom != firstRoom
            || caller != QStringLiteral("Mina") || left.active() == alpha) return 20;
        if (!voiceAction(voice, alpha, QStringLiteral("decline"))
            || !voiceAction(voice, right.active(), QStringLiteral("join-group"))
            || !await([&] { return groupStarts == 1; }) || rings != 1
            || left.active() == alpha) return 21;
        if (!left.leave(roomInfo(left, freshRoom).value("id").toString()) || !left.inviteKey().isEmpty()
            || left.roomList().size() != 2 || left.active() != beta
            || left.active()->state() != QStringLiteral("online")) return 18;
        left.leaveAll();
        if (!left.roomList().isEmpty() || !left.inviteKey().isEmpty()
            || left.active()->state() != QStringLiteral("disconnected")
            || !left.active()->voiceEndpoint().isEmpty()) return 19;

        QString savedId, savedActiveId;
        {
            RoomHub remembered(true, true);
            if (!remembered.join(url, firstRoom, alphaKey, "Restarting")
                || !remembered.join(url, secondRoom, betaKey, "Restarting")) return 24;
            savedId = roomInfo(remembered, firstRoom).value("id").toString();
            savedActiveId = roomInfo(remembered, secondRoom).value("id").toString();
        }
        RoomHub restored(true, true);
        restored.restoreRooms("Reconnected");
        if (restored.roomList().size() != 2 || restored.active()->displayName() != "Reconnected"
            || roomInfo(restored, firstRoom).value("id") != savedId
            || roomInfo(restored, secondRoom).value("id") != savedActiveId
            || !roomInfo(restored, secondRoom).value("active").toBool()
            || !await([&] { return restored.active()->state() == "online"; })) return 25;
        if (!restored.leave(savedId)) return 26;
        RoomHub persistedLeave(true, true);
        persistedLeave.restoreRooms("Reconnected");
        if (persistedLeave.roomList().size() != 1 || !roomInfo(persistedLeave, firstRoom).isEmpty()) return 27;
        return 0;
    };
    const int result = exercise();
    if (server.state() != QProcess::NotRunning) {
        server.kill();
        server.waitForFinished(2000);
    }
    if (result) qCritical("Nearline multi-room integration failed at check %d", result);
    return result;
}
