#include "diagnostics.h"
#include "conversationoverview.h"
#include "roomhub.h"
#include "privatehost.h"
#include "transportsecurity.h"

#include <QHostAddress>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSettings>
#include <QUuid>

#include <algorithm>
#include <utility>

using DiagnosticCode = NearlineDiagnostics::Code;
using NearlineDiagnostics::withCode;

namespace {
constexpr qsizetype maxRooms = 6;
constexpr qsizetype maxReplyBytes = 4096;
constexpr int createTimeoutMs = 10000;

bool validInvite(const QString &room, const QString &key) {
    static const QRegularExpression nameRule(QStringLiteral("\\A[A-Za-z0-9_-]{1,64}\\z"));
    static const QRegularExpression keyRule(QStringLiteral("\\A[A-Za-z0-9_-]{32,128}\\z"));
    return nameRule.match(room).hasMatch() && keyRule.match(key).hasMatch();
}
}

RoomHub::RoomHub(QObject *parent) : RoomHub(false, parent) {}
RoomHub::RoomHub(bool allowLoopbackHttp, QObject *parent)
    : RoomHub(allowLoopbackHttp, !allowLoopbackHttp, parent) {}
RoomHub::RoomHub(bool allowLoopbackHttp, bool rememberRooms, QObject *parent)
    : QObject(parent), allowLoopbackHttp_(allowLoopbackHttp), rememberRooms_(rememberRooms),
      idle_(new RelayClient(allowLoopbackHttp, this)) {}

RelayClient *RoomHub::active() const { return selected_ ? selected_ : idle_; }

int RoomHub::roomCapacity() const { return static_cast<int>(maxRooms); }

QVariantList RoomHub::roomList() const {
    QVariantList list;
    list.reserve(rooms_.size());
    for (const auto &room : rooms_) {
        if (!room.verified) continue;
        const auto summary = ConversationOverview::summary(room.client->roomMessages());
        list.append(QVariantMap{
            {QStringLiteral("id"), room.id}, {QStringLiteral("room"), room.name},
            {QStringLiteral("address"), room.base.toString(QUrl::FullyEncoded)},
            {QStringLiteral("state"), room.client->state()},
            {QStringLiteral("deviceHosted"), room.client->deviceHosted()},
            {QStringLiteral("title"), room.lastTitle},
            {QStringLiteral("description"), room.client->roomDescription()},
            {QStringLiteral("active"), room.client == selected_},
            {QStringLiteral("unread"), room.client->unreadMessageCount()},
            {QStringLiteral("homeUnread"), summary.value("unread")},
            {QStringLiteral("lastActivity"), summary.value("lastActivity")},
            {QStringLiteral("lastKind"), summary.value("lastKind")},
            {QStringLiteral("lastText"), summary.value("lastText")},
        });
    }
    return list;
}

bool RoomHub::mentionsName(const QString &text, const QString &displayName) {
    const auto name = displayName.trimmed().normalized(QString::NormalizationForm_C);
    if (name.isEmpty() || name.contains(QLatin1Char('@'))) return false;
    const auto escaped = QRegularExpression::escape(name);
    // Standalone @Name; do not treat an embedded address or the beginning
    // of a longer word as a mention. Supports Unicode and combining marks.
    const QRegularExpression mention(
        QStringLiteral("(?<![\\p{L}\\p{N}\\p{M}_.@/#])@") + escaped
        + QStringLiteral("(?![\\p{L}\\p{N}\\p{M}_@])"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    return mention.match(text.normalized(QString::NormalizationForm_C)).hasMatch();
}

QVariantList RoomHub::mentions() const {
    QVariantList result;
    for (const auto &room : rooms_) {
        if (!room.verified || room.client->state() == QStringLiteral("rejected")) continue;
        for (const auto &entry : room.client->roomMessages()) {
            const auto row = entry.toMap();
            if (MessageViewFlags::hidden(row) || row.value("outgoing").toBool()
                || row.value("kind").toString() != QStringLiteral("room-text")
                || !mentionsName(row.value("text").toString(), room.client->displayName())) continue;
            result.append(QVariantMap{{"roomId", room.id}, {"messageId", row.value("messageId")},
                {"roomName", room.lastTitle.isEmpty() ? room.name : room.lastTitle},
                {"sender", row.value("senderName")}, {"text", row.value("text")},
                {"receivedAt", row.value("receivedAt")}, {"unread", row.value("homeUnread")}});
        }
    }
    std::stable_sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
        return a.toMap().value("receivedAt").toLongLong() > b.toMap().value("receivedAt").toLongLong();
    });
    return result;
}

int RoomHub::unreadMentions() const {
    int count = 0;
    for (const auto &entry : mentions()) if (entry.toMap().value("unread").toBool()) ++count;
    return count;
}

bool RoomHub::markMentionsSeen(const QString &roomId, const QStringList &messageIds) {
    if (messageIds.isEmpty()) return true;
    const QSet<QString> selected(messageIds.cbegin(), messageIds.cend());
    for (const auto &room : rooms_) {
        if (!room.verified || room.id != roomId || room.client->state() == QStringLiteral("rejected")) continue;
        QStringList matched;
        for (const auto &entry : room.client->roomMessages()) {
            const auto row = entry.toMap();
            const auto id = row.value("messageId").toString();
            if (selected.contains(id) && row.value("homeUnread").toBool() && !MessageViewFlags::hidden(row)
                && !row.value("outgoing").toBool() && row.value("kind").toString() == QStringLiteral("room-text")
                && mentionsName(row.value("text").toString(), room.client->displayName()))
                matched.append(id);
        }
        return room.client->markVisibleRead(QStringLiteral("@room"), matched);
    }
    return false;
}

QString RoomHub::notificationMode(const QString &roomId) const {
    const auto room = std::find_if(rooms_.cbegin(), rooms_.cend(), [&](const Room &r) {
        return r.verified && r.id == roomId;
    });
    if (room == rooms_.cend()) return QStringLiteral("all");
    if (!room->notifyMode.isEmpty()) return room->notifyMode;
    if (!rememberRooms_) return QStringLiteral("all");
    const auto key = QStringLiteral("rooms/notificationMode/") + roomId;
    const auto mode = QSettings().value(key).toString();
    return mode == QStringLiteral("mentions") || mode == QStringLiteral("muted") ? mode : QStringLiteral("all");
}

void RoomHub::setNotificationMode(const QString &roomId, const QString &mode) {
    auto room = std::find_if(rooms_.begin(), rooms_.end(), [&](const Room &r) {
        return r.verified && r.id == roomId;
    });
    if (room == rooms_.end() || (mode != QStringLiteral("all")
        && mode != QStringLiteral("mentions") && mode != QStringLiteral("muted"))) return;
    room->notifyMode = mode;
    if (rememberRooms_) {
        const auto key = QStringLiteral("rooms/notificationMode/") + roomId;
        if (mode == QStringLiteral("all")) QSettings().remove(key);
        else QSettings().setValue(key, mode);
    }
    emit roomListChanged();
}

QUrl RoomHub::normalizedBase(const QUrl &input) const {
    const auto scheme = input.scheme();
    const auto path = input.path();
    if (!input.isValid() || input.host().isEmpty() || input.authority(QUrl::FullyEncoded).contains(QLatin1Char('@'))
        || !input.userInfo().isEmpty() || input.hasQuery() || input.hasFragment()
        || (scheme != QStringLiteral("https")
            && !(allowLoopbackHttp_ && scheme == QStringLiteral("http")
                 && QHostAddress(input.host()).isLoopback()))
        || !(path.isEmpty() || path == QStringLiteral("/") || path == QStringLiteral("/v1/sync")
             || path == QStringLiteral("/v1/rooms"))) {
        return {};
    }
    auto base = input;
    base.setPath(QString{});
    if ((scheme == QStringLiteral("https") && base.port() == 443)
        || (scheme == QStringLiteral("http") && base.port() == 80)) base.setPort(-1);
    return base;
}

QString RoomHub::roomFor(const RelayClient *client) const {
    const auto it = std::find_if(rooms_.cbegin(), rooms_.cend(),
                                 [client](const Room &r) { return r.client == client; });
    return it != rooms_.cend() ? it->id : QString{};
}

bool RoomHub::join(const QUrl &url, const QString &room, const QString &token,
                   const QString &name) {
    return joinRemembering(url, room, token, name, {}, {});
}

bool RoomHub::joinLocalVerified(const QUrl &url, const QString &room, const QString &token,
                                const QString &name) {
    if (joining()) return false;
    const auto base = normalizedBase(url);
    if (!PrivateHost::address(base, allowLoopbackHttp_) || !validInvite(room, token)
        || NearlineSecurity::inviteFingerprint(token).isEmpty()) {
        setStatus(withCode(DiagnosticCode::LocalRoomInviteIncomplete, tr("Enter the secure local address, room ID and current invite key supplied by the host.")));
        return false;
    }
    const auto existing = std::find_if(rooms_.cbegin(), rooms_.cend(), [&](const Room &r) {
        return r.base == base && r.name == room;
    });
    if (existing != rooms_.cend()) {
        if (existing->token != token) {
            setStatus(withCode(DiagnosticCode::LocalRoomInviteKeyMismatch, tr("That invite key does not match your existing room.")));
            return false;
        }
        if (existing->client->state() != QStringLiteral("online")) {
            existing->client->refresh();
            setStatus(withCode(DiagnosticCode::SavedLocalRoomHostUnavailable, tr("You already have this room, but its host is not reachable yet. Check the room list for status.")));
            return false;
        }
        return activate(existing->id);
    }
    return joinRemembering(base, room, token, name, {}, {}, true);
}

void RoomHub::cancelJoin() {
    if (!joining()) return;
    const auto id = std::exchange(pendingJoinId_, {});
    leave(id);
    emit joiningChanged();
}

void RoomHub::finishJoin(bool accepted, const QString &reason) {
    if (!joining()) return;
    const auto id = std::exchange(pendingJoinId_, {});
    const auto it = std::find_if(rooms_.begin(), rooms_.end(), [&](const Room &r) { return r.id == id; });
    if (accepted && it != rooms_.end()) {
        it->verified = true;
        activate(id);
        saveRooms();
    } else {
        leave(id);
        setStatus(reason);
        accepted = false;
    }
    emit joiningChanged();
    emit joinFinished(accepted);
}

bool RoomHub::joinRemembering(const QUrl &url, const QString &room, const QString &token,
                              const QString &name, const QString &storedId, const QString &title, bool verify) {
    const auto base = normalizedBase(url);
    if (base.isEmpty() || !validInvite(room, token)) {
        setStatus(withCode(DiagnosticCode::RoomInviteIncomplete, tr("Enter a valid server address, room ID, and invite key.")));
        return false;
    }
    const auto previous = std::find_if(rooms_.begin(), rooms_.end(), [&](const Room &r) {
        return r.base == base && r.name == room;
    });
    if (previous != rooms_.end()) {
        auto *client = previous->client;
        // Don't replace a live room or its chat history if the user enters a different key.
        if (previous->token != token && client->state() != QStringLiteral("rejected")) {
            setStatus(withCode(DiagnosticCode::RoomAlreadyJoinedWithOtherKey, tr("You already joined this room with another key. Leave it before using a new invite.")));
            return false;
        }
        const auto id = previous->id;
        if (previous->token != token && revealedId_ == id) clearInvite();
        previous->token = token;
        if (!client->connectToRelay(base, room, token, name)) {
            setStatus(client->statusText());
            return false;
        }
        activate(id);
        saveRooms();
        return true;
    }
    if (rooms_.size() >= maxRooms) {
        setStatus(withCode(DiagnosticCode::RoomJoinLimitReached, tr("You can be joined to six rooms at once. Leave one before adding another.")));
        return false;
    }
    auto *client = new RelayClient(allowLoopbackHttp_, this);
    client->setSharedProfilePhoto(sharedAvatar_);
    if (!client->connectToRelay(base, room, token, name)) {
        setStatus(client->statusText());
        client->deleteLater();
        return false;
    }
    const auto id = storedId.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : storedId;
    rooms_.append(Room{id, base, room, token, client, title.left(64), !verify});
    connect(client, &RelayClient::roomInfoChanged, this, [this, id, client] {
        auto item = std::find_if(rooms_.begin(), rooms_.end(), [client](const Room &r) { return r.client == client; });
        if (item != rooms_.end() && client->roomChatSupported() && item->lastTitle != client->roomTitle()) {
            item->lastTitle = client->roomTitle();
            if (revealedId_ == id) { inviteTitle_ = item->lastTitle; emit inviteChanged(); }
            saveRooms();
        }
        emit roomListChanged();
    });
    connect(client, &RelayClient::stateChanged, this, [this, client, id, room] {
        if (pendingJoinId_ == id) {
            const auto state = client->state();
            if (state == QStringLiteral("online")) {
                finishJoin(client->roomChatSupported(), withCode(DiagnosticCode::LocalRoomNotConfirmed, tr("This server did not confirm a local room.")));
            } else if (state == QStringLiteral("rejected")) {
                const auto notice = client->statusText();
                finishJoin(false, withCode(DiagnosticCode::LocalRoomInviteRejected,
                    notice.isEmpty() ? tr("The host did not accept this room or invite key.") : notice));
            } else if (state == QStringLiteral("offline") || state == QStringLiteral("retrying")) {
                const auto notice = client->statusText();
                finishJoin(false, notice == RelayClient::tr("This local room no longer exists on that host.")
                    ? withCode(DiagnosticCode::LocalRoomRemoved, notice)
                    : withCode(DiagnosticCode::LocalRoomHostUnreachable, tr("Could not reach the local room host. Check that it is online and on the same network.")));
            }
            return;
        }
        emit roomListChanged();
        emit connectionChanged(id, room, client->state());
    });
    connect(client, &RelayClient::roomMessagesChanged, this, &RoomHub::roomListChanged);
    connect(client, &RelayClient::peersChanged, this, &RoomHub::roomListChanged);
    const auto receive = [this, client, id, room](const QString &senderName, const QString &kind,
                                                   const QString &body, bool publicRoomMessage) {
        if (pendingJoinId_ == id) return;
        // A Room's preference applies to its public timeline, not private
        // conversations or file requests sent through the same relay.
        const auto mode = publicRoomMessage ? notificationMode(id) : QStringLiteral("all");
        if (mode == QStringLiteral("all") || (mode == QStringLiteral("mentions")
            && mentionsName(body, client->displayName()))) {
            emit incomingMessage(id, room, senderName, kind);
            if (publicRoomMessage)
                emit incomingMessageDetail(id, room, QStringLiteral("@room"), senderName, kind, body);
        }
    };
    connect(client, &RelayClient::incomingMessage, this, [receive](const QString &sender, const QString &kind) {
        receive(sender, kind, {}, false);
    });
    connect(client, &RelayClient::incomingRoomMessage, this,
        [receive](const QString &sender, const QString &kind, const QString &body) { receive(sender, kind, body, true); });
    connect(client, &RelayClient::incomingMessageDetail, this, [this, id, room](
                const QString &peer, const QString &sender, const QString &kind, const QString &body) {
        if (pendingJoinId_ != id) emit incomingMessageDetail(id, room, peer, sender, kind, body);
    });
    connect(client, &RelayClient::memberPresenceChanged, this, [this, id, room](
                const QString &personName, bool online) {
        emit memberPresenceChanged(id, room, personName, online);
    });
    connect(client, &RelayClient::incomingCall, this, [this, id, room](const QString &peerName) {
        emit incomingCall(id, room, peerName);
    });
    connect(client, &RelayClient::groupCallStarted, this, [this, id, room] {
        emit groupCallStarted(id, room);
    });
    if (verify) {
        pendingJoinId_ = id;
        setStatus(tr("Checking the local room…"));
        emit joiningChanged();
        QTimer::singleShot(10000, this, [this, id] {
            if (pendingJoinId_ == id)
                finishJoin(false, withCode(DiagnosticCode::LocalRoomHostTimedOut, tr("The local host did not answer in time. Check the address and the host’s connection.")));
        });
    } else if (!restoring_) {
        activate(id);
        saveRooms();
    } else {
        client->setInteractive(false);
    }
    return true;
}

void RoomHub::saveRooms() const {
    if (!rememberRooms_ || restoring_) return;
    QVariantList list;
    for (const auto &room : rooms_)
        if (room.verified) list.append(QVariantMap{{"id", room.id}, {"address", room.base.toString(QUrl::FullyEncoded)},
            {"room", room.name}, {"key", room.token}, {"title", room.lastTitle}});
    // Per-user OS settings only; never export or add room credentials to message or notification data.
    QSettings settings;
    settings.setValue(QStringLiteral("rooms/v1/joined"), list);
    settings.setValue(QStringLiteral("rooms/v1/active"), roomFor(selected_));
    settings.sync();
}

void RoomHub::restoreRooms(const QString &name) {
    if (!rememberRooms_ || restored_) return;
    restored_ = true;
    restoring_ = true;
    QSettings settings;
    const auto activeId = settings.value(QStringLiteral("rooms/v1/active")).toString();
    const auto saved = settings.value(QStringLiteral("rooms/v1/joined")).toList();
    const auto retiredKey = QStringLiteral("rooms/v1/retiredLocalInvites");
    auto retired = settings.value(retiredKey).toList();
    bool retiredNew = false, obsoleteInvite = false;
    for (const auto &row : saved.mid(0, maxRooms)) {
        const auto room = row.toMap();
        const auto id = room.value("id").toString();
        const auto address = QUrl(room.value("address").toString(), QUrl::StrictMode);
        if (id.size() == 36 && !QUuid(id).isNull()
            && std::none_of(rooms_.cbegin(), rooms_.cend(), [&](const Room &entry) { return entry.id == id; })) {
            if (PrivateHost::legacyAddress(address)) {
                // Keep the old record for recovery; do not reconnect over HTTP
                // or replace the historical data with the new secure room.
                obsoleteInvite = true;
                if (!retired.contains(row)) { retired.append(row); retiredNew = true; }
                continue;
            }
            joinRemembering(address, room.value("room").toString(), room.value("key").toString(),
                name, id, room.value("title").toString());
        }
    }
    if (retiredNew) { settings.setValue(retiredKey, retired); settings.sync(); }
    if (!activate(activeId) && !rooms_.isEmpty()) activate(rooms_.first().id);
    setStatus(obsoleteInvite ? tr("Some local rooms need a new secure invite from the host.") : QString{});
    restoring_ = false;
    emit roomListChanged();
}

void RoomHub::refreshRooms() {
    for (const auto &room : std::as_const(rooms_)) room.client->refresh();
}

void RoomHub::setViewedRoom(const QString &roomId) {
    viewedRoom_ = roomId;
}

bool RoomHub::markChatRead(const QString &roomId, const QString &peerId) {
    for (const auto &room : std::as_const(rooms_))
        if (room.verified && room.id == roomId) return room.client->markChatRead(peerId);
    return false;
}

void RoomHub::markAllChatsRead() {
    for (const auto &room : std::as_const(rooms_))
        if (room.verified) room.client->markAllChatsRead();
}

bool RoomHub::sendForwardedText(const QString &roomId, const QString &text) {
    const auto room = std::find_if(rooms_.cbegin(), rooms_.cend(), [&](const Room &r) {
        return r.id == roomId && r.verified;
    });
    return room != rooms_.cend() && room->client->sendRoomText(text);
}

bool RoomHub::sendForwardedPayload(const QString &roomId, const QVariantMap &payload) {
    const auto room = std::find_if(rooms_.cbegin(), rooms_.cend(), [&](const Room &r) {
        return r.id == roomId && r.verified;
    });
    if (room == rooms_.cend()) return false;
    if (payload.value("kind").toString() == QLatin1String("voice"))
        return room->client->sendRoomPayload(payload);
    return room->client->sendRoomFiles({payload});
}

bool RoomHub::activate(const QString &roomId) {
    auto it = std::find_if(rooms_.begin(), rooms_.end(),
                                 [&](const Room &r) { return r.id == roomId; });
    if (it == rooms_.end() || !it->verified) return false;
    setStatus({});
    if (selected_ != it->client) {
        clearInvite();
        if (selected_) selected_->setInteractive(false);
        selected_ = it->client;
        selected_->setInteractive(true);
        saveRooms();
        emit activeChanged();
        emit roomListChanged();
    }
    return true;
}

bool RoomHub::leave(const QString &roomId) {
    const auto it = std::find_if(rooms_.begin(), rooms_.end(),
                                 [&](const Room &r) { return r.id == roomId; });
    if (it == rooms_.end()) return false;
    RelayClient *client = it->client;
    rooms_.erase(it);
    if (revealedId_ == roomId) clearInvite();
    if (selected_ == client) {
        const auto next = std::find_if(rooms_.rbegin(), rooms_.rend(), [](const Room &r) { return r.verified; });
        selected_ = next == rooms_.rend() ? nullptr : next->client;
        if (selected_) {
            selected_->setInteractive(true);
        }
        emit activeChanged();
    }
    client->disconnect(this);
    client->disconnectRelay();
    client->deleteLater();
    saveRooms();
    setStatus({});
    emit roomListChanged();
    return true;
}

void RoomHub::leaveAll() {
    cancelJoin();
    if (createReply_) {
        auto *reply = createReply_.data();
        createReply_.clear();
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
        createBase_.clear();
        createName_.clear();
        createBuffer_.clear();
        emit creatingChanged();
    }
    clearInvite();
    const bool wasJoined = selected_ != nullptr;
    selected_ = nullptr;
    const auto previous = std::exchange(rooms_, QList<Room>{});
    for (const auto &room : previous) {
        room.client->disconnect(this);
        room.client->disconnectRelay();
        room.client->deleteLater();
    }
    setStatus({});
    if (wasJoined) emit activeChanged();
    if (!previous.isEmpty()) {
        saveRooms();
        emit roomListChanged();
    }
}

void RoomHub::stopForQuit() {
    pendingJoinId_.clear();
    if (auto *reply = createReply_.data()) {
        createReply_.clear();
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    // Disconnect before shutting down a relay: its final signals must not
    // be mistaken for new profile/room changes during explicit exit.
    for (const auto &room : rooms_) {
        room.client->disconnect(this);
        room.client->disconnectRelay();
    }
}

void RoomHub::setSharedProfilePhoto(const QByteArray &jpeg) {
    sharedAvatar_ = jpeg;
    for (const auto &room : std::as_const(rooms_)) room.client->setSharedProfilePhoto(jpeg);
}

void RoomHub::setDisplayName(const QString &name) {
    idle_->setDisplayName(name);
    for (const auto &room : std::as_const(rooms_)) room.client->setDisplayName(name);
    if (creating()) createName_ = name;
}

bool RoomHub::showInviteFor(const Room &room) {
    inviteAddress_ = room.base.toString(QUrl::FullyEncoded);
    inviteRoom_ = room.name;
    inviteTitle_ = room.lastTitle;
    inviteKey_ = room.token;
    revealedId_ = room.id;
    emit inviteChanged();
    return true;
}

bool RoomHub::showInvite(const QString &roomId) {
    const auto id = roomId.isEmpty() ? roomFor(active()) : roomId;
    const auto it = std::find_if(rooms_.cbegin(), rooms_.cend(),
                                 [&](const Room &room) { return room.id == id; });
    if (it == rooms_.cend() || !it->verified || it->client->state() == QStringLiteral("rejected")) {
        clearInvite();
        return false;
    }
    return showInviteFor(*it);
}

void RoomHub::clearInvite() {
    if (revealedId_.isEmpty()) return;
    revealedId_.clear();
    inviteAddress_.clear();
    inviteRoom_.clear();
    inviteTitle_.clear();
    inviteKey_.clear();
    emit inviteChanged();
}

void RoomHub::setStatus(const QString &status) {
    if (statusText_ == status) return;
    statusText_ = status;
    emit statusTextChanged();
}

bool RoomHub::create(const QUrl &url, const QString &name) {
    if (creating()) return false;
    const auto base = normalizedBase(url);
    if (base.isEmpty() || PrivateHost::address(base, allowLoopbackHttp_)) {
        setStatus(withCode(DiagnosticCode::RoomRelayAddressRequired, tr("Enter the HTTPS address of a relay that supports room creation.")));
        return false;
    }
    if (rooms_.size() >= maxRooms) {
        setStatus(withCode(DiagnosticCode::RoomCreateLimitReached, tr("You can be joined to six rooms at once. Leave one before creating another.")));
        return false;
    }

    auto endpoint = base;
    endpoint.setPath(QStringLiteral("/v1/rooms"));
    QNetworkRequest request(endpoint);
    NearlineSecurity::configureHttps(request, false);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Accept", "application/json");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    request.setTransferTimeout(createTimeoutMs);

    clearInvite();
    createBase_ = base;
    createName_ = name;
    createBuffer_.clear();
    responseOversize_ = false;
    auto *reply = network_.post(request, QByteArrayLiteral("{}"));
    createReply_ = reply;
    reply->setReadBufferSize(maxReplyBytes + 1);
    emit creatingChanged();
    setStatus(tr("Creating a private room…"));

    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        if (createReply_ != reply) return;
        createBuffer_.append(reply->read(maxReplyBytes - createBuffer_.size() + 1));
        if (createBuffer_.size() > maxReplyBytes) {
            responseOversize_ = true;
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] { finishCreate(reply); });
    // Transfer timeout alone can be extended by a trickle of bytes.
    QTimer::singleShot(createTimeoutMs, reply, [this, reply] {
        if (createReply_ == reply) reply->abort();
    });
    return true;
}

void RoomHub::finishCreate(QNetworkReply *reply) {
    if (createReply_ != reply) return;
    const auto base = std::exchange(createBase_, QUrl{});
    const auto name = std::exchange(createName_, QString{});
    const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto error = reply->error();
    if (!responseOversize_ && reply->bytesAvailable() > 0)
        createBuffer_.append(reply->read(maxReplyBytes - createBuffer_.size() + 1));
    const auto raw = std::exchange(createBuffer_, QByteArray{});
    createReply_.clear();
    reply->deleteLater();
    emit creatingChanged();

    if (responseOversize_ || raw.size() > maxReplyBytes) {
        setStatus(withCode(DiagnosticCode::RoomRelayResponseOversize, tr("The relay returned an oversized room response.")));
        return;
    }
    if (http == 403 || http == 404 || http == 405 || http == 501) {
        setStatus(withCode(DiagnosticCode::RoomRelayCreationUnsupported, tr("Room creation is unavailable on this relay. Ask the operator to enable it.")));
        return;
    }
    if (http == 429 || http == 503) {
        setStatus(withCode(DiagnosticCode::RoomRelayRateLimited, tr("The relay has reached its room or request limit. Try again later.")));
        return;
    }
    if (http >= 300 && http < 400) {
        setStatus(withCode(DiagnosticCode::RoomRelayRedirected, tr("The relay redirected the request. Enter its final HTTPS address.")));
        return;
    }
    if (error == QNetworkReply::SslHandshakeFailedError) {
        setStatus(withCode(DiagnosticCode::RoomRelayCertificateRejected, tr("The relay’s HTTPS certificate could not be verified.")));
        return;
    }
    if (error != QNetworkReply::NoError || (http != 200 && http != 201)) {
        setStatus(withCode(DiagnosticCode::RoomRelayCreateFailed, tr("Could not create the room. Check the relay address and connection.")));
        return;
    }
    const auto json = QJsonDocument::fromJson(raw).object();
    const auto room = json.value(QStringLiteral("room")).toString();
    const auto token = json.value(QStringLiteral("token")).toString();
    if (!validInvite(room, token)) {
        setStatus(withCode(DiagnosticCode::RoomRelayInviteInvalid, tr("The relay returned an invalid room invite.")));
        return;
    }
    // A user could join the last free local slot during the create request. Never
    // discard the invite the relay created: it can still be shared or joined later.
    if (!join(base, room, token, name)) {
        showInviteFor(Room{QStringLiteral("pending"), base, room, token, nullptr});
        setStatus(tr("Room created. Leave one of your other rooms, then join with this invite."));
        return;
    }
    active()->setRoomOwnerKey(json.value(QStringLiteral("owner")).toString());
    showInvite();
    setStatus(tr("Room created. Share the invite privately."));
}
