// Included by relayclient.cpp: transport activity has its own queue, separate
// from the ordinary outbox and the relay's message-delivery cursor.
namespace {
constexpr int kActivityBatch = 32;
constexpr int kActivityPending = 128;
constexpr int kActivityRecentSeen = 512;
bool activityEmoji(const QString &value) {
    static const QStringList emoji{QStringLiteral("👍"), QStringLiteral("❤️"), QStringLiteral("😂"),
        QStringLiteral("😮"), QStringLiteral("😢"), QStringLiteral("🎉"), QStringLiteral("🔥"),
        QStringLiteral("👎")};
    return emoji.contains(value);
}

QString activityAuthor(const QVariantMap &row, const QString &localId, bool room) {
    if (row.value("outgoing").toBool()) return localId;
    return row.value(room ? "activityAuthor" : "peerId").toString();
}
}

QJsonObject RelayClient::activityTarget(const QString &messageId, bool roomWide) const {
    if (!isId(messageId)) return {};
    const auto peer = peers_.constFind(selected_);
    if (!roomWide && peer == peers_.cend()) return {};
    const auto &rows = roomWide ? roomMessages_ : peer->messages;
    for (auto it = rows.crbegin(); it != rows.crend(); ++it) {
        const auto row = it->toMap();
        if (row.value("messageId").toString() != messageId) continue;
        const auto author = activityAuthor(row, id_, roomWide);
        if (!isId(author)) return {};
        return {{"id", messageId}, {"author", author}, {"room", roomWide}};
    }
    return {};
}

bool RelayClient::markMessageSeen(const QString &messageId, bool roomWide) {
    if (!messageActivitySupported_ || activityPending_.size() >= kActivityPending) return false;
    auto target = activityTarget(messageId, roomWide);
    if (target.isEmpty() || target.value("author") == id_) return false;
    const auto marker = target.value("author").toString() + messageId;
    if (activitySeen_.contains(marker)) return true;
    if (activitySeen_.size() >= kActivityRecentSeen) activitySeen_.clear();
    activitySeen_.insert(marker);
    target.insert("seen", true);
    activityPending_.append(target);
    refresh();
    return true;
}

bool RelayClient::setMessageReaction(const QString &messageId, const QString &emoji, bool roomWide) {
    if (!messageActivitySupported_ || (!emoji.isEmpty() && !activityEmoji(emoji))
        || activityPending_.size() >= kActivityPending) return false;
    auto target = activityTarget(messageId, roomWide);
    if (target.isEmpty()) return false;
    target.insert("emoji", emoji);
    activityPending_.append(target);
    refresh();
    return true;
}

void RelayClient::attachMessageActivity(QJsonObject &content) {
    content.insert("messageActivitySupported", true);
    activityInFlight_ = std::min(int(activityPending_.size()), kActivityBatch);
    if (!messageActivitySupported_) {
        activityInFlight_ = 0;
        return;
    }
    QJsonArray watches, ops;
    for (int i = 0; i < activityInFlight_; ++i) ops.append(activityPending_.at(i));
    if (!ops.isEmpty()) content.insert("activityOps", ops);
    auto watch = [&](const QVariantList &rows, bool roomWide, int maximum) {
        QJsonArray targets;
        for (auto it = rows.crbegin(); it != rows.crend(); ++it) {
            const auto row = it->toMap();
            const auto id = row.value("messageId").toString();
            const auto author = activityAuthor(row, id_, roomWide);
            if (!isId(id) || !isId(author)) continue;
            targets.append(QJsonObject{{"id", id}, {"author", author}, {"room", roomWide},
                {"revision", row.value("_activityRevision").toLongLong()}});
        }
        // Keep the newest messages live, and rotate a bounded slice of older
        // displayed history so it can also get activity while still retained.
        maximum = std::min(maximum, int(targets.size()));
        const int permanent = targets.size() > maximum && maximum >= 6 ? maximum * 3 / 4 : maximum;
        for (int i = 0; i < permanent; ++i) watches.append(targets.at(i));
        const int rotate = maximum - permanent;
        for (int i = 0; i < rotate; ++i) {
            const auto offset = ((activityRound_ % (targets.size() - permanent)) * rotate + i)
                % (targets.size() - permanent);
            watches.append(targets.at(permanent + offset));
        }
    };
    const auto peer = peers_.constFind(selected_);
    if (roomChatSupported_) watch(roomMessages_, true, peer == peers_.cend() ? kActivityBatch : kActivityBatch / 2);
    if (peer != peers_.cend()) watch(peer->messages, false, kActivityBatch - int(watches.size()));
    ++activityRound_;
    if (!watches.isEmpty()) content.insert("activityWatch", watches);
}

void RelayClient::applyMessageActivity(const QJsonObject &response) {
    const bool supported = response.value("messageActivitySupported").toBool();
    if (supported != messageActivitySupported_) {
        messageActivitySupported_ = supported;
        emit messageActivitySupportedChanged();
    }
    if (!supported) {
        activityPending_.clear();
        activityInFlight_ = 0;
        activityRound_ = 0;
        activitySeen_.clear();
        return;
    }
    if (activityInFlight_ > 0) activityPending_.remove(0, std::min(activityInFlight_, int(activityPending_.size())));
    activityInFlight_ = 0;
    const auto updates = response.value("messageActivity").toArray();
    if (updates.size() > kActivityBatch) return;
    bool changedRoom = false;
    QSet<QString> changedPeers;
    for (const auto &entry : updates) {
        const auto event = entry.toObject();
        const auto mid = event.value("id").toString(), author = event.value("author").toString();
        const bool roomWide = event.value("room").toBool();
        const auto peerId = event.value("peer").toString();
        const auto revision = parseCursor(event.value("revision"));
        if (!isId(mid) || !isId(author) || revision <= 0 || !event.value("room").isBool()
            || !event.value("seenBy").isArray() || !event.value("reactions").isArray()) continue;
        QVariantList *rows = nullptr;
        if (roomWide) rows = &roomMessages_;
        else if (isId(peerId)) {
            auto peer = peers_.find(peerId);
            if (peer != peers_.end()) rows = &peer->messages;
        }
        if (!rows) continue;
        const auto seenWire = event.value("seenBy").toArray(), reactWire = event.value("reactions").toArray();
        if (seenWire.size() > kMaxPeers || reactWire.size() > kMaxPeers) continue;
        QVariantList seen, reactions;
        QSet<QString> seenIds, reactingIds;
        for (const auto &person : seenWire) {
            const auto item = person.toObject();
            const auto uid = item.value("id").toString();
            if (!isId(uid) || uid == author || seenIds.contains(uid)) continue;
            seenIds.insert(uid);
            seen.append(QVariantMap{{"id", uid}, {"name", cleanSender(item.value("name").toString())}});
        }
        QMap<QString, QVariantList> grouped;
        for (const auto &person : reactWire) {
            const auto item = person.toObject();
            const auto uid = item.value("id").toString(), emoji = item.value("emoji").toString();
            if (!isId(uid) || !activityEmoji(emoji) || reactingIds.contains(uid)) continue;
            reactingIds.insert(uid);
            grouped[emoji].append(QVariantMap{{"id", uid}, {"name", cleanSender(item.value("name").toString())}});
        }
        for (auto it = grouped.cbegin(); it != grouped.cend(); ++it) {
            bool me = false;
            QStringList names;
            for (const auto &person : it.value()) {
                const auto actor = person.toMap();
                names.append(actor.value("name").toString());
                me = me || actor.value("id").toString() == id_;
            }
            reactions.append(QVariantMap{{"emoji", it.key()}, {"count", names.size()},
                {"names", names}, {"people", it.value()}, {"reactedByMe", me}});
        }
        for (auto &value : *rows) {
            auto row = value.toMap();
            if (row.value("messageId").toString() != mid || activityAuthor(row, id_, roomWide) != author
                || revision == row.value("_activityRevision").toLongLong()) continue;
            row["_activityRevision"] = revision;
            row["seenBy"] = seen;
            row["seenCount"] = seen.size();
            row["reactions"] = reactions;
            value = row;
            if (roomWide) changedRoom = true;
            else changedPeers.insert(peerId);
            break;
        }
    }
    if (changedRoom) {
        history_.save(QStringLiteral("@room"), room_, roomMessages_);
        emit roomMessagesChanged();
    }
    for (const auto &peer : std::as_const(changedPeers)) {
        const auto it = peers_.constFind(peer);
        if (it != peers_.cend()) history_.save(peer, it->name, it->messages);
    }
    if (changedPeers.contains(selected_)) emit messagesChanged();
}
