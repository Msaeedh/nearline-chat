#include "relayclient.h"
#include "privatehost.h"
#include "attachmentpayload.h"

#include <QDateTime>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkRequest>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr int kPollMs = 2200;
constexpr int kFilePartPollMs = 1000; // keep above the relay’s minimum sync interval
constexpr int kMaxBackoffMs = 30000;
constexpr qint64 kMaxJsonBytes = 8 * 1024 * 1024;
constexpr qsizetype kMaxBase64Chars = NearlineAttachment::maxEncoded;
constexpr qsizetype kMaxRetainedMediaChars = kMaxBase64Chars;
constexpr qsizetype kMaxPeers = 48;
constexpr qsizetype kMaxRowsPerPeer = 80;
constexpr qsizetype kMaxOutbox = 12;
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
RelayClient::RelayClient(bool allowLoopbackHttp, QObject *parent)
    : QObject(parent), allowLoopbackHttp_(allowLoopbackHttp) {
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
    const QString path = url.path();
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() || url.hasQuery()
        || url.hasFragment() || (!secure && !loopback && !PrivateHost::address(url))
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
    endpoint_ = endpoint;
    network_.setProxy(deviceHosted() ? QNetworkProxy(QNetworkProxy::NoProxy) : QNetworkProxy());
    room_ = room;
    token_ = token;
    id_ = newId();
    key_ = newId() + newId();
    setDisplayName(name);
    applyState(QStringLiteral("connecting"));
    startSync();
    return true;
}

bool RelayClient::deviceHosted() const {
    return PrivateHost::address(endpoint_) || (allowLoopbackHttp_
        && endpoint_.scheme() == QStringLiteral("http") && endpoint_.port() == PrivateHost::port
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

void RelayClient::disconnectRelay() {
    poll_.stop();
    clearRequest();
    endpoint_.clear();
    room_.clear();
    token_.clear();
    id_.clear();
    key_.clear();
    selected_.clear();
    peers_.clear();
    outbox_.clear();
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
        result.push_back(QVariantMap{{"id", id}, {"name", peer.name}, {"online", peer.online}});
    }
    return result;
}

QVariantList RelayClient::messages() const {
    const auto it = peers_.constFind(selected_);
    return it == peers_.cend() ? QVariantList{} : it->messages;
}

QString RelayClient::selectedPeerName() const {
    const auto it = peers_.constFind(selected_);
    return it == peers_.cend() ? QString{} : it->name;
}

QString RelayClient::statusText() const {
    if (state_ == QStringLiteral("offline")) return tr("Host offline. We’ll reconnect automatically when it’s back.");
    if (!notice_.isEmpty()) return notice_;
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
    for (auto &peer : peers_) {
        changed |= peer.online;
        peer.online = false;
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

bool RelayClient::send(const QString &message) {
    return enqueue(QJsonObject{{"kind", "text"}, {"text", message.trimmed()}});
}
bool RelayClient::sendPayload(const QVariantMap &payload) {
    const QString kind = payload.value("kind").toString();
    if (kind != QLatin1String("file") && kind != QLatin1String("voice")) return false;
    return enqueue(QJsonObject{{"kind", kind},
                               {"name", payload.value("name").toString()},
                               {"data", payload.value("data").toString()}});
}
bool RelayClient::enqueue(QJsonObject message) {
    const auto peer = peers_.constFind(selected_);
    if (state_ != QStringLiteral("online") || peer == peers_.cend() || !peer->online) {
        if (state_ == QStringLiteral("online")) applyState(state_, tr("Choose an online person before sending."));
        return false;
    }
    if (!validContent(message)) {
        applyState(state_, tr("Choose a supported message, a file up to 50 MB, or a voice note up to 5 MiB."));
        return false;
    }
    const auto data = message.value("data").toString();
    if (message.value("kind").toString() == "file"
        && data.size() >= NearlineAttachment::maxEncodedFor(NearlineAttachment::relayInlineBytes)) {
        const auto size = NearlineAttachment::decodedSize(data);
        if (size > NearlineAttachment::relayInlineBytes) {
            if (!peer->fileChunks) {
                applyState(state_, tr("Files larger than 5 MiB need an updated relay and recipient app."));
                return false;
            }
            message.insert("bytes", int(size));
        }
    }
    qsizetype size = data.size();
    for (const auto &pending : outbox_) size += pending.value("data").toString().size();
    if (outbox_.size() >= kMaxOutbox || size > kMaxBase64Chars) {
        applyState(state_, tr("The send queue is full. Wait for the relay to catch up."));
        return false;
    }
    message.insert("id", newId());
    message.insert("to", selected_);
    outbox_.push_back(message);
    record(selected_, message, true);
    trimHistories();
    if (!reply_) {
        // Respect the relay's minimum per-client request interval. Any scheduled
        // foreground heartbeat will carry the queued message.
        if (!poll_.isActive()) poll_.start(kPollMs);
    }
    applyState(state_);
    return true;
}

void RelayClient::refresh() {
    if (endpoint_.isEmpty()) return;
    if (state_ == QStringLiteral("rejected")) {
        applyState(QStringLiteral("connecting"));
    }
    if (reply_) return;
    // A user-triggered refresh cannot produce request bursts or defeat backoff.
    if (!poll_.isActive()) poll_.start(kPollMs);
}

void RelayClient::record(const QString &peerId, const QJsonObject &message, bool outgoing) {
    auto it = peers_.find(peerId);
    if (it == peers_.end()) return;
    const auto id = message.value("id").toString();
    for (const auto &entry : it->messages) {
        const auto row = entry.toMap();
        if (row.value("messageId").toString() == id && row.value("outgoing").toBool() == outgoing) return;
    }
    const auto kind = message.value("kind").toString();
    const auto name = message.value("name").toString();
    const auto text = kind == QLatin1String("text") ? message.value("text").toString() : name;
    if (it->messages.size() >= kMaxRowsPerPeer) it->messages.removeFirst();
    it->messages.push_back(QVariantMap{{"text", text}, {"outgoing", outgoing}, {"peerId", peerId},
                                  {"messageId", id}, {"delivery", outgoing ? QStringLiteral("sending") : QString()},
                                  {"kind", kind}, {"name", name}, {"data", message.value("data").toString()},
                                  {"time", QDateTime::currentDateTime().toString("HH:mm")},
                                  {"receivedAt", QDateTime::currentMSecsSinceEpoch()}});
    const auto senderName = it->name;
    if (selected_ == peerId) emit messagesChanged();
    if (!outgoing) emit incomingMessage(senderName, kind);
}

void RelayClient::completeSend(const QString &id, bool accepted) {
    if (outbox_.isEmpty() || outbox_.front().value("id").toString() != id) return;
    const auto peerId = outbox_.front().value("to").toString();
    outbox_.removeFirst();
    unacceptedSyncs_ = 0;
    outgoingPart_ = 0;
    outgoingPartId_.clear();
    auto it = peers_.find(peerId);
    if (it == peers_.end()) return;
    for (auto &entry : it->messages) {
        auto row = entry.toMap();
        if (row.value("outgoing").toBool() && row.value("messageId").toString() == id) {
            // HTTP sync only acknowledges acceptance by the relay, not that the peer read it.
            row["delivery"] = accepted ? QStringLiteral("accepted") : QStringLiteral("failed");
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
    if (total <= kMaxRetainedMediaChars) return;
    std::sort(retained.begin(), retained.end(),
              [](const MediaRow &a, const MediaRow &b) { return a.time < b.time; });
    bool selectedAffected = false;
    for (const auto &eviction : retained) {
        if (total <= kMaxRetainedMediaChars) break;
        auto &entry = peers_[eviction.peer].messages[eviction.index];
        auto row = entry.toMap();
        row["data"] = QString{};
        row["text"] = tr("%1 (no longer available)").arg(row.value("name").toString());
        entry = row;
        total -= eviction.size;
        selectedAffected |= selected_ == eviction.peer;
    }
    if (selectedAffected) emit messagesChanged();
}

QJsonObject RelayClient::nextWireItem() const {
    if (outbox_.isEmpty()) return {};
    const auto &item = outbox_.front();
    const int bytes = multipartSize(item);
    if (!bytes) return item;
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

void RelayClient::startSync() {
    if (reply_ || endpoint_.isEmpty() || state_ == QStringLiteral("rejected")) return;
    poll_.stop();
    QJsonArray batch;
    if (!outbox_.isEmpty()) {
        if (multipartSize(outbox_.front()) && outgoingPartId_.isEmpty())
            outgoingPartId_ = newId();
        auto wire = nextWireItem();
        sentId_ = wire.value("id").toString();
        batch.append(wire);
    } else {
        sentId_.clear();
    }
    const QJsonObject content{{"room", room_}, {"token", token_}, {"id", id_}, {"key", key_},
                             {"name", name_}, {"cursor", cursor_}, {"outbox", batch}, {"fileChunks", true}};
    const auto payload = QJsonDocument(content).toJson(QJsonDocument::Compact);
    QNetworkRequest request(endpoint_);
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
    sentId_.clear();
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
    if (http == 401 || http == 403 || http == 409) {
        clearPresence();
        applyState(QStringLiteral("rejected"), tr("The relay rejected this room or invite. Check it in Settings."));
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
    applyState(QStringLiteral("online"));
    poll_.start(!outbox_.isEmpty() && multipartSize(outbox_.front()) ? kFilePartPollMs : kPollMs);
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

    if (reset) incomingFile_ = {};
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
    for (auto &peer : peers_) peer.online = false;
    for (const auto &raw : roster) {
        const auto peer = raw.toObject();
        const auto id = peer.value("id").toString();
        if (!isId(id) || id == id_ || !peer.value("online").isBool()) continue;
        if (!peers_.contains(id) && peers_.size() >= kMaxPeers) {
            auto victim = std::find_if(peers_.begin(), peers_.end(), [this](const Peer &item) {
                return !item.online && item.messages.isEmpty();
            });
            if (victim == peers_.end() || victim.key() == selected_) continue;
            peers_.erase(victim);
        }
        auto &item = peers_[id];
        item.name = cleanSender(peer.value("name").toString());
        item.online = peer.value("online").toBool();
        item.fileChunks = peer.value("fileChunks").toBool();
    }

    for (const auto &raw : incoming) {
        const auto item = raw.toObject();
        const auto id = item.value("id").toString(), sender = item.value("from").toString();
        const auto seq = parseCursor(item.value("seq"));
        const bool part = item.value("kind").toString() == "file-part";
        if (!isId(id) || !isId(sender) || sender == id_ || seq <= since || seq > newCursor
            || (!part && !validContent(item))) continue;
        if (!peers_.contains(sender)) {
            if (peers_.size() >= kMaxPeers) continue;
            peers_[sender].name = tr("Internet peer");
        }
        if (part) receiveFilePart(sender, item);
        else record(sender, item, false);
    }
    cursor_ = newCursor;
    if (!sentId.isEmpty() && !outbox_.isEmpty()) {
        const auto id = outbox_.front().value("id").toString();
        const int bytes = multipartSize(outbox_.front());
        if (reset && bytes && outgoingPart_ > 0) completeSend(id, false);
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
    clearPresence();
    applyState(deviceHosted() ? QStringLiteral("offline") : QStringLiteral("retrying"), notice);
    const int delay = std::min(kMaxBackoffMs, kPollMs << std::min(failures_, 4));
    if (failures_ < 5) ++failures_;
    poll_.start(delay);
}
