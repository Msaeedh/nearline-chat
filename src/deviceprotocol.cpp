#include "deviceprotocol.h"
#include "deviceversion.h"
#include "transportsecurity.h"
#include <openssl/rand.h>

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr qsizetype bodyLimit = 8 * 1024 * 1024;
// Holds one full 20 MiB room-file batch after base64 overhead, plus normal traffic.
constexpr qsizetype queueLimit = 32 * 1024 * 1024;
constexpr qsizetype inlineMediaMax = 5 * 1024 * 1024;
constexpr qsizetype segmentMax = 4'500'000;
constexpr qsizetype maxFile = 50'000'000;
constexpr qint64 memberTtl = 20 * 60 * 1000;
constexpr qint64 messageTtl = 10 * 60 * 1000;
constexpr qint64 presenceTtl = 10'000;
constexpr qint64 filePartTtl = 90'000;
constexpr qint64 offerTtl = 25'000;
constexpr qint64 activeCallTtl = 6'000;
constexpr qint64 frameTtl = 650;
constexpr qsizetype maxPcm = 6400;
constexpr qint64 maxCursor = (1LL << 53) - 1;

DeviceProtocol::Response fail(int status, const char *description) {
    return {status, {{QStringLiteral("error"), QLatin1String(description)}}};
}

QByteArray digest(const QString &secret) {
    return QCryptographicHash::hash(secret.toLatin1(), QCryptographicHash::Sha256);
}

bool equalHash(const QByteArray &a, const QByteArray &b) {
    if (a.size() != b.size()) return false;
    unsigned char diff = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        diff |= static_cast<unsigned char>(a.at(i) ^ b.at(i));
    return diff == 0;
}

bool validId(const QString &id) {
    return id.size() == 36 && !QUuid(id).isNull()
        && QUuid(id).toString(QUuid::WithoutBraces) == id;
}

bool validCredential(const QString &value) {
    static const QRegularExpression allowed(QStringLiteral(R"(\A[A-Za-z0-9_-]{32,128}\z)"));
    return allowed.match(value).hasMatch();
}

qint64 uintValue(const QJsonValue &value, qint64 max) {
    if (!value.isDouble()) return -1;
    const auto n = value.toDouble();
    if (!std::isfinite(n) || n < 0 || n > max || std::floor(n) != n) return -1;
    return static_cast<qint64>(n);
}

bool validText(const QString &value, qsizetype length, bool multiline = false) {
    if (value.size() > length || value.trimmed().isEmpty()) return false;
    for (qsizetype i = 0; i < value.size(); ++i) {
        const auto ch = value.at(i);
        if (ch.isHighSurrogate()) {
            if (++i >= value.size() || !value.at(i).isLowSurrogate()) return false;
            continue;
        }
        if (ch.isLowSurrogate() || (ch.category() == QChar::Other_Control
            && (!multiline || (ch != '\n' && ch != '\r' && ch != '\t'))))
            return false;
    }
    return true;
}

QByteArray decode(const QString &value, qsizetype max) {
    if (value.size() > ((max + 2) / 3) * 4) return {};
    const auto encoded = value.toLatin1();
    auto result = QByteArray::fromBase64Encoding(encoded, QByteArray::AbortOnBase64DecodingErrors);
    if (!result || result.decoded.size() > max || result.decoded.toBase64() != encoded) return {};
    return std::move(result.decoded);
}

QJsonObject checkedMessage(const QJsonObject &raw, const QString &sender) {
    const auto id = raw.value("id").toString();
    const auto recipient = raw.value("to").toString();
    const auto kind = raw.value("kind").toString();
    const bool roomMessage = kind == QLatin1String("room-text") || kind == QLatin1String("room-voice")
        || kind == QLatin1String("room-file");
    if (!validId(id) || recipient == sender
        || (roomMessage ? recipient != QLatin1String("@room") : !validId(recipient))) return {};
    QJsonObject message{{"id", id}, {"to", recipient}, {"from", sender}, {"kind", kind}};
    if (kind == QLatin1String("text") || kind == QLatin1String("room-text")) {
        const auto value = raw.value("text").toString();
        if (!validText(value, 2000, true) || value.toUtf8().size() > 3072) return {};
        message.insert("text", value);
        const auto quote = raw.value("replyTo").toString();
        if (validId(quote) && quote != id) message.insert("replyTo", quote);
    } else if (kind == QLatin1String("file") || kind == QLatin1String("voice")
               || kind == QLatin1String("room-voice") || kind == QLatin1String("room-file")
               || kind == QLatin1String("file-part")) {
        const auto name = raw.value("name").toString();
        const auto data = raw.value("data").toString();
        if (!validText(name, 160) || name.contains('/') || name.contains('\\')
            || name == QLatin1String(".") || name == QLatin1String("..")) return {};
        if (kind == QLatin1String("room-voice") && !name.endsWith(QStringLiteral(".wav"), Qt::CaseInsensitive)
            && !name.endsWith(QStringLiteral(".m4a"), Qt::CaseInsensitive)) return {};
        message.insert("name", name);
        if (kind == QLatin1String("file-part")) {
            const auto transfer = raw.value("transfer").toString();
            const auto index = uintValue(raw.value("index"), (maxFile - 1) / segmentMax);
            const auto total = uintValue(raw.value("total"), (maxFile + segmentMax - 1) / segmentMax);
            const auto bytes = uintValue(raw.value("bytes"), maxFile);
            if (!validId(transfer) || index < 0 || bytes <= inlineMediaMax || total != (bytes + segmentMax - 1) / segmentMax
                || index >= total || decode(data, segmentMax).size() != std::min<qint64>(segmentMax, bytes - index * segmentMax))
                return {};
            message.insert("transfer", transfer);
            message.insert("index", index);
            message.insert("total", total);
            message.insert("bytes", bytes);
        } else if (decode(data, inlineMediaMax).isEmpty()) {
            return {};
        }
        message.insert("data", data);
    } else {
        return {};
    }
    return message;
}
}

DeviceProtocol::DeviceProtocol(QString room, QString token, Clock clock, QString owner)
    : room_(std::move(room)), secretHash_(digest(token)), ownerHash_(owner.isEmpty() ? QByteArray{} : digest(owner)),
      clock_(std::move(clock)),
      seq_(QDateTime::currentMSecsSinceEpoch() * 1024) {
    if (!NearlineSecurity::inviteFingerprint(token).isEmpty()) invitePrefix_ = token.left(token.size() - 43);
    elapsed_.start();
}

QJsonObject DeviceProtocol::roomOptions() const {
    return {{"title", title_}, {"description", description_},
            {"voiceNotes", voiceNotes_}, {"groupCalls", groupCalls_}};
}

void DeviceProtocol::setInitialRoomOptions(const QJsonObject &options) {
    title_ = options.value("title").toString().left(64);
    description_ = options.value("description").toString().left(250);
    voiceNotes_ = options.value("voiceNotes").toBool();
    groupCalls_ = options.value("groupCalls").toBool(true);
}

DeviceProtocol::Response DeviceProtocol::handle(const QByteArray &path, const QJsonObject &body) {
    if (path == "/healthz") return {200, {{"ok", true}}};
    if (path != "/v1/sync" && path != "/v1/voice") return fail(404, "Not found");
    const auto identity = body.value("id").toString();
    const auto key = body.value("key").toString();
    const auto token = body.value("token").toString();
    if (!validId(identity) || !validCredential(key) || !validCredential(token))
        return fail(400, "Invalid request credentials");
    if (body.value("room").toString() != room_) return fail(403, "Invalid room or invite token");
    const auto now = clock_ ? clock_() : elapsed_.elapsed();
    trim(now);
    for (auto it = invites_.begin(); it != invites_.end();)
        it = it->expires <= now ? invites_.erase(it) : std::next(it);
    for (auto it = adminResults_.begin(); it != adminResults_.end();)
        it = now - it->time >= messageTtl ? adminResults_.erase(it) : std::next(it);
    for (auto it = roomEdits_.begin(); it != roomEdits_.end();)
        it = now - it->time >= messageTtl ? roomEdits_.erase(it) : std::next(it);
    const auto proof = digest(key);
    const auto memberProof = identity.toLatin1() + proof;
    const auto hash = digest(token);
    const bool existing = equalHash(hash, secretHash_) || grants_.value(memberProof).contains(hash);
    const auto managed = invites_.find(hash);
    const bool joining = !existing && path == "/v1/sync" && managed != invites_.end()
        && (!managed->once || !managed->used);
    if (kicked_.contains(memberProof) || (!existing && !joining)) return fail(403, "Invalid room or invite token");
    if (joining && (grants_.size() >= 256 || grants_.value(memberProof).size() >= 16))
        return fail(503, "This room has reached its invitation limit");
    auto result = path == "/v1/sync" ? sync(body, identity, proof, now) : voice(body, identity, proof, now);
    if (joining && result.first == 200) {
        grants_[memberProof].insert(hash);
        auto used = invites_.find(hash);
        if (used != invites_.end() && used->once) used->used = true;
    }
    return result;
}

QJsonObject DeviceProtocol::administer(const QJsonValue &value, const QString &identity,
                                               const QByteArray &key, bool owner, qint64 now) {
    const auto request = value.toObject();
    const auto op = request.value("id").toString();
    if (!validId(op)) return {};
    const auto stamp = identity.toLatin1() + key + op.toLatin1();
    const auto previous = adminResults_.constFind(stamp);
    if (previous != adminResults_.cend()) return previous->result;
    QJsonObject answer{{"id", op}, {"ok", false}};
    if (adminResults_.size() >= 128) return answer;
    const auto kind = request.value("action").toString();
    const auto targetId = request.value("member").toString();
    auto target = members_.find(targetId);
    const bool targetVisible = validId(targetId) && targetId != identity
        && target != members_.end() && !owners_.contains(targetId);
    const bool moderator = equalHash(moderators_.value(identity), key);
    if (kind == "edit" || kind == "delete") {
        const auto message = request.value("message").toString();
        const auto label = identity + message;
        const auto prior = roomEdits_.constFind(label);
        const auto scope = messageActivity_.messageScope(identity, message);
        const auto text = request.value("text").toString().trimmed();
        const auto deleting = kind == "delete";
        if (validId(message) && !scope.first.isEmpty() && (prior != roomEdits_.cend() || roomEdits_.size() < 48)
            && (prior == roomEdits_.cend() || !prior->data.value("deleted").toBool())
            && request.value("room").isBool() && request.value("room").toBool() == (scope.first == "@room")
            && (deleting || ((scope.second == "text" || scope.second == "room-text")
                && validText(text, 2000, true) && text.toUtf8().size() <= 3072))) {
            if (deleting) roomPins_.remove(label);
            roomEdits_.insert(label, {now, scope.first, {{"sender", identity}, {"message", message},
                {"deleted", deleting}, {"text", deleting ? QString{} : text}, {"revision", ++seq_}}});
            for (auto it = queue_.begin(); it != queue_.end();) {
                if (it->value.value("from") != identity
                    || (it->value.value("id") != message && it->value.value("transfer") != message)) {
                    ++it;
                    continue;
                }
                if (deleting) {
                    queueSize_ -= it->size;
                    it = queue_.erase(it);
                } else {
                    it->value.insert("text", text);
                    ++it;
                }
            }
            answer.insert("ok", true);
        }
    } else if (kind == "invite" && owner && invites_.size() < 24 && request.value("once").isBool()) {
        const auto minutes = uintValue(request.value("minutes"), 1440);
        QByteArray entropy(32, Qt::Uninitialized);
        if (minutes > 0 && RAND_bytes(reinterpret_cast<unsigned char *>(entropy.data()), 32) == 1) {
            const auto token = invitePrefix_ + QString::fromLatin1(entropy.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
            invites_.insert(digest(token), {QUuid::createUuid().toString(QUuid::WithoutBraces),
                now + minutes * 60'000, request.value("once").toBool(), false});
            answer.insert("token", token);
            answer.insert("ok", true);
        }
    } else if (kind == "revoke" && owner) {
        const auto label = request.value("invite").toString();
        for (auto it = invites_.begin(); it != invites_.end(); ++it) {
            if (it->id != label) continue;
            invites_.erase(it);
            answer.insert("ok", true);
            break;
        }
    } else if (kind == "grant" && owner && targetVisible && moderators_.size() < 16) {
        moderators_.insert(targetId, target->keyHash);
        answer.insert("ok", true);
    } else if (kind == "demote" && owner && moderators_.remove(targetId)) {
        answer.insert("ok", true);
    } else if (kind == "kick" && (owner || moderator) && targetVisible && kicked_.size() < 256) {
        if (owner || !equalHash(moderators_.value(targetId), target->keyHash)) {
            const auto proof = targetId.toLatin1() + target->keyHash;
            kicked_.insert(proof);
            grants_.remove(proof);
            moderators_.remove(targetId);
            members_.erase(target);
            files_.remove(targetId);
            for (auto it = queue_.begin(); it != queue_.end();) {
                if (it->recipient != targetId) { ++it; continue; }
                queueSize_ -= it->size;
                it = queue_.erase(it);
            }
            trim(now);
            answer.insert("ok", true);
        }
    } else if ((kind == "pin" || kind == "unpin") && (owner || moderator)) {
        const auto sender = request.value("sender").toString(), message = request.value("message").toString();
        if (validId(sender) && validId(message)) {
            const auto label = sender + message;
            if (kind == "pin" && roomPins_.size() < 24 && messageActivity_.roomContains(sender, message)) {
                roomPins_.insert(label, {{"sender", sender}, {"message", message}});
                answer.insert("ok", true);
            } else if (kind == "unpin" && roomPins_.remove(label)) answer.insert("ok", true);
        }
    }
    adminResults_.insert(stamp, {now, answer});
    return answer;
}

DeviceProtocol::Response DeviceProtocol::sync(const QJsonObject &body, const QString &identity,
                                               const QByteArray &key, qint64 now) {
    const auto cursor = uintValue(body.value("cursor"), maxCursor);
    const auto outValue = body.value("outbox");
    const auto name = body.value("name").toString();
    if (cursor < 0 || !outValue.isArray() || outValue.toArray().size() > 4 || !validText(name, 48))
        return fail(400, "Invalid sync request");
    auto member = members_.find(identity);
    const bool newMember = member == members_.end();
    if (!newMember && !equalHash(member->keyHash, key)) return fail(409, "Device identity is already in use");
    if (!newMember && now - member->seen < 600) return fail(429, "Sync too frequent");
    if (newMember && members_.size() >= 16) return fail(503, "This room has reached its device limit");

    const auto photo = body.value("photo").toString();
    if ((!body.value("photo").isUndefined() && !body.value("photo").isString()) || photo.size() > 16 * 1024)
        return fail(400, "Invalid profile photo");
    if (!photo.isEmpty()) {
        const auto image = decode(photo, 12 * 1024);
        if (!image.startsWith("\xff\xd8\xff") || !image.endsWith("\xff\xd9"))
            return fail(400, "Invalid profile photo");
    }
    const auto chat = body.value("roomChat");
    const auto roomFiles = body.value("roomFiles");
    const auto owner = body.value("roomOwner").toString();
    const auto options = body.value("roomOptions");
    if ((!chat.isUndefined() && !chat.isBool()) || (!roomFiles.isUndefined() && !roomFiles.isBool())
        || (!owner.isEmpty() && !validCredential(owner))
        || (!options.isUndefined() && !options.isObject())) return fail(400, "Invalid room options");
    const bool ownsRoom = !owner.isEmpty() && !ownerHash_.isEmpty() && equalHash(digest(owner), ownerHash_);
    QString newTitle, newDescription;
    bool newVoiceNotes = voiceNotes_, newGroupCalls = groupCalls_;
    if (options.isObject()) {
        if (!ownsRoom) return fail(403, "Room owner authorization required");
        const auto fields = options.toObject();
        const auto title = fields.value("title"), description = fields.value("description");
        const auto voiceNotes = fields.value("voiceNotes"), groupCalls = fields.value("groupCalls");
        if (!title.isString() || !description.isString()
            || (!voiceNotes.isUndefined() && !voiceNotes.isBool())
            || (!groupCalls.isUndefined() && !groupCalls.isBool())) return fail(400, "Invalid room options");
        newVoiceNotes = voiceNotes.toBool(voiceNotes_);
        newGroupCalls = groupCalls.toBool(groupCalls_);
        newTitle = title.toString();
        newDescription = description.toString();
        if ((!newTitle.isEmpty() && !validText(newTitle, 64))
            || (!newDescription.isEmpty() && !validText(newDescription, 250)))
            return fail(400, "Invalid room options");
    }
    QList<QJsonObject> out;
    QSet<QString> seen;
    const auto batch = outValue.toArray();
    for (const auto &raw : batch) {
        auto item = checkedMessage(raw.toObject(), identity);
        const auto id = item.value("id").toString();
        if (item.isEmpty() || seen.contains(id)) return fail(400, "Invalid message");
        seen.insert(id);
        out.append(std::move(item));
    }

    if (options.isObject()) {
        title_ = newTitle.trimmed();
        description_ = newDescription.trimmed();
        voiceNotes_ = newVoiceNotes;
        groupCalls_ = newGroupCalls;
        if (!groupCalls_) {
            const int activeGroup = groupCall();
            if (activeGroup >= 0) calls_.removeAt(activeGroup);
        }
    }

    // Only the authenticated recipient can acknowledge their own previously
    // exposed range; a restarted host may return a lower clock/sequence.
    const bool reset = cursor > seq_;
    const auto since = newMember || reset ? 0 : std::min(cursor, member->deliveredThrough);
    for (auto it = queue_.begin(); it != queue_.end();) {
        if (it->recipient == identity && it->seq <= since) {
            queueSize_ -= it->size;
            it = queue_.erase(it);
        } else {
            ++it;
        }
    }
    if (newMember) member = members_.insert(identity, Member{key, name, now, -100000, -100000, 0, false, {}});
    member->name = name.trimmed();
    member->seen = now;
    member->fileChunks = body.value("fileChunks").toBool();
    member->photo = photo;
    member->appVersion = DeviceVersion::validated(body.value("appVersion"));
    if (ownsRoom && owners_.size() < 32) owners_.insert(identity);
    const auto admin = administer(body.value("roomAdmin"), identity, key, ownsRoom, now);
    // Removing another participant may detach QHash storage.
    member = members_.find(identity);


    QJsonArray accepted, rejected, pending, peers;
    for (auto &item : out) {
        const auto id = item.value("id").toString();
        const auto recipient = item.take("to").toString();
        const auto dedup = identity + id;
        const auto prior = recent_.constFind(dedup);
        if (prior != recent_.cend()) {
            (prior->recipient == recipient ? accepted : rejected).append(id);
            continue;
        }
        const auto to = members_.constFind(recipient);
        const bool part = item.value("kind").toString() == QLatin1String("file-part");
        const bool voiceRoom = item.value("kind").toString() == QLatin1String("room-voice");
        const bool fileRoom = item.value("kind").toString() == QLatin1String("room-file");
        if ((to == members_.cend() && (recipient != QLatin1String("@room") || !chat.toBool()))
            || (part && !to->fileChunks) || (voiceRoom && !voiceNotes_) || (fileRoom && !roomFiles.toBool())) {
            rejected.append(id);
            continue;
        }
        // Keep a single ordered large upload per receiving device. Until the
        // final part is stored, competing uploads wait instead of forcing the
        // recipient to assemble many 50 MB payloads at the same time.
        const auto stream = files_.constFind(recipient);
        qint64 partIndex = -1;
        FileTransfer next{};
        if (part) {
            partIndex = item.value("index").toInteger();
            next = {identity, item.value("transfer").toString(), item.value("name").toString(),
                    item.value("bytes").toInteger(), partIndex + 1, now};
            if (stream != files_.cend()
                && (stream->sender != next.sender || stream->transfer != next.transfer
                    || stream->name != next.name || stream->bytes != next.bytes))
                continue;
            const auto expected = stream == files_.cend() ? 0 : stream->nextIndex;
            if (partIndex != expected) {
                rejected.append(id);
                continue;
            }
        }
        const auto size = item.value("data").toString().size() + 8192;
        if (recipient == QLatin1String("@room") && std::count_if(queue_.cbegin(), queue_.cend(),
            [&](const Message &m) { return m.recipient == recipient; }) >= 40) {
            const auto oldest = std::find_if(queue_.begin(), queue_.end(),
                [&](const Message &m) { return m.recipient == recipient; });
            queueSize_ -= oldest->size;
            queue_.erase(oldest);
        }
        if (queue_.size() >= 256 || recent_.size() >= 1536 || queueSize_ + size > queueLimit
            || std::count_if(queue_.cbegin(), queue_.cend(), [&](const Message &m) { return m.recipient == recipient; }) >= 40)
            continue;
        if (part) {
            if (next.nextIndex == item.value("total").toInteger()) files_.remove(recipient);
            else files_.insert(recipient, next);
        }
        item.insert("seq", ++seq_);
        messageActivity_.remember(item, recipient, now);
        queue_.append({std::move(item), now, seq_, size, recipient});
        queueSize_ += size;
        recent_.insert(dedup, {now, recipient});
        accepted.append(id);
    }
    qint64 through = seq_;
    qint64 last = since;
    qsizetype size = 0;
    for (const auto &message : std::as_const(queue_)) {
        const bool roomMessage = message.recipient == QLatin1String("@room") && chat.toBool()
            && message.value.value(QStringLiteral("from")).toString() != identity
            && (message.value.value("kind").toString() != QLatin1String("room-file") || roomFiles.toBool());
        if ((message.recipient != identity && !roomMessage) || message.seq <= since) continue;
        if (size + message.size > bodyLimit - 384 * 1024 || pending.size() >= 24) {
            through = last;
            break;
        }
        size += message.size;
        last = message.seq;
        pending.append(message.value);
        messageActivity_.offered(message.value, identity);
    }
    member->deliveredThrough = std::max(member->deliveredThrough, through);
    for (auto it = members_.cbegin(); it != members_.cend(); ++it) {
        if (it.key() == identity) continue;
        QJsonObject entry{{"id", it.key()}, {"name", it->name}, {"online", now - it->seen < presenceTtl},
            {"fileChunks", it->fileChunks}, {"photo", it->photo}, {"lastSeenAgoMs", qMax<qint64>(0, now - it->seen)}};
        if (!it->appVersion.isEmpty()) entry.insert("appVersion", it->appVersion);
        if (equalHash(moderators_.value(it.key()), it->keyHash)) entry.insert("roomModerator", true);
        if (owners_.contains(it.key())) entry.insert("roomCreator", true);

        peers.append(entry);
    }
    const int ci = callFor(identity);
    const bool inbound = ci >= 0 && !calls_.at(ci).active && calls_.at(ci).caller != identity;
    const QJsonObject voiceInfo{{"incoming", inbound ? calls_.at(ci).offerId : QString{}},
        {"peerName", inbound ? members_.value(calls_.at(ci).caller).name : QString{}},
        {"groupActive", groupCall() >= 0}};
    QJsonObject result{{"peers", peers}, {"messages", pending}, {"cursor", through},
        {"cursorReset", reset}, {"accepted", accepted}, {"rejected", rejected}, {"voice", voiceInfo},
        {"roomChat", true}, {"roomFiles", true}, {"roomOwner", ownsRoom}, {"roomTitle", title_}, {"roomDescription", description_},
        {"roomVoiceNotes", voiceNotes_}, {"roomGroupCalls", groupCalls_}};
    result.insert("roomAdministration", true);
    result.insert("roomMessageMutation", true);
    QJsonArray edits;
    for (const auto &edit : std::as_const(roomEdits_)) {
        const auto author = edit.data.value("sender").toString();
        const bool group = edit.recipient == "@room";
        if (!(group && chat.toBool()) && identity != author && identity != edit.recipient) continue;
        auto update = edit.data;
        update.insert("room", group);
        update.insert("peer", group ? QString{} : (identity == author ? edit.recipient : author));
        edits.append(update);
    }
    result.insert("roomEdits", edits);

    result.insert("roomModerator", equalHash(moderators_.value(identity), key));
    result.insert("roomAdminResult", admin);
    QJsonArray ownerInvites, pins;
    if (ownsRoom) for (const auto &invite : std::as_const(invites_))
        ownerInvites.append(QJsonObject{{"id", invite.id}, {"remaining", (invite.expires - now) / 1000},
            {"once", invite.once}, {"used", invite.used}});
    for (const auto &pin : std::as_const(roomPins_)) pins.append(pin);
    result.insert("roomPins", pins);
    result.insert("managedInvites", ownerInvites);
    const auto activity = messageActivity_.sync(body, identity, member->name, chat.toBool());
    for (auto it = activity.constBegin(); it != activity.constEnd(); ++it) result.insert(it.key(), it.value());
    return {200, result};
}

bool DeviceProtocol::online(const QString &identity, qint64 now) const {
    const auto it = members_.constFind(identity);
    return it != members_.cend() && now - it->seen < presenceTtl;
}

void DeviceProtocol::clearParticipant(Call &call, const QString &identity) {
    if (call.mode == QLatin1String("direct")) {
        call.participants.clear();
        call.audio.clear();
    } else {
        call.participants.remove(identity);
        call.audio.remove(identity);
        for (auto &senderStreams : call.audio) senderStreams.remove(identity);
    }
}

void DeviceProtocol::trim(qint64 now) {
    messageActivity_.trim(now, messageTtl);
    for (auto it = members_.begin(); it != members_.end();)
        it = now - it->seen >= memberTtl ? members_.erase(it) : std::next(it);
    for (auto it = recent_.begin(); it != recent_.end();)
        it = now - it->time >= messageTtl ? recent_.erase(it) : std::next(it);
    for (auto it = files_.begin(); it != files_.end();)
        it = now - it->touched >= filePartTtl || !members_.contains(it.key()) || !members_.contains(it->sender)
            ? files_.erase(it) : std::next(it);
    for (auto it = queue_.begin(); it != queue_.end();) {
        if (now - it->time >= messageTtl) {
            queueSize_ -= it->size;
            it = queue_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = calls_.begin(); it != calls_.end();) {
        auto &call = *it;
        if (!call.active) {
            if (now - call.created >= offerTtl || !online(call.caller, now)
                || now - call.participants.value(call.caller) >= activeCallTtl)
                clearParticipant(call, call.caller);
        } else {
            const auto people = call.participants.keys();
            for (const auto &person : people)
                if (!online(person, now) || now - call.participants.value(person) >= activeCallTtl)
                    clearParticipant(call, person);
            for (auto &streams : call.audio) {
                for (auto stream = streams.begin(); stream != streams.end();) {
                    while (!stream->isEmpty() && now - stream->first().time >= frameTtl) stream->removeFirst();
                    stream = stream->isEmpty() ? streams.erase(stream) : std::next(stream);
                }
            }
        }
        it = call.participants.isEmpty() ? calls_.erase(it) : std::next(it);
    }
}

int DeviceProtocol::callFor(const QString &identity) const {
    for (qsizetype i = 0; i < calls_.size(); ++i)
        if (calls_.at(i).participants.contains(identity)) return static_cast<int>(i);
    return -1;
}

int DeviceProtocol::groupCall() const {
    for (qsizetype i = 0; i < calls_.size(); ++i)
        if (calls_.at(i).mode == QLatin1String("group")) return static_cast<int>(i);
    return -1;
}

QByteArray DeviceProtocol::exchangePcm(Call &call, const QString &identity, const QByteArray &pcm, qint64 now) {
    QList<QByteArray> tracks;
    qsizetype samples = 0;
    for (auto it = call.participants.cbegin(); it != call.participants.cend(); ++it) {
        if (it.key() == identity) continue;
        if (!pcm.isEmpty()) {
            auto &stream = call.audio[it.key()][identity];
            if (stream.size() >= 2) stream.removeFirst();
            stream.append({pcm, now});
        }
        auto &incoming = call.audio[identity][it.key()];
        if (!incoming.isEmpty()) {
            auto frame = incoming.takeFirst();
            samples = std::max(samples, frame.pcm.size() / 2);
            tracks.append(std::move(frame.pcm));
        }
    }
    if (tracks.isEmpty()) return {};
    if (tracks.size() == 1) return tracks.takeFirst();
    QByteArray mixed(samples * 2, Qt::Uninitialized);
    for (qsizetype i = 0; i < samples * 2; i += 2) {
        int value = 0;
        for (const auto &track : std::as_const(tracks))
            if (i < track.size()) value += qFromLittleEndian<qint16>(track.constData() + i);
        qToLittleEndian<qint16>(static_cast<qint16>(std::clamp(value, -32768, 32767)), mixed.data() + i);
    }
    return mixed;
}

DeviceProtocol::Response DeviceProtocol::voice(const QJsonObject &body, const QString &identity,
                                                const QByteArray &key, qint64 now) {
    auto member = members_.find(identity);
    if (member == members_.end() || now - member->seen >= presenceTtl || !equalHash(key, member->keyHash))
        return fail(403, "Join the room before using voice");
    const auto action = body.value("action").toString();
    const auto targetValue = body.value("to");
    const auto audioValue = body.value("pcm");
    if ((!targetValue.isUndefined() && !targetValue.isString()) || (!audioValue.isUndefined() && !audioValue.isString()))
        return fail(400, "Invalid voice request");
    const auto target = targetValue.toString();
    const auto audio = audioValue.toString();
    const bool dial = action == QLatin1String("dial");
    const bool poll = action == QLatin1String("poll");
    if (!(dial || poll || action == QLatin1String("accept") || action == QLatin1String("decline")
            || action == QLatin1String("join-group") || action == QLatin1String("leave"))
        || (dial && (!validId(target) || target == identity)) || (!dial && !target.isEmpty())
        || (!poll && !audio.isEmpty())) return fail(400, "Invalid voice request");
    if (now - member->voicePoll < 55) return fail(429, "Voice requests are too frequent");
    const auto pcm = decode(audio, maxPcm);
    if ((pcm.isEmpty() && !audio.isEmpty()) || pcm.size() % 2) return fail(400, "Invalid voice frame");
    member->voicePoll = now;
    int index = callFor(identity);
    if (dial) {
        if (!online(target, now)) return fail(409, "That person is offline");
        if (index >= 0 || callFor(target) >= 0) return fail(409, "Someone is already in a call");
        if (now - member->dial < 2000) return fail(429, "Wait a moment before calling again");
        member->dial = now;
        calls_.append({QStringLiteral("direct"), identity, QUuid::createUuid().toString(QUuid::WithoutBraces),
                       {{identity, now}, {target, now}}, {}, now, false});
        index = static_cast<int>(calls_.size() - 1);
    } else if (action == QLatin1String("accept") || action == QLatin1String("decline")) {
        if (index < 0 || calls_[index].active || calls_[index].caller == identity)
            return fail(409, "This invitation is no longer available");
        if (action == QLatin1String("accept")) {
            calls_[index].active = true;
            for (auto &lastSeen : calls_[index].participants) lastSeen = now;
        } else {
            calls_.removeAt(index);
            index = -1;
        }
    } else if (action == QLatin1String("join-group")) {
        if (!groupCalls_) return fail(403, "The room creator disabled group calls");
        if (index >= 0 && calls_[index].mode != QLatin1String("group"))
            return fail(409, "Leave the direct call before joining group voice");
        if (index < 0) {
            index = groupCall();
            if (index < 0) {
                calls_.append({QStringLiteral("group"), {}, {}, {}, {}, now, true});
                index = static_cast<int>(calls_.size() - 1);
            }
            if (calls_[index].participants.size() >= 4) return fail(409, "Group voice is full");
            calls_[index].participants.insert(identity, now);
        }
    } else if (action == QLatin1String("leave") && index >= 0) {
        clearParticipant(calls_[index], identity);
        if (calls_[index].participants.isEmpty()) calls_.removeAt(index);
        index = -1;
    }
    QString state = QStringLiteral("idle");
    QString mode, peerName, encoded;
    QJsonArray others;
    if (index >= 0) {
        auto &call = calls_[index];
        call.participants[identity] = now;
        mode = call.mode;
        state = call.active ? QStringLiteral("active")
            : identity == call.caller ? QStringLiteral("outgoing") : QStringLiteral("incoming");
        for (auto it = call.participants.cbegin(); it != call.participants.cend(); ++it) {
            if (it.key() == identity) continue;
            const auto name = members_.value(it.key()).name;
            if (mode == QLatin1String("direct")) peerName = name;
            others.append(QJsonObject{{"id", it.key()}, {"name", name}});
        }
        if (call.active) encoded = QString::fromLatin1(exchangePcm(call, identity, pcm, now).toBase64());
    }
    return {200, {{"state", state}, {"mode", mode}, {"peerName", peerName}, {"participants", others},
        {"groupActive", groupCall() >= 0}, {"pcm", encoded}}};
}
