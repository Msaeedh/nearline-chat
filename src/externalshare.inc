// Included by relayclient.cpp. Offers are transient, private capabilities for one
// authenticated member of one room. No device file path or LAN listing is exported.
namespace {
constexpr qint64 kShareLifetimeMs = 10 * 60 * 1000;
const auto kExternalAutoApprove = QStringLiteral("files/externalShareAutoApproveEpoch");
}

bool RelayClient::externalShareAutoApprove() const {
    return !QSettings().value(kExternalAutoApprove).toString().isEmpty();
}

void RelayClient::setExternalShareAutoApprove(bool enabled) {
    if (externalShareAutoApprove() == enabled) return;
    QSettings().setValue(kExternalAutoApprove, enabled ? newId() : QString{});
    emit externalSharesChanged();
}

bool RelayClient::externalPeerReady(const QString &peer) const {
    const auto member = peers_.constFind(peer);
    return externalSharingSupported_ && state_ == QLatin1String("online")
        && member != peers_.cend() && member->roomMember && member->online && member->externalShares;
}

QVariantMap RelayClient::externalShareState(const QString &peer) const {
    const auto incoming = receivedShares_.constFind(peer);
    const auto target = peers_.constFind(peer);
    const bool own = outgoingShare_.peer == peer;
    return {{"ready", externalPeerReady(peer)}, {"peerName", target == peers_.cend() ? QString{} : target->name},
            {"peerSupports", target != peers_.cend() && target->externalShares},
            {"canOffer", outgoingShare_.id.isEmpty()},
            {"offeredName", own ? outgoingShare_.name : QString{}},
            {"offerState", own ? outgoingShare_.state : QString{}},
            {"incomingName", incoming == receivedShares_.cend() ? QString{} : incoming->name},
            {"incomingState", incoming == receivedShares_.cend() ? QString{} : incoming->state},
            {"pending", (own && outgoingShare_.state == QLatin1String("requested"))
              || (incoming != receivedShares_.cend() && incoming->state == QLatin1String("offered"))}};
}

bool RelayClient::sendExternalControl(const QString &peer, const QString &action, const QString &id,
                                      const QString &filename) {
    if (!externalPeerReady(peer) || !isId(id) || nonTextQueued(outbox_) >= kMaxOutbox) return false;
    outbox_.push_back(QJsonObject{{"id", newId()}, {"to", peer}, {"kind", "shared-control"},
                                 {"action", action}, {"share", id}, {"name", filename}});
    expediteSync();
    return true;
}

bool RelayClient::offerExternalShare(const QString &peer, const QVariantMap &payload) {
    expireExternalShares();
    const auto name = payload.value("name").toString();
    const auto data = payload.value("data").toString();
    const auto size = NearlineAttachment::decodedSize(data);
    if (!externalPeerReady(peer) || !outgoingShare_.id.isEmpty()
        || !NearlineAttachment::validName(name) || size <= 0
        || (size > NearlineAttachment::relayInlineBytes && !peers_.value(peer).fileChunks))
        return false;
    const auto id = newId();
    if (!sendExternalControl(peer, QStringLiteral("offer"), id, name)) return false;
    outgoingShare_.id = id;
    outgoingShare_.peer = peer;
    outgoingShare_.name = name;
    outgoingShare_.payload = {{"name", name}, {"data", data}};
    outgoingShare_.state = QStringLiteral("offered");
    outgoingShare_.approvalEpoch = QSettings().value(kExternalAutoApprove).toString();
    outgoingShare_.age.start();
    emit externalSharesChanged();
    return true;
}

bool RelayClient::offerExternalCatalogShare(const QString &peer, QObject *catalog, const QString &entryId) {
    auto *files = qobject_cast<LocalTransfers *>(catalog);
    if (!files || !isId(entryId) || !externalPeerReady(peer)) return false;
    const auto payload = files->externalSharePayload(entryId, true);
    if (!offerExternalShare(peer, payload)) return false;
    outgoingShare_.catalog = files;
    outgoingShare_.catalogId = entryId;
    outgoingShare_.fingerprint = QCryptographicHash::hash(payload.value("data").toString().toLatin1(), QCryptographicHash::Sha256);
    outgoingShare_.payload.clear();
    return true;
}

bool RelayClient::requestExternalShare(const QString &peer) {
    expireExternalShares();
    auto incoming = receivedShares_.find(peer);
    if (incoming == receivedShares_.end() || incoming->state != QLatin1String("offered")
        || !sendExternalControl(peer, QStringLiteral("request"), incoming->id)) return false;
    incoming->state = QStringLiteral("requested");
    emit externalSharesChanged();
    return true;
}

bool RelayClient::resolveExternalShare(const QString &peer, bool approve) {
    expireExternalShares();
    auto &offer = outgoingShare_;
    if (!externalPeerReady(peer) || offer.peer != peer || offer.state != QLatin1String("requested"))
        return false;
    if (approve) {
        const auto shareId = offer.id;
        auto payload = offer.payload;
        if (!offer.catalogId.isEmpty()) {
            auto *files = qobject_cast<LocalTransfers *>(offer.catalog.data());
            if (files) payload = files->externalSharePayload(offer.catalogId, true);
            const auto signature = QCryptographicHash::hash(payload.value("data").toString().toLatin1(), QCryptographicHash::Sha256);
            if (payload.value("name").toString() != offer.name || signature != offer.fingerprint) {
                if (!sendExternalControl(peer, QStringLiteral("unavailable"), shareId)) return false;
                offer = {};
                emit externalSharesChanged();
                return true;
            }
        }
        // Set the new state before enqueue emits chat model changes.
        offer.state = QStringLiteral("sending");
        if (!enqueue(QJsonObject{{"kind", "file"}, {"name", payload.value("name").toString()},
                                 {"data", payload.value("data").toString()}}, peer)) {
            if (offer.id == shareId) offer.state = QStringLiteral("requested");
            return false;
        }
        if (offer.id == shareId) {
            offer.messageId = outbox_.back().value("id").toString();
            offer.payload.clear();
        }
    } else {
        if (!sendExternalControl(peer, QStringLiteral("declined"), offer.id)) return false;
        offer = {};
    }
    emit externalSharesChanged();
    return true;
}

bool RelayClient::withdrawExternalShare(const QString &peer) {
    if (outgoingShare_.peer != peer || outgoingShare_.id.isEmpty()
        || outgoingShare_.state == QLatin1String("sending")) return false;
    // Local revocation takes effect even if notification cannot be routed today.
    sendExternalControl(peer, QStringLiteral("withdraw"), outgoingShare_.id);
    outgoingShare_ = {};
    emit externalSharesChanged();
    return true;
}

void RelayClient::finishExternalTransfer(const QString &peer, const QString &id, bool accepted) {
    if (outgoingShare_.peer != peer || outgoingShare_.messageId != id || id.isEmpty()) return;
    sendExternalControl(peer, accepted ? QStringLiteral("sent") : QStringLiteral("unavailable"), outgoingShare_.id);
    outgoingShare_ = {};
    emit externalSharesChanged();
}

void RelayClient::receiveExternalShare(const QString &peer, const QJsonObject &item) {
    // A real relay can authenticate sender+recipient in this room; don't act on a
    // packet for an identity absent from the latest validated membership roster.
    if (!externalPeerReady(peer)) return;
    const auto share = item.value("share").toString();
    const auto action = item.value("action").toString();
    if (!isId(share)) return;
    if (action == QLatin1String("offer")) {
        const auto filename = item.value("name").toString();
        if (!NearlineAttachment::validName(filename)) return;
        auto existing = receivedShares_.find(peer);
        if (existing != receivedShares_.end() && (existing->id == share
            || existing->state == QLatin1String("requested"))) return;
        PrivateShare offer;
        offer.id = share;
        offer.peer = peer;
        offer.name = filename;
        offer.state = QStringLiteral("offered");
        offer.age.start();
        receivedShares_.insert(peer, offer);
        emit externalSharesChanged();
        emit incomingMessage(peers_.value(peer).name, QStringLiteral("shared-offer"));
        return;
    }
    if (action == QLatin1String("request")) {
        if (outgoingShare_.peer != peer || outgoingShare_.id != share) {
            sendExternalControl(peer, QStringLiteral("unavailable"), share);
            return;
        }
        if (outgoingShare_.state != QLatin1String("offered")) return;
        outgoingShare_.state = QStringLiteral("requested");
        if (!outgoingShare_.approvalEpoch.isEmpty()
            && outgoingShare_.approvalEpoch == QSettings().value(kExternalAutoApprove).toString()
            && resolveExternalShare(peer, true))
            return;
        emit externalSharesChanged();
        emit incomingMessage(peers_.value(peer).name, QStringLiteral("shared-request"));
        return;
    }
    auto incoming = receivedShares_.find(peer);
    if (incoming == receivedShares_.end() || incoming->id != share) return;
    if ((action == QLatin1String("withdraw") && (incoming->state == QLatin1String("offered")
          || incoming->state == QLatin1String("requested")))
        || ((action == QLatin1String("declined") || action == QLatin1String("sent")
             || action == QLatin1String("unavailable")) && incoming->state == QLatin1String("requested"))) {
        incoming->state = action;
        emit externalSharesChanged();
    }
}

void RelayClient::expireExternalShares() {
    bool changed = false;
    if (outgoingShare_.age.isValid() && outgoingShare_.age.hasExpired(kShareLifetimeMs)
        && outgoingShare_.state != QLatin1String("sending")) {
        sendExternalControl(outgoingShare_.peer, QStringLiteral("withdraw"), outgoingShare_.id);
        outgoingShare_ = {};
        changed = true;
    }
    for (auto it = receivedShares_.begin(); it != receivedShares_.end();) {
        if (it->age.hasExpired(kShareLifetimeMs) || !peers_.contains(it.key())) {
            it = receivedShares_.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed) emit externalSharesChanged();
}

void RelayClient::resetExternalShares() {
    outgoingShare_ = {};
    receivedShares_.clear();
    externalSharingSupported_ = false;
    emit externalSharesChanged();
}
