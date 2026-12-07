#include "deviceprotocol.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QString>
#include <QtEndian>

#include <algorithm>
#include <iostream>

namespace {
const auto alice = QStringLiteral("10000000-0000-4000-8000-000000000001");
const auto bob = QStringLiteral("10000000-0000-4000-8000-000000000002");
const auto cara = QStringLiteral("10000000-0000-4000-8000-000000000003");
const auto room = QStringLiteral("friends");
const auto token = QString(48, 't');
const auto transfer = QStringLiteral("10000000-0000-4000-8000-000000000010");

QString idFor(int n) { return QStringLiteral("20000000-0000-4000-8000-%1").arg(n, 12, 16, QLatin1Char('0')); }

QJsonObject credentials(const QString &id) {
    return {{"id", id}, {"room", room}, {"token", token}, {"key", QString(48, id.back())}};
}

QJsonObject text(const QString &to, int n) {
    return {{"kind", "text"}, {"id", idFor(n)}, {"text", "Hello from a device room!"}, {"to", to}};
}

struct Harness {
    qint64 now = 0;
    DeviceProtocol host{room, token, [&] { return now; }};
    DeviceProtocol::Response sync(const QString &id, qint64 cursor = 0, QJsonArray out = {}, bool chunks = true) {
        auto body = credentials(id);
        body.insert("name", id == alice ? "Alice" : id == bob ? "Bob" : "Cara");
        body.insert("cursor", cursor);
        body.insert("outbox", out);
        body.insert("fileChunks", chunks);
        return host.handle("/v1/sync", body);
    }
    DeviceProtocol::Response voice(const QString &id, const QString &action, const QString &to = {}, const QByteArray &pcm = {}) {
        auto body = credentials(id);
        body.insert("action", action);
        body.insert("to", to);
        body.insert("pcm", QString::fromLatin1(pcm.toBase64()));
        return host.handle("/v1/voice", body);
    }
};
}

#define CHECK(expr) do { if (!(expr)) { std::cerr << "line " << __LINE__ << ": " #expr << '\n'; return 1; } } while (false)

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    Harness h;
    CHECK(h.host.handle("/bad", {}).first == 404);
    CHECK(h.host.handle("/healthz", {}).first == 200);
    auto wrong = credentials(alice);
    wrong.insert("token", QString(48, 'w'));
    CHECK(h.host.handle("/v1/sync", wrong).first == 403);
    CHECK(h.voice(alice, "poll").first == 403);

    const auto joinedA = h.sync(alice);
    CHECK(joinedA.first == 200);
    CHECK(h.sync(alice).first == 429);
    auto spoof = credentials(alice);
    spoof.insert("key", QString(48, 'z'));
    spoof.insert("name", "spoof");
    spoof.insert("cursor", 0);
    spoof.insert("outbox", QJsonArray{});
    CHECK(h.host.handle("/v1/sync", spoof).first == 409);
    const auto joinedB = h.sync(bob);
    CHECK(joinedB.first == 200 && joinedB.second["peers"].toArray().size() == 1);
    CHECK(joinedB.second["peers"].toArray().first().toObject()["fileChunks"].toBool());

    h.now += 800;
    const auto sent = h.sync(alice, 0, {text(bob, 1)});
    CHECK(sent.first == 200 && sent.second["accepted"].toArray().size() == 1);
    const auto read = h.sync(bob, joinedB.second["cursor"].toInteger());
    CHECK(read.first == 200 && read.second["messages"].toArray().size() == 1);
    CHECK(read.second["messages"].toArray().first().toObject()["from"].toString() == alice);
    h.now += 800;
    const auto repeated = h.sync(alice, 0, {text(bob, 1)});
    CHECK(repeated.first == 200 && repeated.second["accepted"].toArray().size() == 1);
    CHECK(h.sync(bob, read.second["cursor"].toInteger()).second["messages"].toArray().isEmpty());

    h.now += 800;
    CHECK(h.sync(alice, (1LL << 53) - 1).second["cursorReset"].toBool());
    CHECK(h.sync(cara).first == 200);

    auto activitySync = [&](const QString &id, QJsonArray watches = {}, QJsonArray ops = {}, QJsonArray out = {}) {
        h.now += 800;
        auto body = credentials(id);
        const QJsonObject extras{
            {"name", id == alice ? "Alice" : id == bob ? "Bob" : "Cara"},
            {"cursor", 0}, {"outbox", out}, {"roomChat", true}, {"fileChunks", true},
            {"messageActivitySupported", true},
            {"activityWatch", watches}, {"activityOps", ops}};
        for (auto it = extras.constBegin(); it != extras.constEnd(); ++it) body.insert(it.key(), it.value());
        return h.host.handle("/v1/sync", body);
    };
    const QJsonObject dmActivity{{"author", alice}, {"id", idFor(1)}, {"room", false}};
    auto react = dmActivity;
    react.insert("seen", true);
    react.insert("emoji", QStringLiteral("👍"));
    react.insert("name", "Forged");
    CHECK(activitySync(alice, {dmActivity}).second["messageActivity"].toArray().isEmpty());
    CHECK(activitySync(cara, {dmActivity}, {react}).second["messageActivity"].toArray().isEmpty());
    CHECK(activitySync(bob, {dmActivity}, {react}).second["messageActivity"].toArray().size() == 1);
    auto activity = activitySync(alice, {dmActivity}).second["messageActivity"].toArray().first().toObject();
    CHECK(activity["peer"].toString() == bob);
    CHECK(activity["seenBy"].toArray().first().toObject()["name"].toString() == "Bob");
    CHECK(activity["reactions"].toArray().first().toObject()["emoji"].toString() == QStringLiteral("👍"));

    // Exercise the new relay protocol at the exact 50 MB boundary using all
    // twelve real-sized chunks and matching raw-byte digest after reassembly.
    constexpr qsizetype maxFile = 50'000'000;
    constexpr qsizetype chunk = 4'500'000;
    QCryptographicHash before(QCryptographicHash::Sha256), after(QCryptographicHash::Sha256);
    qint64 cursor = read.second["cursor"].toInteger();
    for (qsizetype offset = 0, n = 0; offset < maxFile; offset += chunk, ++n) {
        QByteArray bytes(std::min(chunk, maxFile - offset), static_cast<char>(n));
        before.addData(bytes);
        const QJsonObject part{{"id", idFor(100 + n)}, {"kind", "file-part"}, {"to", bob},
            {"transfer", transfer}, {"index", n}, {"total", (maxFile + chunk - 1) / chunk},
            {"bytes", maxFile}, {"name", "submission.bin"}, {"data", QString::fromLatin1(bytes.toBase64())}};
        h.now += 800;
        CHECK(h.sync(alice, 0, {part}).second["accepted"].toArray().size() == 1);
        if (n == 0) {
            auto competing = part;
            competing["id"] = idFor(500);
            competing["transfer"] = idFor(501);
            const auto response = h.sync(cara, 0, {competing});
            CHECK(response.first == 200 && response.second["accepted"].toArray().isEmpty()
                && response.second["rejected"].toArray().isEmpty());
        }
        const auto result = h.sync(bob, cursor);
        const auto messages = result.second["messages"].toArray();
        CHECK(result.first == 200 && messages.size() == 1);
        const auto message = messages.first().toObject();
        CHECK(message["index"].toInteger() == n && message["transfer"].toString() == transfer
            && message["name"].toString() == "submission.bin" && message["bytes"].toInteger() == maxFile);
        after.addData(QByteArray::fromBase64(message["data"].toString().toLatin1()));
        cursor = result.second["cursor"].toInteger();
    }
    CHECK(before.result() == after.result());

    h.now += 800;
    CHECK(h.sync(bob, cursor, {}, false).first == 200);
    QJsonObject invalid{{"id", idFor(205)}, {"kind", "file-part"}, {"to", bob},
        {"transfer", transfer}, {"index", 0}, {"total", 2}, {"bytes", 6'000'000},
        {"name", "unavailable.bin"}, {"data", QString::fromLatin1(QByteArray(chunk, 'x').toBase64())}};
    CHECK(h.sync(alice, 0, {invalid}).second["rejected"].toArray().size() == 1);
    invalid["bytes"] = maxFile + 1;
    h.now += 800;
    CHECK(h.sync(alice, 0, {invalid}).first == 400);
    CHECK(h.sync(cara).first == 200);

    CHECK(h.voice(alice, "dial", bob).second["state"] == "outgoing");
    CHECK(h.voice(bob, "poll").second["state"] == "incoming");
    CHECK(h.voice(bob, "accept").first == 429);
    h.now += 850;
    auto b = h.sync(bob, cursor);
    CHECK(!b.second["voice"].toObject()["incoming"].toString().isEmpty());
    CHECK(h.voice(bob, "accept").second["state"] == "active");
    CHECK(h.voice(alice, "poll", {}, QByteArray::fromHex("000180ff")).second["state"] == "active");
    h.now += 60;
    CHECK(QByteArray::fromBase64(h.voice(bob, "poll").second["pcm"].toString().toLatin1())
        == QByteArray::fromHex("000180ff"));
    CHECK(h.voice(alice, "leave").second["state"] == "idle");

    h.now += 60;
    CHECK(h.voice(alice, "join-group").second["mode"] == "group");
    CHECK(h.voice(bob, "join-group").second["mode"] == "group");
    CHECK(h.voice(cara, "join-group").second["participants"].toArray().size() == 2);
    h.now += 60;
    CHECK(h.voice(alice, "poll", {}, QByteArray::fromHex("3075")).first == 200);
    CHECK(h.voice(bob, "poll", {}, QByteArray::fromHex("1027")).first == 200);
    const auto mixed = QByteArray::fromBase64(h.voice(cara, "poll").second["pcm"].toString().toLatin1());
    CHECK(mixed.size() == 2 && qFromLittleEndian<qint16>(mixed.constData()) == 32767);
    h.now += 6100;
    CHECK(h.voice(cara, "poll").second["state"] == "idle");
    h.now += 600000;
    CHECK(h.sync(alice, 0, {text(bob, 1)}).first == 200);
    auto clean = h.sync(bob, cursor);
    CHECK(clean.first == 200 && clean.second["messages"].toArray().size() == 1);
    // Room broadcast is separate from direct traffic, and an invite alone
    // must not grant creator rights.
    const auto owner = QString(48, 'o');
    qint64 roomTime = 1200;
    DeviceProtocol shared{room, token, [&] { return roomTime; }, owner};
    const auto syncRoom = [&](const QString &id, bool supported, const QString &proof = {},
                              QJsonObject options = {}, QJsonArray rows = {}) {
        auto body = credentials(id);
        body.insert("name", id == alice ? "Alice" : "Bob");
        body.insert("cursor", 0);
        body.insert("outbox", rows);
        body.insert("roomChat", supported);
        if (!proof.isEmpty()) body.insert("roomOwner", proof);
        if (!options.isEmpty()) body.insert("roomOptions", options);
        roomTime += 700;
        return shared.handle("/v1/sync", body);
    };
    const QJsonObject options{{"title", "Weekend"}, {"description", "A planning room"}};
    CHECK(syncRoom(bob, true, token, options).first == 403);
    const auto manage = syncRoom(alice, true, owner, options);
    CHECK(manage.first == 200 && manage.second["roomOwner"].toBool());
    CHECK(syncRoom(bob, true).second["roomDescription"] == "A planning room");
    const QJsonObject message{{"id", idFor(927)}, {"kind", "room-text"}, {"to", "@room"}, {"text", "Hello room"}};
    CHECK(syncRoom(alice, true, {}, {}, {message}).second["accepted"].toArray().size() == 1);
    CHECK(syncRoom(bob, false).second["messages"].toArray().isEmpty());
    const auto received = syncRoom(bob, true).second["messages"].toArray();
    CHECK(received.size() == 1 && received.first().toObject()["kind"] == "room-text");
    CHECK(syncRoom(alice, true).second["messages"].toArray().isEmpty());

    const QJsonObject roomVoice{{"id", idFor(928)}, {"kind", "room-voice"}, {"to", "@room"},
                                {"name", "clip.wav"}, {"data", "YQ=="}};
    CHECK(syncRoom(bob, true, {}, {}, {roomVoice}).second["rejected"].toArray().size() == 1);
    auto voiceOptions = options;
    voiceOptions["voiceNotes"] = true;
    voiceOptions["groupCalls"] = false;
    CHECK(syncRoom(bob, true, token, voiceOptions).first == 403);
    CHECK(syncRoom(alice, true, owner, voiceOptions).second["roomVoiceNotes"].toBool());
    CHECK(syncRoom(bob, true, {}, {}, {roomVoice}).second["accepted"].toArray().size() == 1);
    const auto checkVoice = syncRoom(alice, true).second["messages"].toArray();
    CHECK(checkVoice.size() == 1 && checkVoice.first().toObject()["kind"] == "room-voice");
    auto voiceRequest = credentials(bob);
    voiceRequest["action"] = "join-group";
    CHECK(shared.handle("/v1/voice", voiceRequest).first == 403);

    // Advance the clock beyond presence, but not membership. A transiently
    // stale desktop remains a valid direct-text destination.
    roomTime += 12'000;
    const auto staleDirect = syncRoom(bob, true, {}, {}, {text(alice, 929)});
    CHECK(staleDirect.second["accepted"].toArray().size() == 1);
    CHECK(!staleDirect.second["peers"].toArray().first().toObject()["online"].toBool());
    CHECK(syncRoom(alice, true).second["messages"].toArray().size() == 2);
    const auto syncFiles = [&](const QString &id, bool supported, QJsonArray rows = {}) {
        auto body = credentials(id);
        body.insert("name", id == alice ? "Alice" : "Bob");
        body.insert("cursor", 0);
        body.insert("outbox", rows);
        body.insert("roomChat", true);
        body.insert("roomFiles", supported);
        roomTime += 800;
        return shared.handle("/v1/sync", body);
    };
    const QJsonObject roomFile{{"id", idFor(930)}, {"kind", "room-file"}, {"to", "@room"},
                               {"name", "notes.txt"}, {"data", "YQ=="}};
    CHECK(syncFiles(alice, false, {roomFile}).second["rejected"].toArray().size() == 1);
    const auto fileResult = syncFiles(alice, true, {roomFile});
    CHECK(fileResult.second["roomFiles"].toBool() && fileResult.second["accepted"].toArray().size() == 1);
    const auto containsRoomFile = [](const QJsonArray &messages) {
        return std::any_of(messages.begin(), messages.end(), [](const auto &row) {
            return row.toObject().value("kind").toString() == "room-file";
        });
    };
    CHECK(!containsRoomFile(syncFiles(bob, false).second["messages"].toArray()));
    CHECK(containsRoomFile(syncFiles(bob, true).second["messages"].toArray()));
    CHECK(!containsRoomFile(syncFiles(alice, true).second["messages"].toArray()));
    const auto administration = [&](const QString &id, const QString &proof, const QString &roomToken,
                                    const QJsonObject &op = {}) {
        auto body = credentials(id);
        body.insert("name", id == alice ? "Alice" : id == bob ? "Bob" : "Cara");
        body.insert("cursor", 0);
        body.insert("outbox", QJsonArray{});
        body.insert("roomChat", true);
        body.insert("token", roomToken);
        if (!proof.isEmpty()) body.insert("roomOwner", proof);
        if (!op.isEmpty()) body.insert("roomAdmin", op);
        roomTime += 800;
        return shared.handle("/v1/sync", body);
    };
    const QJsonObject createInvite{{"id", idFor(931)}, {"action", "invite"}, {"minutes", 1}, {"once", true}};
    const auto ok = [](const DeviceProtocol::Response &response) {
        return response.first == 200 && response.second["roomAdminResult"].toObject()["ok"].toBool();
    };
    CHECK(!ok(administration(bob, {}, token, createInvite)));
    const auto created = administration(alice, owner, token, createInvite);
    CHECK(ok(created));
    const auto managed = created.second["roomAdminResult"].toObject()["token"].toString();
    const auto label = created.second["managedInvites"].toArray().first().toObject()["id"].toString();
    CHECK(managed.size() == 43 && !label.isEmpty());
    CHECK(administration(cara, {}, managed).first == 200);
    CHECK(administration(bob, {}, managed).first == 403);
    CHECK(ok(administration(alice, owner, token, {{"id", idFor(932)}, {"action", "revoke"}, {"invite", label}})));
    CHECK(administration(cara, {}, managed).first == 200);
    CHECK(ok(administration(alice, owner, token, {{"id", idFor(933)}, {"action", "grant"}, {"member", bob}})));
    CHECK(administration(bob, {}, token).second["roomModerator"].toBool());
    CHECK(!ok(administration(bob, {}, token, {{"id", idFor(934)}, {"action", "grant"}, {"member", cara}})));
    CHECK(!ok(administration(bob, {}, token, {{"id", idFor(935)}, {"action", "kick"}, {"member", alice}})));
    CHECK(ok(administration(bob, {}, token, {{"id", idFor(936)}, {"action", "pin"}, {"sender", alice}, {"message", idFor(927)}})));
    CHECK(administration(cara, {}, managed).second["roomPins"].toArray().size() == 1);
    CHECK(ok(administration(bob, {}, token, {{"id", idFor(937)}, {"action", "kick"}, {"member", cara}})));
    CHECK(administration(cara, {}, managed).first == 403);
    CHECK(ok(administration(alice, owner, token, {{"id", idFor(938)}, {"action", "demote"}, {"member", bob}})));
    CHECK(!administration(bob, {}, token).second["roomModerator"].toBool());
    CHECK(!ok(administration(bob, {}, token, {{"id", idFor(939)}, {"action", "edit"},
        {"message", idFor(927)}, {"room", true}, {"text", "Not mine"}})));
    CHECK(ok(administration(alice, {}, token, {{"id", idFor(940)}, {"action", "edit"},
        {"message", idFor(927)}, {"room", true}, {"text", "Edited room"}})));
    auto edited = administration(bob, {}, token).second["roomEdits"].toArray();
    CHECK(edited.size() == 1 && edited.first().toObject()["text"] == "Edited room");
    CHECK(ok(administration(alice, {}, token, {{"id", idFor(941)}, {"action", "delete"},
        {"message", idFor(927)}, {"room", true}})));
    const auto afterDelete = administration(bob, {}, token).second;
    edited = afterDelete["roomEdits"].toArray();
    CHECK(edited.size() == 1 && edited.first().toObject()["deleted"].toBool()
        && edited.first().toObject()["text"].toString().isEmpty());
    CHECK(afterDelete["roomPins"].toArray().isEmpty());
    return 0;
}
