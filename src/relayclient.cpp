#include "conversationoverview.h"
#include <QScopeGuard>
#include "relayclient.h"
#include "sharedavatar.h"
#include "privatehost.h"
#include "transportsecurity.h"
#include "attachmentpayload.h"
#include "localtransfers.h"
#include <QCryptographicHash>

#include "deviceversion.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkRequest>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QSettings>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr int kPollMs = 950;
constexpr int kIdlePollMs = 1800;
constexpr int kMinimumPollMs = 725; // both relays enforce a 600ms request floor
constexpr int kRetryBaseMs = 2200;
constexpr int kMaxBackoffMs = 30000;
constexpr qint64 kMaxJsonBytes = 8 * 1024 * 1024;
constexpr qsizetype kMaxBase64Chars = NearlineAttachment::maxEncoded;
constexpr qsizetype kMaxRetainedMediaChars = kMaxBase64Chars;
constexpr qsizetype kMaxPeers = 48;
constexpr qsizetype kMaxRowsPerPeer = 80;
constexpr qsizetype kMaxOutbox = 12; // Attachments and other non-text payloads only.
bool isOutgoingText(const QJsonObject &item) {
    const auto kind = item.value("kind").toString();
    return kind == QStringLiteral("text") || kind == QStringLiteral("room-text");
}
qsizetype nonTextQueued(const QList<QJsonObject> &items) {
    return std::count_if(items.cbegin(), items.cend(), [](const auto &item) { return !isOutgoingText(item); });
}
bool settledRelayRow(const QVariant &entry) {
    const auto row = entry.toMap();
    return !row.value("_relayQueued").toBool() && (!row.value("outgoing").toBool() ||
        (row.value("delivery") != QStringLiteral("queued") && row.value("delivery") != QStringLiteral("sending")));
}
void trimRelayRows(QVariantList &rows, qsizetype keep) {
    auto omit = qsizetype(std::count_if(rows.cbegin(), rows.cend(), settledRelayRow)) - keep;
    for (qsizetype i = 0; omit > 0 && i < rows.size();) {
        if (settledRelayRow(rows.at(i))) { rows.removeAt(i); --omit; }
        else ++i;
    }
}
constexpr qint64 kMaxCursor = 9007199254740991LL;

QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
bool isId(const QString &value) {
    return value.size() == 36 && !QUuid(value).isNull()
        && QUuid(value).toString(QUuid::WithoutBraces) == value;
}

QString cleanLabel(const QString &value, int maxLength) {
    QString clean;
    for (const QChar ch : value.simplified().left(maxLength)) {
        const auto cat = ch.category();
        if (cat == QChar::Other_Control || cat == QChar::Separator_Line || cat == QChar::Separator_Paragraph
            || (cat == QChar::Other_Format && ch.unicode() != 0x200c && ch.unicode() != 0x200d))
            continue;
        clean += ch;
    }
    if (!clean.isEmpty() && clean.back().isHighSurrogate()) clean.chop(1);
    return clean;
}
QString cleanSender(const QString &value) {
    const QString cleaned = cleanLabel(value, 40);
    return cleaned.isEmpty() ? QStringLiteral("Nearby user") : cleaned;
}
bool validText(const QString &text) {
    if (text.trimmed().isEmpty() || text.size() > 2000 || text.toUtf8().size() > 3072) return false;
    for (const QChar ch : text) {
        const auto cat = ch.category();
        if ((cat == QChar::Other_Control && ch != '\n' && ch != '\t')
            || (cat == QChar::Other_Format && ch.unicode() != 0x200c && ch.unicode() != 0x200d))
            return false;
    }
    return true;
}
bool validContent(const QJsonObject &item) {
    const auto kind = item.value("kind").toString();
    if (kind == QLatin1String("text")) return validText(item.value("text").toString());
    const auto name = item.value("name").toString();
    const bool validName = kind == QLatin1String("voice") ? NearlineAttachment::validVoiceName(name)
        : kind == QLatin1String("file") && NearlineAttachment::validName(name);
    return validName && NearlineAttachment::decodedSize(item.value("data").toString(),
        kind == "voice" ? NearlineAttachment::maxVoiceBytes : NearlineAttachment::maxBytes) > 0;
}
int partCount(int bytes) {
    return int((bytes + NearlineAttachment::relayPartBytes - 1) / NearlineAttachment::relayPartBytes);
}
int partBytes(int bytes, int index) {
    return int(std::min<qsizetype>(NearlineAttachment::relayPartBytes,
                                 bytes - index * NearlineAttachment::relayPartBytes));
}
int multipartSize(const QJsonObject &item) {
    return item.value("bytes").toInt();
}
qint64 parseCursor(const QJsonValue &value) {
    if (!value.isDouble()) return -1;
    const auto number = value.toDouble();
    if (!std::isfinite(number) || number < 0 || number > kMaxCursor || std::floor(number) != number)
        return -1;
    return static_cast<qint64>(number);
}
}

RelayClient::RelayClient(QObject *parent) : RelayClient(false, parent) {}
RelayClient::RelayClient(bool allowLoopbackHttp, QObject *parent, bool persistLoopbackHistory)
    : QObject(parent), allowLoopbackHttp_(allowLoopbackHttp),
      persistHistory_(!allowLoopbackHttp || persistLoopbackHistory) {
    poll_.setSingleShot(true);
    deadline_.setSingleShot(true);
    connect(&poll_, &QTimer::timeout, this, &RelayClient::startSync);
    connect(&deadline_, &QTimer::timeout, this, [this] { if (reply_) reply_->abort(); });
}

bool RelayClient::connectToRelay(const QUrl &url, const QString &room, const QString &token,
                                 const QString &name) {
    static const QRegularExpression roomPattern(QStringLiteral("\\A[A-Za-z0-9_-]{1,64}\\z"));
    static const QRegularExpression tokenPattern(QStringLiteral("\\A[A-Za-z0-9_-]{32,128}\\z"));
    const bool secure = url.scheme() == QStringLiteral("https");
    const bool loopback = allowLoopbackHttp_ && url.scheme() == QStringLiteral("http")
        && QHostAddress(url.host()).isLoopback();
    const bool hosted = PrivateHost::address(url, allowLoopbackHttp_);
    const bool pinnedInvite = !NearlineSecurity::inviteFingerprint(token).isEmpty();
    if (PrivateHost::legacyAddress(url) || hosted != pinnedInvite) {
        applyState(endpoint_.isEmpty() ? QStringLiteral("rejected") : state_,
                   tr("This local invite does not include secure host verification. Ask the host for a new invite."));
        return false;
    }
    const QString path = url.path();
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() || url.hasQuery()
        || url.hasFragment() || (!secure && !loopback)
        || !(path.isEmpty() || path == QStringLiteral("/") || path == QStringLiteral("/v1/sync"))
        || !roomPattern.match(room).hasMatch() || !tokenPattern.match(token).hasMatch()) {
        applyState(endpoint_.isEmpty() ? QStringLiteral("rejected") : state_,
                   tr("Use an HTTPS relay or trusted device-host address, a room ID, and a valid invite key."));
        return false;
    }
    QUrl endpoint = url;
    endpoint.setPath(QStringLiteral("/v1/sync"));
    if (endpoint == endpoint_ && room == room_ && token == token_) {
        setDisplayName(name);
        if (state_ == QStringLiteral("rejected")) applyState(QStringLiteral("connecting"));
        refresh();
        return true;
    }
    disconnectRelay();
    network_.clearConnectionCache();
    endpoint_ = endpoint;
    network_.setProxy(deviceHosted() ? QNetworkProxy(QNetworkProxy::NoProxy) : QNetworkProxy());
    room_ = room;
    token_ = token;
    history_ = ChatHistory(!persistHistory_ ? QString() : ChatHistory::scopeFor(
        QStringLiteral("relay-v1"), endpoint_.toString(QUrl::FullyEncoded) + u'\n' + room + u'\n' + token));
    const auto member = history_.memberIdentity();
    id_ = member.first;
    key_ = member.second;
    const auto savedPeers = history_.savedPeers(kMaxPeers);
    for (auto it = savedPeers.cbegin(); it != savedPeers.cend(); ++it) {
        auto &peer = peers_[it.key()];
        peer.name = cleanSender(it.value());
        peer.messages = history_.load(it.key());
        peer.retainedChat = peer.messages.isEmpty();
        peer.discardedIncoming = history_.discardedIncoming(it.key());
        const auto stored = history_.loadContactMetadata(it.key());
        peer.avatarEncoded = stored.value("photo").toString();
        peer.avatar = SharedAvatar::url(SharedAvatar::decode(peer.avatarEncoded));
        peer.appVersion = DeviceVersion::validated(QJsonValue::fromVariant(stored.value("version")));
        peer.lastSeenWallMs = qMax<qint64>(0, stored.value("lastSeen").toLongLong());
    }
    restoreQueuedAttachments();
    roomMessages_ = history_.load(QStringLiteral("@room"));
    discardedRoomMessages_ = history_.discardedIncoming(QStringLiteral("@room"));
    cursor_ = roomDiscardBefore_ = history_.roomDiscardBefore();
    roomOwnerKey_ = history_.roomOwnershipProof();
    if (!roomMessages_.isEmpty()) emit roomMessagesChanged();
    if (!savedPeers.isEmpty()) emit peersChanged();
    setDisplayName(name);
    applyState(QStringLiteral("connecting"));
    startSync();
    return true;
}

bool RelayClient::deviceHosted() const {
    return PrivateHost::address(endpoint_, allowLoopbackHttp_) || (allowLoopbackHttp_
        && endpoint_.scheme() == QStringLiteral("http") && PrivateHost::allowedPort(endpoint_.port())
        && QHostAddress(endpoint_.host()).isLoopback());
}

QUrl RelayClient::voiceEndpoint() const {
    if (state_ != QStringLiteral("online") || endpoint_.isEmpty()) return {};
    auto endpoint = endpoint_;
    endpoint.setPath(QStringLiteral("/v1/voice"));
    return endpoint;
}

QJsonObject RelayClient::voiceCredentials() const {
    if (voiceEndpoint().isEmpty()) return {};
    return {{"room", room_}, {"token", token_}, {"id", id_}, {"key", key_}};
}

void RelayClient::clearUpload() {
    if (upload_.id().isEmpty()) return;
    upload_ = {};
    emit attachmentUploadChanged();
}

void RelayClient::disconnectRelay() {
    clearUpload();
    poll_.stop();
    clearRequest();
    endpoint_.clear();
    room_.clear();
    token_.clear();
    id_.clear();
    key_.clear();
    selected_.clear();
    for (auto it = peers_.begin(); it != peers_.end(); ++it) {
        if (it->online) savePeerMetadata(it.key(), *it, true);
    }
    peers_.clear();
    resetExternalShares();
    outbox_.clear();
    applyMessageActivity({});
    startedOutboxId_.clear();
    droppedOutboxId_.clear();
    roomChatSupported_ = false;
    roomFilesSupported_ = false;
    roomOwner_ = false;
    roomAdministration_ = roomModerator_ = roomMessageMutation_ = false;
    roomAdminRequest_ = {};
    managedInvites_.clear();
    roomPins_.clear();
    emit roomAdministrationChanged();
    roomVoiceNotes_ = false;
    roomGroupCalls_ = true;
    syncStarted_.invalidate();
    roomOwnerKey_.clear();
    roomTitle_.clear();
    roomDescription_.clear();
    roomOptions_ = {};
    sentRoomOptions_ = {};
    roomMessages_.clear();
    discardedRoomMessages_.clear();
    roomDiscardBefore_ = 0;
    emit roomInfoChanged();
    emit roomMessagesChanged();
    incomingFile_ = {};
    outgoingPart_ = 0;
    outgoingPartId_.clear();
    cursor_ = 0;
    unacceptedSyncs_ = 0;
    failures_ = 0;
    incomingCallId_.clear();
    groupPresent_ = false;
    hasVoiceRoster_ = false;
    applyState(QStringLiteral("disconnected"));
    emit peersChanged();
    emit selectedPeerChanged();
    emit messagesChanged();
}

void RelayClient::clearRequest() {
    clearUpload();
    deadline_.stop();
    if (reply_) {
        auto *reply = reply_;
        reply_ = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    response_.clear();
    responseOversize_ = false;
    sentId_.clear();
}

void RelayClient::setDisplayName(const QString &name) {
    const auto cleaned = cleanSender(name);
    if (name_ == cleaned) return;
    name_ = cleaned;
    emit displayNameChanged();
}

QVariantList RelayClient::peers() const {
    auto keys = peers_.keys();
    std::sort(keys.begin(), keys.end(), [&](const QString &left, const QString &right) {
        const auto &a = peers_[left], &b = peers_[right];
        if (a.online != b.online) return a.online > b.online;
        const auto order = QString::localeAwareCompare(a.name, b.name);
        return order ? order < 0 : left < right;
    });
    QVariantList result;
    result.reserve(keys.size());
    for (const auto &id : keys) {
        const auto &peer = peers_[id];
        if (!peer.roomMember && !peer.retainedChat && peer.messages.isEmpty()) continue;
        QVariantMap row{{"id", id}, {"name", peer.name}, {"online", peer.online}, {"photo", peer.avatar},
                        {"externalShares", peer.externalShares},
                        {"roomMember", peer.roomMember}, {"roomModerator", peer.roomModerator}, {"roomCreator", peer.roomCreator},
                        {"lastSeenMs", peer.online ? qint64(0) : peer.lastSeenWallMs}, {"appVersion", peer.appVersion}};
        const auto summary = ConversationOverview::summary(peer.messages);
        for (auto it = summary.cbegin(); it != summary.cend(); ++it) row.insert(it.key(), it.value());
        result.push_back(row);
    }
    return result;
}

int RelayClient::unreadMessageCount() const {
    int unread = ConversationOverview::summary(roomMessages_).value("unread").toInt();
    for (const auto &peer : peers_)
        unread += ConversationOverview::summary(peer.messages).value("unread").toInt();
    return unread;
}

QVariantList RelayClient::messages() const {
    const auto it = peers_.constFind(selected_);
    return it == peers_.cend() ? QVariantList{} : MessageViewFlags::visible(it->messages);
}

QString RelayClient::selectedPeerName() const {
    const auto it = peers_.constFind(selected_);
    return it == peers_.cend() ? QString{} : it->name;
}

QString RelayClient::statusText() const {
    if (!notice_.isEmpty()) return notice_;
    if (state_ == QStringLiteral("offline")) return tr("Host offline. We’ll reconnect automatically when it’s back.");
    if (state_ == QStringLiteral("connecting")) return tr("Connecting to the Internet relay…");
    if (state_ == QStringLiteral("disconnected")) return tr("Internet mode is disconnected.");
    if (state_ == QStringLiteral("retrying")) return tr("Connection interrupted. Retrying automatically…");
    if (state_ == QStringLiteral("rejected")) return tr("The relay rejected the connection.");
    const auto it = peers_.constFind(selected_);
    if (it != peers_.cend())
        return it->online ? tr("Internet chat · Relay online") : tr("This person is offline.");
    return tr("Internet relay connected.");
}

void RelayClient::applyState(const QString &state, const QString &notice) {
    const bool stateChangedNow = state_ != state;
    if (!stateChangedNow && notice_ == notice) return;
    state_ = state;
    notice_ = notice;
    if (stateChangedNow) emit stateChanged();
    emit statusTextChanged();
}
void RelayClient::clearPresence() {
    bool changed = false;
    for (auto it = peers_.begin(); it != peers_.end(); ++it) {
        if (!it->online) continue;
        savePeerMetadata(it.key(), *it, true);
        it->online = false;
        changed = true;
    }
    if (changed) {
        emit peersChanged();
        emit statusTextChanged();
    }
}

void RelayClient::selectPeer(const QString &id) {
    if (id == selected_ || (!id.isEmpty() && !peers_.contains(id))) return;
    selected_ = id;
    if (state_ == QStringLiteral("online")) notice_.clear();
    emit selectedPeerChanged();
    emit messagesChanged();
    emit statusTextChanged();
}

void RelayClient::setRoomOwnerKey(const QString &key) {
    static const QRegularExpression allowed(QStringLiteral(R"(\A[A-Za-z0-9_-]{32,128}\z)"));
    if (!allowed.match(key).hasMatch()) return;
    roomOwnerKey_ = key;
    history_.setRoomOwnershipProof(key);
    expediteSync();
}

bool RelayClient::updateRoomOptions(const QString &title, const QString &description) {
    if (!roomOwner_ || state_ != QStringLiteral("online") || title.size() > 64 || description.size() > 250)
        return false;
    roomOptions_ = {{"title", cleanLabel(title, 64)}, {"description", cleanLabel(description, 250)}};
    expediteSync();
    return true;
}

bool RelayClient::updateRoomOptions(const QString &title, const QString &description,
                                    bool voiceNotes, bool groupCalls) {
    if (!updateRoomOptions(title, description)) return false;
    roomOptions_.insert("voiceNotes", voiceNotes);
    roomOptions_.insert("groupCalls", groupCalls);
    return true;
}

bool RelayClient::sendRoomText(const QString &message) { return sendRoomReply(message, {}); }

bool RelayClient::sendRoomReply(const QString &message, const QString &replyTo) {
    if (!replyTo.isEmpty() && !isId(replyTo)) return false;
    const auto text = message.trimmed();
    if (!roomChatSupported_ || state_ != QStringLiteral("online")) return false;
    if (!validText(text)) {
        applyState(state_, tr("This Room supports plain-text messages up to 2,000 characters and 3 KiB. Your full draft is unchanged."));
        return false;
    }
    QJsonObject row{{"kind", "room-text"}, {"text", text}, {"id", newId()}, {"to", "@room"}};
    if (!replyTo.isEmpty()) row["replyTo"] = replyTo;
    outbox_.push_back(row);
    recordRoomText(row, name_, true);
    expediteSync();
    return true;
}

bool RelayClient::sendRoomFiles(const QVariantList &payloads) {
    constexpr qsizetype batchMaximum = 20 * 1024 * 1024;
    if (!roomChatSupported_ || !roomFilesSupported_ || state_ != QStringLiteral("online")
        || payloads.isEmpty() || payloads.size() > 10 || nonTextQueued(outbox_) + payloads.size() > kMaxOutbox)
        return false;
    qsizetype rawBytes = 0, encodedBytes = 0;
    for (const auto &queued : std::as_const(outbox_)) encodedBytes += queued.value("data").toString().size();
    QList<QJsonObject> batch;
    for (const auto &entry : payloads) {
        const auto payload = entry.toMap();
        const auto name = payload.value("name").toString(), data = payload.value("data").toString();
        if (payload.value("kind").toString() != QLatin1String("file") || !NearlineAttachment::validName(name))
            return false;
        const auto size = NearlineAttachment::decodedSize(data, NearlineAttachment::relayInlineBytes);
        if (!size) return false;
        rawBytes += size;
        encodedBytes += data.size();
        if (rawBytes > batchMaximum || encodedBytes > kMaxBase64Chars) return false;
        batch.push_back({{"kind", "room-file"}, {"name", name}, {"data", data}, {"id", newId()}, {"to", "@room"}});
    }
    outbox_.append(batch);
    for (const auto &file : std::as_const(batch)) recordRoomText(file, name_, true);
    expediteSync();
    return true;
}

bool RelayClient::sendRoomPayload(const QVariantMap &payload) {
    if (!roomChatSupported_ || !roomVoiceNotes_ || state_ != QStringLiteral("online")
        || payload.value("kind").toString() != QLatin1String("voice") || nonTextQueued(outbox_) >= kMaxOutbox)
        return false;
    const auto name = payload.value("name").toString(), data = payload.value("data").toString();
    if (!NearlineAttachment::validVoiceName(name)
        || data.size() > NearlineAttachment::maxEncodedFor(NearlineAttachment::relayInlineBytes)
        || NearlineAttachment::decodedSize(data) <= 0
        || NearlineAttachment::decodedSize(data) > NearlineAttachment::relayInlineBytes) return false;
    qsizetype size = data.size();
    for (const auto &pending : outbox_) size += pending.value("data").toString().size();
    if (size > kMaxBase64Chars) return false;
    const QJsonObject row{{"kind", "room-voice"}, {"name", name}, {"data", data}, {"id", newId()}, {"to", "@room"}};
    outbox_.push_back(row);
    recordRoomText(row, name_, true);
    expediteSync();
    return true;
}

void RelayClient::recordRoomText(const QJsonObject &message, const QString &name, bool outgoing) {
    const auto id = message.value("id").toString();
    if (!outgoing && discardedRoomMessages_.contains(id)) return;
    for (const auto &entry : std::as_const(roomMessages_))
        if (entry.toMap().value("messageId").toString() == id) return;
    trimRelayRows(roomMessages_, 159);
    const auto kind = message.value("kind").toString();
    const bool voice = kind == QLatin1String("room-voice");
    const bool file = kind == QLatin1String("room-file");
    const auto fileName = message.value("name").toString();
    QVariantMap row{{"text", (voice || file) ? fileName : message.value("text").toString()}, {"outgoing", outgoing},
        {"messageId", id}, {"peerId", "@room"}, {"kind", voice ? QStringLiteral("voice") : file ? QStringLiteral("file") : QStringLiteral("room-text")},
        {"senderName", name}, {"activityAuthor", outgoing ? id_ : message.value("from").toString()},
        {"delivery", outgoing ? (isOutgoingText(message) ? QStringLiteral("queued") : QStringLiteral("sending")) : QString()},
        {"time", QDateTime::currentDateTime().toString("HH:mm")}, {"receivedAt", QDateTime::currentMSecsSinceEpoch()}};
    if (!outgoing) row["homeUnread"] = true;
    if (outgoing) row["canCancel"] = true;
    const auto quote = message.value("replyTo").toString();
    if (!voice && !file && isId(quote) && quote != id) row["replyTo"] = quote;
    if (voice || file) {
        row["name"] = fileName;
        row["data"] = message.value("data").toString();
        history_.archive(QStringLiteral("@room"), row);
    }
    roomMessages_.push_back(std::move(row));
    trimHistories();
    history_.save(QStringLiteral("@room"), room_, roomMessages_);
    auto stored = roomMessages_.last().toMap();
    stored.remove("_newArchive");
    roomMessages_.last() = stored;
    emit roomMessagesChanged();
    if (!outgoing) emit incomingRoomMessage(name,
        voice ? QStringLiteral("voice") : file ? QStringLiteral("file") : QStringLiteral("text"),
        voice || file ? QString() : message.value("text").toString());
}

bool RelayClient::send(const QString &message) { return sendReply(message, {}); }

bool RelayClient::sendReply(const QString &message, const QString &replyTo) {
    if (!replyTo.isEmpty() && !isId(replyTo)) return false;
    QJsonObject row{{"kind", "text"}, {"text", message.trimmed()}};
    if (!replyTo.isEmpty()) row["replyTo"] = replyTo;
    return enqueue(row);
}
bool RelayClient::sendPayload(const QVariantMap &payload) {
    const QString kind = payload.value("kind").toString();
    if (kind != QLatin1String("file") && kind != QLatin1String("voice")) return false;
    return enqueue(QJsonObject{{"kind", kind},
                               {"name", payload.value("name").toString()},
                               {"data", payload.value("data").toString()}});
}
bool RelayClient::enqueue(QJsonObject message, const QString &recipient) {
    const auto target = recipient.isEmpty() ? selected_ : recipient;
    const auto peer = peers_.constFind(target);
    const bool text = message.value("kind").toString() == QLatin1String("text");
    const bool durableAttachment = !text && recipient.isEmpty();
    // A validated room stays routable even if one peer's presence heartbeat is stale.
    // The relay still checks recipient membership and rejects unknown device identities.
    if (peer == peers_.cend() || endpoint_.isEmpty() || state_ == QStringLiteral("rejected")
        || (!durableAttachment && (state_ != QStringLiteral("online") || (!text && !peer->online)))) {
        if (state_ == QStringLiteral("online")) applyState(state_, tr("Choose a room member before sending."));
        return false;
    }
    if (!validContent(message)) {
        applyState(state_, text
            ? tr("This Room supports plain-text messages up to 2,000 characters and 3 KiB. Your full draft is unchanged.")
            : tr("Choose a supported message, a file up to 50 MB, or a voice note up to 5 MiB."));
        return false;
    }
    const auto data = message.value("data").toString();
    if (message.value("kind").toString() == "file"
        && data.size() >= NearlineAttachment::maxEncodedFor(NearlineAttachment::relayInlineBytes)) {
        const auto size = NearlineAttachment::decodedSize(data);
        if (size > NearlineAttachment::relayInlineBytes) {
            if (peer->online && !peer->fileChunks) {
                applyState(state_, tr("Files larger than 5 MiB need an updated relay and recipient app."));
                return false;
            }
            message.insert("bytes", int(size));
        }
    }
    qsizetype size = data.size();
    for (const auto &pending : outbox_) size += pending.value("data").toString().size();
    if (!text && (nonTextQueued(outbox_) >= kMaxOutbox || size > kMaxBase64Chars)) {
        applyState(state_, tr("The send queue is full. Wait for the relay to catch up."));
        return false;
    }
    message.insert("id", newId());
    message.insert("to", target);
    if (durableAttachment) message["_relayQueued"] = true;
    outbox_.push_back(message);
    if (!record(target, message, true)) {
        outbox_.removeLast();
        applyState(state_, tr("Could not save this attachment in the local outbox."));
        return false;
    }
    trimHistories();
    expediteSync();
    applyState(state_);
    return true;
}

int RelayClient::regularPollMs() const { return interactive_ ? kPollMs : kIdlePollMs; }

void RelayClient::setInteractive(bool interactive) {
    if (interactive_ == interactive) return;
    interactive_ = interactive;
    if (interactive_) expediteSync();
}

void RelayClient::expediteSync() {
    if (reply_ || endpoint_.isEmpty() || state_ == QStringLiteral("rejected")
        || state_ == QStringLiteral("retrying") || state_ == QStringLiteral("offline")) return;
    const int delay = syncStarted_.isValid()
        ? static_cast<int>(qBound(qint64(0), kMinimumPollMs - syncStarted_.elapsed(), qint64(kMinimumPollMs))) : 0;
    if (!poll_.isActive() || poll_.remainingTime() > delay) poll_.start(delay);
}

void RelayClient::refresh() {
    if (endpoint_.isEmpty()) return;
    if (state_ == QStringLiteral("rejected")) {
        applyState(QStringLiteral("connecting"));
    }
    if (reply_) return;
    // A user-triggered refresh cannot produce request bursts or defeat backoff.
    if (!poll_.isActive()) poll_.start(regularPollMs());
}

void RelayClient::savePeerMetadata(const QString &id, Peer &peer, bool force) {
    if (!persistHistory_ || (peer.messages.isEmpty() && !peer.retainedChat)) return;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    if (!force && peer.contactSavedWallMs && now - peer.contactSavedWallMs < 30'000) return;
    history_.saveContactMetadata(id, {{"lastSeen", peer.lastSeenWallMs}, {"version", peer.appVersion},
        {"photo", peer.avatarEncoded}});
    peer.contactSavedWallMs = now;
}

bool RelayClient::deleteSelectedChat() { return removeSelectedChat(false); }

bool RelayClient::clearSelectedChat() { return removeSelectedChat(true); }

bool RelayClient::removeSelectedChat(bool keepConversation) {
    const auto peerId = selected_;
    auto it = peers_.find(peerId);
    if (it == peers_.end()) return false;
    auto discarded = keepConversation ? ChatHistory::includeDiscarded(it->discardedIncoming, it->messages) : QStringList{};
    if (persistHistory_ && !(keepConversation
        ? history_.clearContents(peerId, it->name, discarded) : history_.clear(peerId))) return false;
    it->messages.clear();
    it->retainedChat = keepConversation;
    it->discardedIncoming = std::move(discarded);
    if (incomingFile_.sender == peerId) incomingFile_ = {};
    cancelChatOutbox(peerId);
    if (outgoingShare_.peer == peerId) {
        if (outgoingShare_.state == QLatin1String("sending")) {
            finishExternalTransfer(peerId, outgoingShare_.messageId, false);
        } else {
            withdrawExternalShare(peerId);
        }
    }
    if (receivedShares_.remove(peerId)) emit externalSharesChanged();
    if (keepConversation) emit messagesChanged();
    else selectPeer({});
    emit peersChanged();
    return true;
}

void RelayClient::cancelChatOutbox(const QString &recipient) {
    const auto previouslyStarted = startedOutboxId_;
    for (auto item = outbox_.begin(); item != outbox_.end();) {
        if (item->value("to").toString() != recipient) {
            ++item;
        } else if (item->value("id").toString() == previouslyStarted) {
            // A request already handed to the network cannot be recalled.
            // Prevent retries and any remaining chunks of that message.
            droppedOutboxId_ = previouslyStarted;
            ++item;
        } else {
            item = outbox_.erase(item);
        }
    }
}

bool RelayClient::clearRoomChat() {
    if (endpoint_.isEmpty()) return false;
    const auto discarded = ChatHistory::includeDiscarded(discardedRoomMessages_, roomMessages_);
    if (persistHistory_ && !history_.clearContents(QStringLiteral("@room"), room_, discarded, cursor_)) return false;
    roomDiscardBefore_ = cursor_;
    discardedRoomMessages_ = discarded;
    roomMessages_.clear();
    cancelChatOutbox(QStringLiteral("@room"));
    emit roomMessagesChanged();
    return true;
}

bool RelayClient::forgetReceivedFiles(const QString &peerId, const QStringList &ids) {
    if (peerId == QStringLiteral("@room")) {
        if (endpoint_.isEmpty()) return false;
        const bool ok = history_.forgetReceivedFiles(peerId, room_, roomMessages_, ids, persistHistory_);
        emit roomMessagesChanged();
        return ok;
    }
    auto peer = peers_.find(peerId);
    if (peer == peers_.end() || selected_ != peerId) return false;
    const bool ok = history_.forgetReceivedFiles(peerId, peer->name, peer->messages, ids, persistHistory_);
    emit messagesChanged();
    return ok;
}

bool RelayClient::cancelQueuedAttachment(const QString &messageId) {
    return cancelQueuedMessage(messageId);
}

bool RelayClient::cancelQueuedMessage(const QString &messageId) {
    if (messageId.isEmpty() || (messageId == startedOutboxId_ && !sentId_.isEmpty())) return false;
    const auto outgoing = std::find_if(outbox_.begin(), outbox_.end(), [&](const QJsonObject &item) {
        const auto kind = item.value("kind").toString();
        return item.value("id").toString() == messageId
            && (!isOutgoingText(item) || messageId != startedOutboxId_)
            && ((item.value("to").toString() == selected_
                    && (kind == QStringLiteral("file") || kind == QStringLiteral("voice") || kind == QStringLiteral("text")))
                || (item.value("to").toString() == QLatin1String("@room")
                    && (kind == QLatin1String("room-file") || kind == QLatin1String("room-voice") || kind == QLatin1String("room-text"))));
    });
    if (outgoing == outbox_.end()) return false;
    const bool roomFile = outgoing->value("to").toString() == QLatin1String("@room");
    const bool durable = outgoing->value("_relayQueued").toBool();
    const auto peerId = selected_;
    auto peer = peers_.find(peerId);
    if (durable && peer != peers_.end()) {
        auto updated = peer->messages;
        for (auto &entry : updated) {
            auto row = entry.toMap();
            if (!row.value("outgoing").toBool() || row.value("messageId") != messageId) continue;
            row["delivery"] = QStringLiteral("canceled");
            row.remove("canCancel");
            row.remove("_relayQueued");
            row.remove("_queueBytes");
            if (!row.value("archivePath").toString().isEmpty()) row.remove("data");
            entry = row;
            if (persistHistory_ && !history_.save(peerId, peer->name, updated)) return false;
            peer->messages = std::move(updated);
            break;
        }
    }
    if (messageId == startedOutboxId_) {
        startedOutboxId_.clear();
        outgoingPart_ = 0;
        outgoingPartId_.clear();
        unacceptedSyncs_ = 0;
        clearUpload();
    }
    outbox_.erase(outgoing);
    if (durable) {
        emit messagesChanged();
        expediteSync();
        return true;
    }
    if (roomFile) {
        for (auto &entry : roomMessages_) {
            auto row = entry.toMap();
            if (!row.value("outgoing").toBool() || row.value("messageId").toString() != messageId) continue;
            row["delivery"] = QStringLiteral("canceled");
            row.remove("canCancel");
            // Keep the already archived original for the sender's history.
            entry = row;
            history_.save(QStringLiteral("@room"), room_, roomMessages_);
            emit roomMessagesChanged();
            break;
        }
        return true;
    }
    finishExternalTransfer(selected_, messageId, false);
    peer = peers_.find(selected_);
    if (peer == peers_.end()) return true;
    for (auto &entry : peer->messages) {
        auto row = entry.toMap();
        if (!row.value("outgoing").toBool() || row.value("messageId").toString() != messageId) continue;
        row["delivery"] = QStringLiteral("canceled");
        row.remove("canCancel");
        row.remove("_relayQueued");
        row.remove("_queueBytes");
        row.remove("data");
        entry = row;
        history_.save(selected_, peer->name, peer->messages);
        emit messagesChanged();
        break;
    }
    return true;
}

void RelayClient::setPendingCancelable(const QString &peerId, const QString &id, bool cancelable) {
    if (peerId == QLatin1String("@room")) {
        for (auto &entry : roomMessages_) {
            auto row = entry.toMap();
            if (!row.value("outgoing").toBool() || row.value("messageId").toString() != id
                || row.value("canCancel").toBool() == cancelable) continue;
            row["canCancel"] = cancelable;
            if (row.value("kind") == QStringLiteral("room-text"))
                row["delivery"] = cancelable ? QStringLiteral("queued") : QStringLiteral("sending");
            entry = row;
            emit roomMessagesChanged();
            break;
        }
        return;
    }
    auto peer = peers_.find(peerId);
    if (peer == peers_.end()) return;
    for (auto &entry : peer->messages) {
        auto row = entry.toMap();
        if (!row.value("outgoing").toBool() || row.value("messageId").toString() != id
            || row.value("canCancel").toBool() == cancelable) continue;
        row["canCancel"] = cancelable;
        if (row.value("_relayQueued").toBool() || row.value("kind") == QStringLiteral("text"))
            row["delivery"] = cancelable ? QStringLiteral("queued") : QStringLiteral("sending");
        entry = row;
        if (selected_ == peerId) emit messagesChanged();
        break;
    }
}

bool RelayClient::setMessagePinnedHere(const QString &id, bool pinned, bool roomWide) {
    return updateLocalMessageFlag(id, roomWide, false, pinned);
}

bool RelayClient::hideMessageHere(const QString &id, bool roomWide) {
    return updateLocalMessageFlag(id, roomWide, true, false);
}

bool RelayClient::updateLocalMessageFlag(const QString &id, bool roomWide, bool hide, bool pinned) {
    auto peer = peers_.find(selected_);
    if (!isId(id) || (!roomWide && peer == peers_.end())) return false;
    auto &rows = roomWide ? roomMessages_ : peer->messages;
    for (qsizetype i = 0; i < rows.size(); ++i) {
        auto row = rows.at(i).toMap();
        if (row.value("messageId") != id || MessageViewFlags::hidden(row)) continue;
        if (hide) MessageViewFlags::hide(row);
        else row["pinnedLocal"] = pinned;
        auto next = rows;
        next[i] = row;
        if (persistHistory_ && !history_.save(roomWide ? QStringLiteral("@room") : selected_,
                roomWide ? room_ : peer->name, next)) return false;
        rows = std::move(next);
        if (roomWide) emit roomMessagesChanged();
        else { emit messagesChanged(); emit peersChanged(); }
        return true;
    }
    return false;
}

void RelayClient::markHomeRead(const QString &messageId, bool roomWide) {
    const auto peer = peers_.find(selected_);
    if (!isId(messageId) || (!roomWide && peer == peers_.end())) return;
    auto &rows = roomWide ? roomMessages_ : peer->messages;
    for (auto &entry : rows) {
        auto row = entry.toMap();
        if (row.value("messageId") != messageId || row.value("outgoing").toBool()) continue;
        if (!row.remove("homeUnread")) return;
        const auto prev = entry;
        entry = row;
        if (persistHistory_ && !history_.save(roomWide ? QStringLiteral("@room") : selected_, roomWide ? room_ : peer->name, rows)) {
            entry = prev;
            return;
        }
        if (roomWide) emit roomMessagesChanged();
        else emit peersChanged();
        return;
    }
}

bool RelayClient::markChatRead(const QString &peerId) { return markReadRows(peerId, {}, true); }

bool RelayClient::markVisibleRead(const QString &peerId, const QStringList &ids) {
    return markReadRows(peerId, ids, false);
}

bool RelayClient::markReadRows(const QString &peerId, const QStringList &ids, bool all) {
    if (!all && ids.isEmpty()) return true;
    const QSet<QString> selected(ids.cbegin(), ids.cend());
    const bool roomWide = peerId == QStringLiteral("@room");
    auto peer = peers_.find(peerId);
    if (!roomWide && peer == peers_.end()) return false;
    auto &rows = roomWide ? roomMessages_ : peer->messages;
    auto next = rows;
    QList<QJsonObject> receipts;
    bool modified = false;
    for (auto &entry : next) {
        auto row = entry.toMap();
        const auto id = row.value("messageId").toString();
        if (!row.value("homeUnread").toBool() || row.value("outgoing").toBool()
            || (!all && !selected.contains(id))) continue;
        row.remove("homeUnread");
        const auto author = row.value(roomWide ? "activityAuthor" : "peerId").toString();
        if (messageActivitySupported_ && isId(id) && isId(author)
            && !activitySeen_.contains(author + id))
            receipts.append(QJsonObject{{"id", id}, {"author", author}, {"room", roomWide}, {"seen", true}});
        entry = row;
        modified = true;
    }
    if (!modified) return true;
    if (persistHistory_ && !history_.save(peerId, roomWide ? room_ : peer->name, next)) return false;
    rows = std::move(next);
    // Keep this queue finite. Bound growth to the retained timeline on this
    // relay; append after existing operations so prior actions are not lost.
    for (const auto &receipt : receipts) {
        if (activityPending_.size() >= 8192) break;
        activitySeen_.insert(receipt.value("author").toString() + receipt.value("id").toString());
        activityPending_.append(receipt);
    }
    if (!receipts.isEmpty()) refresh();
    if (roomWide) emit roomMessagesChanged();
    else {
        if (selected_ == peerId) emit messagesChanged();
        emit peersChanged();
    }
    return true;
}

void RelayClient::markAllChatsRead() {
    const auto ids = peers_.keys();
    markChatRead(QStringLiteral("@room"));
    for (const auto &id : ids) markChatRead(id);
}

bool RelayClient::record(const QString &peerId, const QJsonObject &message, bool outgoing) {
    auto it = peers_.find(peerId);
    if (it == peers_.end()) return false;
    const auto id = message.value("id").toString();
    if (!outgoing && it->discardedIncoming.contains(id)) return true;
    for (const auto &entry : it->messages) {
        const auto row = entry.toMap();
        if (row.value("messageId").toString() == id && row.value("outgoing").toBool() == outgoing) return true;
    }
    const auto kind = message.value("kind").toString();
    const auto name = message.value("name").toString();
    const auto text = kind == QLatin1String("text") ? message.value("text").toString() : name;
    const bool durable = outgoing && message.value("_relayQueued").toBool();
    QVariantList next = it->messages;
    trimRelayRows(next, kMaxRowsPerPeer - 1);
    QVariantMap row{{"text", text}, {"outgoing", outgoing}, {"peerId", peerId},
                                  {"messageId", id}, {"delivery", outgoing ? ((durable || kind == QStringLiteral("text")) ? "queued" : "sending") : ""},
                                  {"kind", kind}, {"name", name}, {"data", message.value("data").toString()},
                                  {"time", QDateTime::currentDateTime().toString("HH:mm")},
                                  {"receivedAt", QDateTime::currentMSecsSinceEpoch()}};
    if (!outgoing) row["homeUnread"] = true;
    const auto quote = message.value("replyTo").toString();
    if (kind == QLatin1String("text") && isId(quote) && quote != id) row["replyTo"] = quote;
    if (outgoing) row["canCancel"] = true;
    if (durable) {
        row["_relayQueued"] = true;
        row["_queueBytes"] = NearlineAttachment::decodedSize(row.value("data").toString());
    }
    if (!outgoing || durable) history_.archive(peerId, row);
    if (durable && persistHistory_ && row.value("archivePath").toString().isEmpty()) return false;
    next.push_back(row);
    const bool saved = history_.save(peerId, it->name, next);
    if (durable && persistHistory_ && !saved) return false;
    row.remove("_newArchive");
    next.back() = row;
    const bool firstMessage = it->messages.isEmpty();
    it->messages = std::move(next);
    if (firstMessage) savePeerMetadata(peerId, *it, true);
    const auto senderName = it->name;
    emit peersChanged();
    if (selected_ == peerId) emit messagesChanged();
    if (!outgoing) {
        emit incomingMessage(senderName, kind);
        emit incomingMessageDetail(peerId, senderName, kind, text);
    }
    return true;
}

void RelayClient::restoreQueuedAttachments() {
    struct Pending { QString peer; qsizetype index; qint64 time; };
    QList<Pending> pending;
    for (auto peer = peers_.cbegin(); peer != peers_.cend(); ++peer)
        for (qsizetype i = 0; i < peer->messages.size(); ++i) {
            const auto row = peer->messages.at(i).toMap();
            if (row.value("_relayQueued").toBool() && row.value("delivery") == QStringLiteral("queued"))
                pending.push_back({peer.key(), i, row.value("receivedAt").toLongLong()});
        }
    std::stable_sort(pending.begin(), pending.end(), [](const Pending &a, const Pending &b) { return a.time < b.time; });
    qsizetype used = 0;
    for (const auto &entry : std::as_const(pending)) {
        auto &peer = peers_[entry.peer];
        auto row = peer.messages.at(entry.index).toMap();
        const auto kind = row.value("kind").toString();
        const auto data = history_.queuedAttachmentData(row);
        QJsonObject message{{"id", row.value("messageId").toString()}, {"to", entry.peer}, {"kind", kind},
            {"name", row.value("name").toString()}, {"data", data}, {"_relayQueued", true}};
        if (nonTextQueued(outbox_) >= kMaxOutbox || used + data.size() > kMaxBase64Chars || !validContent(message)) {
            row["delivery"] = QStringLiteral("failed");
            row.remove("_relayQueued");
            row.remove("_queueBytes");
            row.remove("canCancel");
            peer.messages[entry.index] = row;
            history_.save(entry.peer, peer.name, peer.messages);
            continue;
        }
        const auto size = row.value("_queueBytes").toInt();
        if (kind == QStringLiteral("file") && size > NearlineAttachment::relayInlineBytes) message["bytes"] = size;
        used += data.size();
        outbox_.push_back(message);
    }
}

qsizetype RelayClient::readyOutboxIndex() const {
    for (qsizetype i = 0; i < outbox_.size(); ++i) {
        // A multipart transfer must finish (or be canceled) before reordering.
        if (i > 0 && !startedOutboxId_.isEmpty()) break;
        const auto &item = outbox_.at(i);
        if (!item.value("_relayQueued").toBool()) return i;
        const auto peer = peers_.constFind(item.value("to").toString());
        if (peer != peers_.cend() && peer->online && state_ == QStringLiteral("online")) return i;
    }
    return -1;
}

void RelayClient::resetSendingAttachment() {
    if (startedOutboxId_.isEmpty() || outbox_.isEmpty() || !outbox_.front().value("_relayQueued").toBool())
        return;
    const auto item = outbox_.front();
    const auto peer = peers_.find(item.value("to").toString());
    if (peer == peers_.end()) return;
    for (auto &entry : peer->messages) {
        auto row = entry.toMap();
        if (row.value("messageId") != startedOutboxId_ || !row.value("outgoing").toBool()) continue;
        row["delivery"] = QStringLiteral("queued");
        row["canCancel"] = true;
        entry = row;
        if (selected_ == peer.key()) emit messagesChanged();
        break;
    }
    if (outgoingPart_ == 0) {
        startedOutboxId_.clear();
        outgoingPartId_.clear();
    }
}

void RelayClient::completeSend(const QString &id, bool accepted) {
    if (outbox_.isEmpty() || outbox_.front().value("id").toString() != id) return;
    const auto peerId = outbox_.front().value("to").toString();
    const auto sent = outbox_.takeFirst();
    startedOutboxId_.clear();
    unacceptedSyncs_ = 0;
    outgoingPart_ = 0;
    outgoingPartId_.clear();
    if (sent.value("kind").toString() == QLatin1String("shared-control")) {
        const auto share = sent.value("share").toString();
        const auto action = sent.value("action").toString();
        if (!accepted && action == QLatin1String("offer") && outgoingShare_.id == share)
            outgoingShare_ = {};
        if (!accepted && action == QLatin1String("request") && receivedShares_.contains(peerId)
            && receivedShares_.value(peerId).id == share)
            receivedShares_[peerId].state = QStringLiteral("unavailable");
        emit externalSharesChanged();
        return;
    }
    finishExternalTransfer(peerId, id, accepted);
    if (peerId == QLatin1String("@room")) {
        for (auto &entry : roomMessages_) {
            auto row = entry.toMap();
            if (row.value("messageId").toString() != id) continue;
            row["delivery"] = accepted ? QStringLiteral("accepted") : QStringLiteral("failed");
            row.remove("canCancel");
            entry = row;
            history_.save(QStringLiteral("@room"), room_, roomMessages_);
            emit roomMessagesChanged();
            break;
        }
        return;
    }
    auto it = peers_.find(peerId);
    if (it == peers_.end()) return;
    for (auto &entry : it->messages) {
        auto row = entry.toMap();
        if (row.value("outgoing").toBool() && row.value("messageId").toString() == id) {
            // HTTP sync only acknowledges acceptance by the relay, not that the peer read it.
            row["delivery"] = accepted ? QStringLiteral("accepted") : QStringLiteral("failed");
            row.remove("canCancel");
            row.remove("_relayQueued");
            row.remove("_queueBytes");
            history_.archive(peerId, row);
            entry = row;
            history_.save(peerId, it->name, it->messages);
            row.remove("_newArchive");
            entry = row;
            if (selected_ == peerId) emit messagesChanged();
            break;
        }
    }
}

void RelayClient::trimHistories() {
    struct MediaRow { QString peer; qsizetype index; qint64 time; qsizetype size; };
    QList<MediaRow> retained;
    qsizetype total = 0;
    for (auto it = peers_.cbegin(); it != peers_.cend(); ++it) {
        for (qsizetype i = 0; i < it->messages.size(); ++i) {
            const auto row = it->messages.at(i).toMap();
            const auto size = row.value("data").toString().size();
            if (size > 0) {
                retained.push_back({it.key(), i, row.value("receivedAt").toLongLong(), size});
                total += size;
            }
        }
    }
    for (qsizetype i = 0; i < roomMessages_.size(); ++i) {
        const auto row = roomMessages_.at(i).toMap();
        const auto size = row.value("data").toString().size();
        if (size > 0) {
            retained.push_back({QStringLiteral("@room"), i, row.value("receivedAt").toLongLong(), size});
            total += size;
        }
    }
    if (total <= kMaxRetainedMediaChars) return;
    std::sort(retained.begin(), retained.end(),
              [](const MediaRow &a, const MediaRow &b) { return a.time < b.time; });
    bool selectedAffected = false, roomAffected = false;
    for (const auto &eviction : retained) {
        if (total <= kMaxRetainedMediaChars) break;
        const bool room = eviction.peer == QLatin1String("@room");
        auto &entry = room ? roomMessages_[eviction.index] : peers_[eviction.peer].messages[eviction.index];
        roomAffected |= room;
        auto row = entry.toMap();
        row["data"] = QString{};
        if (row.value("archivePath").toString().isEmpty())
            row["text"] = tr("%1 (no longer available)").arg(row.value("name").toString());
        entry = row;
        total -= eviction.size;
        selectedAffected |= selected_ == eviction.peer;
    }
    if (selectedAffected) emit messagesChanged();
    if (roomAffected) emit roomMessagesChanged();
}

QJsonObject RelayClient::nextWireItem() const {
    if (outbox_.isEmpty()) return {};
    const auto &item = outbox_.front();
    const int bytes = multipartSize(item);
    if (!bytes) {
        auto wire = item;
        wire.remove(QStringLiteral("_relayQueued"));
        return wire;
    }
    const auto data = item.value("data").toString();
    return {{"id", outgoingPartId_}, {"to", item.value("to")}, {"kind", "file-part"},
        {"name", item.value("name")}, {"transfer", item.value("id")}, {"bytes", bytes},
        {"index", outgoingPart_}, {"total", partCount(bytes)},
        {"data", data.mid(outgoingPart_ * NearlineAttachment::relayPartChars,
                          NearlineAttachment::maxEncodedFor(partBytes(bytes, outgoingPart_)))}};
}

void RelayClient::receiveFilePart(const QString &sender, const QJsonObject &item) {
    const auto transfer = item.value("transfer").toString();
    const auto name = item.value("name").toString();
    const int bytes = multipartSize(item), total = item.value("total").toInt(-1);
    const int index = item.value("index").toInt(-1);
    if (!isId(transfer) || !NearlineAttachment::validName(name) || bytes <= NearlineAttachment::relayInlineBytes
        || bytes > NearlineAttachment::maxBytes || partCount(bytes) != total || index < 0 || index >= total)
        return;
    const auto data = item.value("data").toString();
    if (NearlineAttachment::decodedSize(data, NearlineAttachment::relayPartBytes) != partBytes(bytes, index))
        return;
    auto &file = incomingFile_;
    // Relays serialize streams per recipient. An initial part from a new
    // stream replaces an abandoned incomplete stream after the relay's lease.
    if (index == 0 && file.id != transfer) file = {};
    if (file.age.isValid() && file.age.elapsed() >= 90 * 1000) file = {};
    if (index == 0 && file.id.isEmpty()) {
        file.sender = sender;
        file.id = transfer;
        file.name = name;
        file.bytes = bytes;
        file.total = total;
        file.data.reserve(NearlineAttachment::maxEncodedFor(bytes));
        file.age.start();
    }
    if (file.sender != sender || file.id != transfer || file.name != name || file.bytes != bytes
        || file.total != total || index != file.next) return;
    file.age.restart();
    file.data += data.toLatin1();
    if (++file.next == total) {
        record(sender, QJsonObject{{"id", transfer}, {"kind", "file"}, {"name", name}, {"data", QString::fromLatin1(file.data)}}, false);
        file = {};
    }
}

bool RelayClient::mutateRoomMessage(const QString &id, bool roomWide, const QString &value, bool deleted) {
    if (!roomMessageMutation_ || state_ != "online" || roomAdminBusy() || !isId(id)) return false;
    const auto text = value.trimmed();
    if (!deleted && !validText(text)) return false;
    const auto peer = peers_.constFind(selected_);
    if (!roomWide && peer == peers_.cend()) return false;
    const auto &rows = roomWide ? roomMessages_ : peer->messages;
    for (const auto &entry : rows) {
        const auto row = entry.toMap();
        if (row.value("messageId") != id || !row.value("outgoing").toBool() || MessageViewFlags::hidden(row)) continue;
        const auto delivery = row.value("delivery").toString();
        if (delivery != "sent" && delivery != "accepted" && delivery != "read") return false;
        const auto kind = row.value("kind").toString();
        if (!deleted && kind != "text" && kind != "room-text") return false;
        roomAdminRequest_ = {{"message", id}, {"room", roomWide}, {"text", text}, {"action", deleted ? "delete" : "edit"},
            {"id", QUuid::createUuid().toString(QUuid::WithoutBraces)}};
        emit roomAdministrationChanged();
        expediteSync();
        return true;
    }
    return false;
}

void RelayClient::applyRoomEdits(const QJsonArray &edits) {
    if (edits.size() > 48) return;
    bool directChanged = false, roomChanged = false;
    for (const auto &entry : edits) {
        const auto update = entry.toObject();
        const auto author = update.value("sender").toString(), id = update.value("message").toString();
        const auto peerId = update.value("peer").toString(), text = update.value("text").toString();
        const bool roomWide = update.value("room").toBool();
        const bool deleted = update.value("deleted").toBool();
        const auto revision = parseCursor(update.value("revision"));
        if (!isId(author) || !isId(id) || revision <= 0 || !update.value("deleted").isBool()
            || !update.value("room").isBool() || (!deleted && !validText(text))) continue;
        auto peer = peers_.find(peerId);
        if (!roomWide && (!isId(peerId) || peer == peers_.end() || (author != id_ && author != peerId))) continue;
        auto &rows = roomWide ? roomMessages_ : peer->messages;
        for (qsizetype i = 0; i < rows.size(); ++i) {
            auto row = rows.at(i).toMap();
            const auto rowAuthor = row.value("outgoing").toBool() ? id_
                : row.value(roomWide ? "activityAuthor" : "peerId").toString();
            if (row.value("messageId") != id || rowAuthor != author) continue;
            if (row.value("messageDeleted").toBool() || row.value("_roomEditRevision").toLongLong() >= revision) break;
            if (!deleted && row.value("kind") != "text" && row.value("kind") != "room-text") break;
            if (deleted) MessageViewFlags::tombstone(row);
            else { row["text"] = text; row["messageEdited"] = true; }
            row["_roomEditRevision"] = revision;
            auto next = rows;
            next[i] = row;
            if (persistHistory_ && !history_.save(roomWide ? QStringLiteral("@room") : peerId,
                    roomWide ? room_ : peer->name, next)) break;
            rows = std::move(next);
            roomChanged |= roomWide;
            directChanged |= !roomWide && selected_ == peerId;
            break;
        }
    }
    if (roomChanged) emit roomMessagesChanged();
    if (directChanged) emit messagesChanged();
}

bool RelayClient::roomAdmin(const QString &action, const QVariantMap &fields) {
    if (!roomAdministration_ || state_ != QStringLiteral("online") || roomAdminBusy()) return false;
    const bool ownerOnly = action == "invite" || action == "revoke" || action == "grant" || action == "demote";
    if (ownerOnly ? !roomOwner_ : (!roomOwner_ && !roomModerator_)) return false;
    if (!ownerOnly && action != "kick" && action != "pin" && action != "unpin") return false;
    roomAdminRequest_ = QJsonObject::fromVariantMap(fields);
    roomAdminRequest_.insert("id", QUuid::createUuid().toString(QUuid::WithoutBraces));
    roomAdminRequest_.insert("action", action);
    emit roomAdministrationChanged();
    expediteSync();
    return true;
}

void RelayClient::startSync() {
    if (reply_ || endpoint_.isEmpty() || state_ == QStringLiteral("rejected")) return;
    if (!droppedOutboxId_.isEmpty()) {
        const auto id = std::exchange(droppedOutboxId_, QString{});
        completeSend(id, false);
    }
    poll_.stop();
    syncStarted_.start();
    QJsonArray batch;
    const auto ready = readyOutboxIndex();
    if (ready >= 0) {
        if (ready > 0) outbox_.move(ready, 0);
        if (multipartSize(outbox_.front()) && outgoingPartId_.isEmpty())
            outgoingPartId_ = QUuid::createUuidV5(QUuid(outbox_.front().value("id").toString()),
                                                   QByteArray::number(outgoingPart_))
                                  .toString(QUuid::WithoutBraces);
        const auto item = outbox_.front();
        startedOutboxId_ = item.value("id").toString();
        auto wire = nextWireItem();
        sentId_ = wire.value("id").toString();
        setPendingCancelable(item.value("to").toString(), startedOutboxId_, false);
        batch.append(wire);
    } else {
        sentId_.clear();
    }
    QJsonObject content{{"room", room_}, {"token", token_}, {"id", id_}, {"key", key_},
                             {"name", name_}, {"cursor", cursor_}, {"outbox", batch}, {"fileChunks", true}};
    content.insert("roomChat", true);
    content.insert("roomFiles", true);
    content.insert("externalShares", !deviceHosted());
    if (!roomOwnerKey_.isEmpty()) content.insert("roomOwner", roomOwnerKey_);
    sentRoomOptions_ = roomOptions_;
    if (!sentRoomOptions_.isEmpty()) content.insert("roomOptions", sentRoomOptions_);
    if (!roomAdminRequest_.isEmpty()) content.insert("roomAdmin", roomAdminRequest_);
    content.insert("photo", sharedAvatarEncoded_);
    content.insert("appVersion", QCoreApplication::applicationVersion());
    content.insert("presenceDetails", true);
    attachMessageActivity(content);
    const auto payload = QJsonDocument(content).toJson(QJsonDocument::Compact);
    QNetworkRequest request(endpoint_);
    const bool pinnedHost = PrivateHost::address(endpoint_, allowLoopbackHttp_);
    NearlineSecurity::configureHttps(request, pinnedHost);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Accept", "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);

    responseLimit_ = kMaxJsonBytes;
    response_.clear();
    responseOversize_ = false;
    reply_ = network_.post(request, payload);
    auto *reply = reply_;
    if (pinnedHost) NearlineSecurity::verifyDeviceReply(reply, NearlineSecurity::inviteFingerprint(token_));
    if (!batch.isEmpty()) {
        const auto item = outbox_.front();
        const auto kind = item.value("kind").toString();
        if (kind == "file" || kind == "voice" || kind == "room-voice" || kind == "room-file") {
            const auto multipart = multipartSize(item);
            // The outbox admits canonical base64 only. Do not rescan the entire
            // attachment for each relay chunk merely to calculate progress.
            const auto data = item.value("data").toString();
            const auto total = multipart ? multipart : data.size() < 4 ? 0
                : data.size() / 4 * 3 - (data.back() == '=' ? (data.at(data.size() - 2) == '=' ? 2 : 1) : 0);
            if (total > 0) {
                const qint64 offset = multipart ? static_cast<qint64>(outgoingPart_) * NearlineAttachment::relayPartBytes : 0;
                const qint64 part = multipart ? partBytes(multipart, outgoingPart_) : total;
                const bool changed = upload_.begin(item.value("id").toString(), item.value("to").toString(),
                                                   kind == QLatin1String("room-file") ? QStringLiteral("file") : kind, total);
                const bool advanced = upload_.advance(offset);
                if (changed || advanced) emit attachmentUploadChanged();
                connect(reply, &QNetworkReply::uploadProgress, this, [this, reply, offset, part](qint64 sent, qint64 wire) {
                    if (reply != reply_ || sent < 0 || wire <= 0) return;
                    if (upload_.advance(offset + qMin(sent, wire) * part / wire)) emit attachmentUploadChanged();
                });
            }
        }
    }
    reply->setReadBufferSize(64 * 1024);
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        if (reply != reply_) return;
        const auto remaining = responseLimit_ - response_.size();
        response_.append(reply->read(remaining + 1));
        if (response_.size() > responseLimit_) {
            responseOversize_ = true;
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] { finishSync(reply); });
    deadline_.start(batch.isEmpty() || outgoingPartId_.isEmpty() ? 16000 : 45000);
}

void RelayClient::finishSync(QNetworkReply *reply) {
    if (reply != reply_) return;
    deadline_.stop();
    reply_ = nullptr;
    reply->deleteLater();
    const auto oldSentId = sentId_;
    // Keep an acknowledged multipart offset if this sync succeeds; hide a stale
    // estimate until retry starts after a transient failure.
    const auto attachmentId = upload_.id();
    const auto resetMeter = qScopeGuard([&] {
        if (state_ != QStringLiteral("online") || readyOutboxIndex() < 0) resetSendingAttachment();
        if (attachmentId.isEmpty()) return;
        if (state_ != "online" || readyOutboxIndex() < 0 || outbox_.isEmpty() || outbox_.front().value("id").toString() != attachmentId)
            clearUpload();
    });
    sentId_.clear();
    if (reply->property("nearlineTlsRejected").toBool()) {
        clearPresence();
        applyState(QStringLiteral("rejected"), tr("The room host’s secure identity does not match your invite. Ask the host for a new invite."));
        return;
    }
    const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (!responseOversize_ && reply->bytesAvailable() > 0)
        response_.append(reply->read(responseLimit_ - response_.size() + 1));
    auto data = std::exchange(response_, QByteArray{});
    if (responseOversize_ || data.size() > responseLimit_) {
        retry(tr("Relay response was too large. Retrying automatically…"));
        return;
    }
    if (http >= 300 && http < 400) {
        clearPresence();
        applyState(QStringLiteral("rejected"), tr("The relay redirected the request. Enter its final HTTPS address."));
        return;
    }
    if (http == 403 && !sentRoomOptions_.isEmpty()) {
        // A host restart can revoke creator authority while leaving the invite
        // valid. Retry a read-only sync before treating this as an invalid invite.
        roomOptions_ = {};
        sentRoomOptions_ = {};
        if (roomOwner_) {
            roomOwner_ = false;
            emit roomInfoChanged();
        }
        applyState(state_, tr("Could not save room details. Checking room access…"));
        poll_.start(kPollMs);
        return;
    }
    if (http == 404 && deviceHosted()) {
        retry(tr("This local room no longer exists on that host."));
        return;
    }
    if (http == 401 || http == 403 || http == 409) {
        clearPresence();
        applyState(QStringLiteral("rejected"), deviceHosted()
            ? tr("The host did not accept this room or invite key.")
            : tr("The relay rejected this room or invite. Check it in Settings."));
        return;
    }
    if (reply->error() != QNetworkReply::NoError || http != 200) {
        if (http == 400 || http == 413) {
            // A well-formed relay rejects this envelope, not the underlying HTTPS
            // connection. Avoid retrying a recipient/message that no longer fits.
            if (!oldSentId.isEmpty() && !outbox_.isEmpty() && (outbox_.front().value("id") == oldSentId || outgoingPartId_ == oldSentId)) {
                completeSend(outbox_.front().value("id").toString(), false);
                applyState(state_, tr("The relay could not accept this message."));
                poll_.start(kPollMs);
            } else {
                clearPresence();
                applyState(QStringLiteral("rejected"), tr("The relay does not support this client request."));
            }
            return;
        }
        if (reply->error() == QNetworkReply::SslHandshakeFailedError) {
            clearPresence();
            applyState(QStringLiteral("rejected"), tr("Could not verify the relay’s TLS certificate."));
            return;
        }
        retry(http == 429 ? tr("Relay is busy. Retrying automatically…") : QString{});
        return;
    }
    const auto doc = QJsonDocument::fromJson(data);
    if (!doc.isObject() || !applyResponse(doc.object(), oldSentId)) {
        retry(tr("The relay returned an invalid response. Retrying automatically…"));
        return;
    }
    failures_ = 0;
    if (roomOptions_ == sentRoomOptions_) roomOptions_ = {};
    applyState(QStringLiteral("online"));
    if (readyOutboxIndex() >= 0 || !roomOptions_.isEmpty() || roomAdminBusy()) expediteSync();
    else poll_.start(regularPollMs());
}

bool RelayClient::applyResponse(const QJsonObject &response, const QString &sentId) {
    const auto newCursor = parseCursor(response.value("cursor"));
    const bool reset = response.value("cursorReset").toBool();
    const qint64 since = reset ? 0 : cursor_;
    if (newCursor < since || !response.value("peers").isArray()
        || !response.value("messages").isArray() || !response.value("accepted").isArray()) return false;
    const auto roster = response.value("peers").toArray();
    const auto incoming = response.value("messages").toArray();
    const auto accepted = response.value("accepted").toArray();
    const auto rejected = response.value("rejected").toArray();
    if (roster.size() > kMaxPeers || incoming.size() > 256 || accepted.size() > 1 || rejected.size() > 1) return false;

    const bool externalSupported = !deviceHosted() && response.value("externalShares").toBool();
    if (reset || (externalSharingSupported_ && !externalSupported)) resetExternalShares();
    if (externalSharingSupported_ != externalSupported) {
        externalSharingSupported_ = externalSupported;
        emit externalSharesChanged();
    }
    expireExternalShares();
    const auto admin = response.value("roomAdministration").toBool();
    const auto moderator = admin && response.value("roomModerator").toBool();
    const auto mutation = admin && response.value("roomMessageMutation").toBool();
    const auto managed = response.value("managedInvites").toArray().toVariantList();
    const auto pins = response.value("roomPins").toArray().toVariantList();
    const auto operation = response.value("roomAdminResult").toObject();
    const bool waiting = roomAdminBusy();
    const bool completed = waiting && (!admin || operation.value("id") == roomAdminRequest_.value("id"));
    const auto requestAction = roomAdminRequest_.value("action").toString();
    const auto requestGroup = roomAdminRequest_.value("room").toBool();
    const auto requestMessage = roomAdminRequest_.value("message").toString();
    if (completed) roomAdminRequest_ = {};
    if (roomAdministration_ != admin || roomModerator_ != moderator || roomMessageMutation_ != mutation || managedInvites_ != managed
        || roomPins_ != pins || completed) {
        roomAdministration_ = admin;
        roomModerator_ = moderator;
        roomMessageMutation_ = mutation;
        managedInvites_ = managed.size() <= 24 ? managed : QVariantList{};
        roomPins_ = pins.size() <= 24 ? pins : QVariantList{};
        emit roomAdministrationChanged();
    }
    if (completed) {
        const auto token = operation.value("token").toString();
        const bool ok = admin && operation.value("ok").toBool();
        if (requestAction == "edit" || requestAction == "delete") {
            emit roomMessageMutationFinished(ok, requestGroup);
            if (requestAction == "delete") emit messageDeleteFinished(requestMessage, ok, requestGroup);
        } else emit roomAdminFinished(ok, token);
    }
    const auto chat = response.value("roomChat").toBool();
    const auto owner = !roomOwnerKey_.isEmpty() && response.value("roomOwner").toBool();
    const auto title = cleanLabel(response.value("roomTitle").toString(), 64);
    const auto description = cleanLabel(response.value("roomDescription").toString(), 250);
    const bool voiceNotes = response.value("roomVoiceNotes").toBool();
    const bool groupCalls = response.value("roomGroupCalls").toBool(true);
    const bool files = chat && response.value("roomFiles").toBool();
    if (chat != roomChatSupported_ || owner != roomOwner_ || title != roomTitle_ || description != roomDescription_
        || voiceNotes != roomVoiceNotes_ || groupCalls != roomGroupCalls_ || files != roomFilesSupported_) {
        roomFilesSupported_ = files;
        roomVoiceNotes_ = voiceNotes;
        roomGroupCalls_ = groupCalls;
        roomChatSupported_ = chat;
        roomOwner_ = owner;
        roomTitle_ = title;
        roomDescription_ = description;
        emit roomInfoChanged();
    }
    if (reset) {
        incomingFile_ = {};
        if (roomDiscardBefore_ > 0) {
            roomDiscardBefore_ = 0;
            history_.resetRoomDiscardBefore();
        }
    }
    const auto before = peers();
    const auto previouslySelected = selectedPeerName();
    // Initial snapshots and relay reconnects must not be announced as people joining.
    const bool notifyPresence = state_ == QStringLiteral("online") && !response.value("cursorReset").toBool();
    QHash<QString, QString> onlineBefore;
    if (notifyPresence) {
        for (auto it = peers_.cbegin(); it != peers_.cend(); ++it)
            if (it->online) onlineBefore.insert(it.key(), it->name);
    }
    // Update presence before rendering any incoming message. An offline peer may
    // be retained in session history even if it is absent from the latest roster.
    QSet<QString> previouslyOnline;
    for (auto it = peers_.cbegin(); it != peers_.cend(); ++it)
        if (it->online) previouslyOnline.insert(it.key());
    const auto observedAt = QDateTime::currentMSecsSinceEpoch();
    for (auto &peer : peers_) { peer.online = false; peer.roomMember = false; }
    for (const auto &raw : roster) {
        const auto peer = raw.toObject();
        const auto id = peer.value("id").toString();
        if (!isId(id) || id == id_ || !peer.value("online").isBool()) continue;
        if (!peers_.contains(id) && peers_.size() >= kMaxPeers) {
            auto victim = std::find_if(peers_.begin(), peers_.end(), [this](const Peer &item) {
                return !item.online && !item.retainedChat && item.messages.isEmpty();
            });
            if (victim == peers_.end() || victim.key() == selected_) continue;
            peers_.erase(victim);
        }
        const bool newPeer = !peers_.contains(id);
        auto &item = peers_[id];
        if (newPeer) {
            item.messages = history_.load(id);
            item.discardedIncoming = history_.discardedIncoming(id);
            item.retainedChat = !item.discardedIncoming.isEmpty();
        }
        item.name = cleanSender(peer.value("name").toString());
        item.online = peer.value("online").toBool();
        item.roomMember = true;
        // The authenticated Room roster is authoritative when a member
        // changes or removes a photo. Missing roster entries retain local cache.
        const auto offeredAvatar = peer.value("photo").toString();
        const auto oldVersion = item.appVersion;
        const bool changedPhoto = offeredAvatar.size() <= SharedAvatar::maxEncoded && offeredAvatar != item.avatarEncoded;
        if (changedPhoto) {
            const auto jpeg = SharedAvatar::decode(offeredAvatar);
            item.avatar = SharedAvatar::url(jpeg);
            item.avatarEncoded = jpeg.isEmpty() ? QString{} : offeredAvatar;
        }
        const auto version = DeviceVersion::validated(peer.value("appVersion"));
        item.appVersion = version;
        item.roomModerator = peer.value("roomModerator").toBool();
        item.roomCreator = peer.value("roomCreator").toBool();

        const auto ago = peer.value("lastSeenAgoMs").toInteger(-1);
        // Keep the last actually observed time for legacy relays. Modern
        // relays send a bounded duration, avoiding dependence on their clocks.
        const bool wasOnline = previouslyOnline.remove(id);
        if (!item.online && (!item.lastSeenWallMs || wasOnline) && ago >= 0 && ago <= 24 * 60 * 60 * 1000)
            item.lastSeenWallMs = observedAt - ago;
        else if (item.online)
            item.lastSeenWallMs = observedAt;
        savePeerMetadata(id, item, wasOnline != item.online || changedPhoto || oldVersion != item.appVersion);

        item.fileChunks = peer.value("fileChunks").toBool();
        item.externalShares = peer.value("externalShares").toBool();
    }

    for (const auto &id : previouslyOnline) savePeerMetadata(id, peers_[id], true);
    for (const auto &raw : incoming) {
        const auto item = raw.toObject();
        const auto id = item.value("id").toString(), sender = item.value("from").toString();
        const auto seq = parseCursor(item.value("seq"));
        const auto kind = item.value("kind").toString();
        if (kind == QLatin1String("room-text") || kind == QLatin1String("room-voice") || kind == QLatin1String("room-file")) {
            auto attachment = item;
            if (kind == QLatin1String("room-voice")) attachment["kind"] = QStringLiteral("voice");
            if (kind == QLatin1String("room-file")) attachment["kind"] = QStringLiteral("file");
            const bool valid = kind == QLatin1String("room-text") ? validText(item.value("text").toString())
                : (kind != QLatin1String("room-file") || files)
                    && NearlineAttachment::decodedSize(item.value("data").toString(), NearlineAttachment::relayInlineBytes)
                    && validContent(attachment);
            if (chat && isId(id) && isId(sender) && sender != id_ && seq > qMax(since, roomDiscardBefore_) && seq <= newCursor
                && valid)
                recordRoomText(item, peers_.contains(sender) ? peers_.value(sender).name : tr("Room member"), false);
            continue;
        }
        if (kind == QLatin1String("shared-control")) {
            if (isId(id) && isId(sender) && sender != id_ && seq > since && seq <= newCursor)
                receiveExternalShare(sender, item);
            continue;
        }
        const bool part = item.value("kind").toString() == "file-part";
        if (!isId(id) || !isId(sender) || sender == id_ || seq <= since || seq > newCursor
            || (!part && !validContent(item))) continue;
        if (!peers_.contains(sender)) {
            if (peers_.size() >= kMaxPeers) continue;
            peers_[sender].name = tr("Internet peer");
            peers_[sender].messages = history_.load(sender);
            peers_[sender].discardedIncoming = history_.discardedIncoming(sender);
        }
        if (part && !peers_.value(sender).discardedIncoming.contains(item.value("transfer").toString()))
            receiveFilePart(sender, item);
        else if (!part) record(sender, item, false);
    }
    cursor_ = newCursor;
    if (!sentId.isEmpty() && !outbox_.isEmpty()) {
        const auto id = outbox_.front().value("id").toString();
        const int bytes = multipartSize(outbox_.front());
        if (reset && bytes && outgoingPart_ > 0 && outbox_.front().value("_relayQueued").toBool()) {
            outgoingPart_ = 0;
            outgoingPartId_.clear();
            unacceptedSyncs_ = 0;
        } else if (reset && bytes && outgoingPart_ > 0) completeSend(id, false);
        else if (accepted.size() == 1 && accepted.first().toString() == sentId) {
            if (bytes && outgoingPart_ + 1 < partCount(bytes)) {
                ++outgoingPart_;
                outgoingPartId_.clear();
                unacceptedSyncs_ = 0;
            } else {
                completeSend(id, true);
            }
        } else if ((rejected.size() == 1 && rejected.first().toString() == sentId) || ++unacceptedSyncs_ >= (bytes ? 24 : 4)) {
            completeSend(id, false);
        }
    }
    if (roomMessageMutation_) applyRoomEdits(response.value("roomEdits").toArray());
    applyMessageActivity(response);
    trimHistories();
    if (before != peers()) {
        emit peersChanged();
        emit statusTextChanged();
    }
    if (previouslySelected != selectedPeerName()) emit selectedPeerChanged();
    if (notifyPresence) {
        QList<QPair<QString, bool>> changes;
        for (auto it = peers_.cbegin(); it != peers_.cend(); ++it)
            if (it->online && !onlineBefore.contains(it.key())) changes.push_back(qMakePair(it->name, true));
        for (auto it = onlineBefore.cbegin(); it != onlineBefore.cend(); ++it)
            if (!peers_.contains(it.key()) || !peers_.value(it.key()).online)
                changes.push_back(qMakePair(it.value(), false));
        for (const auto &change : std::as_const(changes))
            emit memberPresenceChanged(change.first, change.second);
    }
    const auto voice = response.value(QStringLiteral("voice")).toObject();
    // An older relay simply omits this object. Treat the first supported snapshot
    // as baseline for group presence, but honor a genuine direct incoming invitation.
    if (voice.value("groupActive").isBool() && voice.value("incoming").isString()) {
        const auto call = voice.value("incoming").toString();
        const bool group = voice.value("groupActive").toBool();
        const bool announceGroup = notifyPresence && hasVoiceRoster_ && group && !groupPresent_;
        const bool announceCall = isId(call) && call != incomingCallId_;
        incomingCallId_ = isId(call) ? call : QString{};
        groupPresent_ = group;
        hasVoiceRoster_ = true;
        if (announceCall) emit incomingCall(cleanSender(voice.value("peerName").toString()));
        if (announceGroup) emit groupCallStarted();
    }
    return true;
}

void RelayClient::retry(const QString &notice) {
    clearUpload();
    clearPresence();
    applyState(deviceHosted() ? QStringLiteral("offline") : QStringLiteral("retrying"), notice);
    const int delay = std::min(kMaxBackoffMs, kRetryBaseMs << std::min(failures_, 4));
    if (failures_ < 5) ++failures_;
    poll_.start(delay);
}

#include "relayactivity.inc"

#include "externalshare.inc"
