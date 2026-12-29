#include "localtasksync.h"

#include "localpairing.h"
#include "privatehost.h"
#include "taskstore.h"
#include "peerhub.h"

#include <QHostAddress>
#include <QFile>
#include <QSaveFile>
#include <QDir>
#include <QStandardPaths>
#include <QFileInfo>
#include <QUuid>
#include <QCryptographicHash>
#include <QDateTime>
#include <QSettings>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QSslSocket>
#include <QUuid>
#include <algorithm>

namespace {
constexpr int frameLimit = 64 * 1024;
constexpr int longFrameLimit = 2 * 1024 * 1024; // only after mutually verified v11/v12 greeting
constexpr int pageLimit = 1024;
constexpr int rowsPerPage = 3;
constexpr int sessionMs = 25000;

bool lan(const QHostAddress &remote, const QHostAddress &local = {}) {
#ifdef NEARLINE_PAIRING_LOOPBACK_FIXTURE
    if (remote.isLoopback()) return local.isNull() || local.isLoopback();
#endif
    if (!PrivateHost::allowed(remote) || PrivateHost::vpn(remote) || remote.isLoopback()) return false;
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning)
            || flags.testFlag(QNetworkInterface::IsLoopBack) || flags.testFlag(QNetworkInterface::IsPointToPoint)) continue;
        if (iface.type() != QNetworkInterface::Ethernet && iface.type() != QNetworkInterface::Wifi) continue;
        for (const auto &e : iface.addressEntries()) {
            if (e.ip().protocol() != QAbstractSocket::IPv4Protocol || PrivateHost::vpn(e.ip()) || e.prefixLength() <= 0 ||
                remote == e.ip() || remote == e.broadcast() || (!local.isNull() && e.ip() != local)) continue;
            if (remote.isInSubnet(e.ip(), e.prefixLength())) return true;
        }
    }
    return false;
}

bool advance(const QJsonArray &rows, QString &cursor) {
    if (rows.size() > rowsPerPage) return false;
    auto last = cursor;
    for (const auto &value : rows) {
        if (!value.isObject()) return false;
        const auto id = value.toObject().value("id").toString();
        if (id.isEmpty() || id.size() > 96 || id <= last) return false;
        last = id;
    }
    cursor = last;
    return true;
}

QByteArray digest(const QJsonValue &value) {
    const auto text = value.toString().toLatin1();
    if (text.size() != 64) return {};
    const auto raw = QByteArray::fromHex(text);
    return raw.toHex() == text ? raw : QByteArray{};
}
}

LocalTaskSync::LocalTaskSync(TaskStore *store, LocalPairing *pairing, QObject *parent)
    : QObject(parent), store_(store), pairing_(pairing) {
    NearlineSecurity::configureDirectServer(server_, this);
    server_.setMaxPendingConnections(3);
    connect(&server_, &QSslServer::pendingConnectionAvailable, this, [this] {
        while (server_.hasPendingConnections()) {
            auto *socket = qobject_cast<QSslSocket *>(server_.nextPendingConnection());
            if (!socket) continue;
            if (!enabled_ || socket_) {
                socket->abort();
                socket->deleteLater();
                continue;
            }
            attach(socket, false);
            encrypted();
        }
    });
    connect(pairing_, &LocalPairing::changed, this, [this] {
        refreshAccountMembership();
        for (auto it = acks_.begin(); it != acks_.end();) {
            const auto devices = pairing_->devices();
            const bool paired = std::any_of(devices.cbegin(), devices.cend(), [&](const auto &row) {
                return row.toMap().value("device_id").toString() == it.key();
            });
            if (!paired) it = acks_.erase(it);
            else ++it;
        }
        emit deviceStatusesChanged();
        if (attachmentPending_) {
            bool current = false;
            for (const auto &row : pairing_->devices()) {
                const auto device = row.toMap();
                if (device.value("device_id").toString() == attachmentPeer_ &&
                    attachmentScopeFor(attachmentPeer_, device.value("fingerprint").toByteArray()) == attachmentRequestScope_)
                    current = true;
            }
            if (!current) {
                attachmentPending_ = false;
                attachmentError_ = tr("Attachment pairing ended");
                if (attachmentMode_) stop();
            }
        }
        if (socket_ && phase_ != Phase::Tls && !authorized()) stop();
        if (enabled_ && (pairing_->devices().isEmpty() || !server_.isListening())) tick();
    });
    connect(store_, &TaskStore::changed, this, [this] {
        emit deviceStatusesChanged();
    });
    tick_.setInterval(2600);
    connect(&tick_, &QTimer::timeout, this, &LocalTaskSync::tick);
}

LocalTaskSync::~LocalTaskSync() {
    stop();
    server_.close();
}

void LocalTaskSync::useLinkedTextHistory(PeerHub *hub) {
    if (!hub || hub_ == hub) return;
    if (hub_) disconnect(hub_, nullptr, this, nullptr);
    hub_ = hub;
    refreshAccountMembership();
    hub_->setLinkedTextHistoryEnabled(true);
    // PeerHub owns coalesced capture of durable original changes.
    // UI model notifications are not evidence of local source mutations.
}
void LocalTaskSync::refreshAccountMembership() {
    if (!hub_) return;
    QList<NearlineAccountIdentity::Pair> verified;
    for (const auto &value:pairing_->devices()) {
        const auto row=value.toMap();
        const auto id=row.value("device_id").toString();
        const auto pin=row.value("fingerprint").toByteArray();
        const auto scope=pairing_->pairingScope(id);
        if (pairing_->verifiedPeer(pin)==id && !id.isEmpty() && scope.size()==32)
            verified.append({{id,pin},row.value("device_type").toString(),scope});
    }
    const auto preferred=QSettings().value("linkedDevices/profileOwner").toString();
    hub_->setVerifiedAccountMembership(pairing_->localDeviceType(),verified,preferred);
    if (chatMode_ && !chatAccount_.isEmpty() && chatAccount_!=hub_->experimentalAccountPrincipal()) stop();
}
void LocalTaskSync::useAccountAttachmentHistory(LinkedAttachmentStore *store) {
    if(!hub_||!store)return;
    store->setEnabled(true);
    useLinkedAttachments(store,
        [this](const QString &verified,const AttachmentManifest &m){return hub_&&m.valid()&&hub_->accountAttachmentMember(verified);},
        [this](const QString &verified,const AttachmentManifest &m){return hub_?hub_->accountAttachmentSource(verified,m):QString{};},
        [this](const QString &verified,const QString &record){return hub_?hub_->accountAttachmentLookup(verified,record):AttachmentManifest{};},
        [this](const QString &verified,const AttachmentManifest &m){return hub_?hub_->accountAttachmentMetadata(verified,m):QJsonObject{};},
        [this,store](const QString &verified,const QString &scope,const AttachmentManifest &m,const QJsonObject &meta,
                     const LinkedAttachmentStore::Authorize &auth){return hub_&&hub_->materializeAccountAttachment(*store,scope,m,verified,meta,auth);});
    attachmentRequireMetadata_=true;
    hub_->setAccountAttachmentCatalogEnabled(true);
}
void LocalTaskSync::useLinkedAttachments(LinkedAttachmentStore *store, AttachmentPolicy policy, AttachmentSource source,
        AttachmentLookup lookup, AttachmentMetadata metadata, AttachmentMaterialize materialize) {
    if (socket_ && attachmentMode_) stop();
    attachmentPending_=false;attachmentComplete_=false;automaticAttachment_=false;
    attachmentCatalogs_.clear();attachmentRetry_.clear();
    yieldScope_.clear();reverseTurnScope_.clear();yieldUntil_=reverseTurnUntil_=0;
    attachments_ = store;
    attachmentRequireMetadata_=false;
    if(hub_)hub_->setAccountAttachmentCatalogEnabled(false);
    attachmentPolicy_ = std::move(policy);
    attachmentSource_ = std::move(source);
    attachmentLookup_ = std::move(lookup);
    attachmentMetadata_ = std::move(metadata);
    attachmentMaterialize_ = std::move(materialize);
}
QString LocalTaskSync::attachmentScopeFor(const QString &peer, const QByteArray &pin) const {
    const auto scope = pairing_->pairingScope(peer);
    if (scope.size() != 32 || pin.size() != 32 || pairing_->verifiedPeer(pin) != peer) return {};
    // When the account identity feature is active, require that membership
    // as well and bind the local cache to the current account principal.
    if (hub_ && !hub_->accountLinkAllowed(peer, pin, scope)) return {};
    const auto account = hub_ ? hub_->experimentalAccountPrincipal().toUtf8() : QByteArray{};
    return QString::fromLatin1(QCryptographicHash::hash(
        QByteArray("nearline-linked-attachment-v1:") + peer.toUtf8() + pin + scope + account,
        QCryptographicHash::Sha256).toHex());
}
bool LocalTaskSync::bindAttachmentRequest(const QString &peer) {
    if (!attachments_ || !attachmentPolicy_ || pairing_->pairingScope(peer).size() != 32 || attachmentPending_) return false;
    QString requestScope;
    for (const auto &row : pairing_->devices()) {
        const auto device = row.toMap();
        if (device.value("device_id").toString() == peer)
            requestScope = attachmentScopeFor(peer, device.value("fingerprint").toByteArray());
    }
    if (requestScope.isEmpty()) return false;
    attachmentPeer_ = peer;
    attachmentRequestScope_ = requestScope;
    attachmentPending_ = true;
    automaticAttachment_=false;
    attachmentComplete_ = false;
    attachmentError_.clear();
    return true;
}
bool LocalTaskSync::requestLinkedAttachment(const QString &peer, const AttachmentManifest &manifest) {
    if (attachmentRequireMetadata_ || !manifest.valid() || !attachmentPolicy_ || !attachmentPolicy_(peer, manifest) || !bindAttachmentRequest(peer))
        return false;
    pendingAttachment_ = manifest;
    pendingAttachmentRecord_.clear();
    return true;
}
bool LocalTaskSync::requestLinkedAttachmentRecord(const QString &peer, const QString &record) {
    auto exactUuid = [](const QString &id) {
        return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
    };
    if (record.size() != 73 || !exactUuid(record.left(36)) || !exactUuid(record.mid(36,36))
        || (record.back() != u'0' && record.back() != u'1') || !bindAttachmentRequest(peer)) return false;
    pendingAttachment_ = {};
    pendingAttachmentRecord_ = record;
    return true;
}
QString LocalTaskSync::verifiedLinkedAttachment() const {
    if (!attachmentComplete_ || !attachments_ || !attachmentPolicy_) return {};
    for (const auto &row : pairing_->devices()) {
        const auto device = row.toMap();
        if (device.value("device_id").toString() != attachmentPeer_) continue;
        const auto scope = attachmentScopeFor(attachmentPeer_, device.value("fingerprint").toByteArray());
        if (scope.isEmpty() || scope != attachmentRequestScope_) return {};
        return attachments_->verifiedPath(scope, pendingAttachment_, [this, scope](const QString &actual, const AttachmentManifest &m) {
            return actual == scope && attachmentPolicy_(attachmentPeer_, m);
        });
    }
    return {};
}
bool LocalTaskSync::attachmentAuthorized(const QString &scope, const AttachmentManifest &m) const {
    return attachments_ && attachmentPolicy_ && authorized() && !scope.isEmpty()
        && scope == attachmentScopeFor(peerId_, peerPin_) && attachmentPolicy_(peerId_, m);
}
namespace {
QString attachmentCatalogPath(const QString &scope) {
    const auto root=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return root.isEmpty()||scope.size()!=64||QByteArray::fromHex(scope.toLatin1()).toHex()!=scope.toLatin1()?QString{}:
        QDir(root).filePath("linked-attachment-catalog-v1/"+scope+".json");
}
bool attachmentRecordId(const QString &id){
    return id.size()==73&&QUuid(id.left(36)).toString(QUuid::WithoutBraces)==id.left(36)
        &&QUuid(id.mid(36,36)).toString(QUuid::WithoutBraces)==id.mid(36,36)
        &&!QUuid(id.left(36)).isNull()&&!QUuid(id.mid(36,36)).isNull()&&(id.back()==u'0'||id.back()==u'1');
}
}
bool LocalTaskSync::persistAttachmentCatalog(const QString &scope,const QStringList &records,const QJsonObject &retry){
    const auto path=attachmentCatalogPath(scope);
    const auto directory=QFileInfo(path).absolutePath();
    if(path.isEmpty()||!QDir().mkpath(directory)||(!QFileInfo::exists(path)&&QDir(directory).entryList({"*.json"},QDir::Files|QDir::NoSymLinks).size()>=256))return false;
    QJsonArray rows;for(const auto &r:records)rows.append(r);
    const auto bytes=QJsonDocument(QJsonObject{{"version",1},{"records",rows},{"retry",retry}}).toJson(QJsonDocument::Compact);
    QSaveFile file(path);file.setDirectWriteFallback(false);
    return bytes.size()<=128*1024&&file.open(QIODevice::WriteOnly)&&file.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner)
        &&file.write(bytes)==bytes.size()&&file.commit();
}
bool LocalTaskSync::rememberAttachmentCatalog(const QJsonObject &catalog){
    if(!inventoryMode_||!attachmentRequireMetadata_||!authorized()||catalog.size()!=2||!catalog.value("complete").isBool()
        ||!catalog.value("records").isArray()||catalog.value("records").toArray().size()>512)return false;
    const auto scope=attachmentScopeFor(peerId_,peerPin_);
    if(scope.isEmpty())return false;
    QStringList rows;QString previous;
    for(const auto &v:catalog.value("records").toArray()){
        const auto id=v.toString();if(!attachmentRecordId(id)||id<=previous)return false;rows.append(id);previous=id;
    }
    if(!catalog.value("complete").toBool()){
        if(!rows.isEmpty())return false;
        attachmentCatalogs_.remove(scope);attachmentError_=tr("Linked attachment catalog exceeds capacity");return true;
    }
    QJsonObject retry;
    QFile file(attachmentCatalogPath(scope));
    if(file.open(QIODevice::ReadOnly)&&file.size()<=128*1024){
        const auto saved=QJsonDocument::fromJson(file.readAll()).object();
        const auto old=saved.value("version").toInt()==1?saved.value("retry").toObject():QJsonObject{};
        for(const auto &r:rows){bool ok=false;const auto t=old.value(r).toString().toLongLong(&ok);
            if(ok&&t>QDateTime::currentMSecsSinceEpoch()&&t<=QDateTime::currentMSecsSinceEpoch()+600000)retry[r]=QString::number(t);}
    }
    if(!persistAttachmentCatalog(scope,rows,retry)){attachmentError_=tr("Could not save linked attachment catalog");return false;}
    attachmentCatalogs_[scope]=rows;attachmentRetry_[scope]=retry;++automaticCatalogsReceived_;return true;
}
QString LocalTaskSync::nextAutomaticAttachment(const QString &scope,const QString &origin) const {
    if(!hub_||!attachmentRequireMetadata_||scope.isEmpty())return {};
    const auto now=QDateTime::currentMSecsSinceEpoch();const auto retry=attachmentRetry_.value(scope);
    for(const auto &record:attachmentCatalogs_.value(scope))
        if(retry.value(record).toString().toLongLong()<=now&&hub_->accountAttachmentNeeds(origin,record))return record;
    return {};
}
void LocalTaskSync::deferAutomaticAttachment(){
    if(!automaticAttachment_)return;
    if(!attachmentComplete_){
        auto &retry=attachmentRetry_[attachmentRequestScope_];
        retry[pendingAttachmentRecord_]=QString::number(QDateTime::currentMSecsSinceEpoch()+60000);
        persistAttachmentCatalog(attachmentRequestScope_,attachmentCatalogs_.value(attachmentRequestScope_),retry);
    }
    attachmentPending_=false;automaticAttachment_=false;
}
void LocalTaskSync::attachmentFail(const QString &reason) {
    attachmentError_ = reason;
    if (outgoing_) attachmentPending_ = false;
    stop();
}
bool LocalTaskSync::beginAttachmentSession() {
    attachmentScope_ = attachmentScopeFor(peerId_, peerPin_);
    if (attachmentScope_.isEmpty() || !attachments_ || !authorized()) {
        attachmentFail(tr("Linked attachment requires verified access")); return false;
    }
    return true;
}
bool LocalTaskSync::materializeAttachment() {
    if (pendingAttachmentRecord_.isEmpty()) return true; // older explicit-manifest fixture
    return attachmentMaterialize_ && attachmentAuthorized(attachmentScope_, activeAttachment_)
        && attachmentMaterialize_(peerId_,attachmentScope_,activeAttachment_,activeAttachmentMetadata_,
            [this](const QString &scope, const AttachmentManifest &m) { return attachmentAuthorized(scope,m); });
}
void LocalTaskSync::attachmentRecord(const QJsonObject &object) {
    using Store = LinkedAttachmentStore;
    const auto op = object.value("op").toString();
    const auto auth = [this](const QString &scope, const AttachmentManifest &m) {
        return attachmentAuthorized(scope, m);
    };
    if (phase_ == Phase::Hello && !outgoing_) {
        const bool discover = op == "hello-attachment-by-id-2";
        if ((op != "hello-attachment-1" && !discover) || (attachmentRequireMetadata_&&!discover) || object.size() != 2
                || (discover ? (!attachmentLookup_ || !attachmentMetadata_ || !object.value("record").isString())
                             : !object.value("manifest").isObject())
                || !attachments_ || !attachmentSource_ || !beginAttachmentSession()) {
            attachmentFail(tr("Linked attachment protocol unavailable")); return;
        }
        activeAttachment_ = discover ? attachmentLookup_(peerId_, object.value("record").toString())
                                     : AttachmentManifest::parse(object.value("manifest").toObject());
        if (!activeAttachment_.valid() || (discover && activeAttachment_.id() != object.value("record").toString())
                || !attachmentAuthorized(attachmentScope_, activeAttachment_)) {
            attachmentFail(tr("Linked attachment not authorized")); return;
        }
        const auto path = attachmentSource_(peerId_, activeAttachment_);
        if (path.isEmpty() || !attachments_->openSource(attachmentScope_, activeAttachment_, path, auth)) {
            attachmentFail(tr("Original attachment unavailable or changed")); return;
        }
        attachmentOffset_ = 0;
        phase_ = Phase::Pull;
        QJsonObject ready{{"op", "attachment-ready"}};
        if (discover) {
            const auto meta = attachmentMetadata_(peerId_,activeAttachment_);
            if (!Store::validArchiveMetadata(meta,activeAttachment_) || !hub_
                    || meta.value("origin")!=hub_->localTransferIdentity()
                    || meta.value("originPin")!=QString::fromLatin1(ownPin_.toHex())
                    || meta.value("account")!=hub_->experimentalAccountPrincipal()) { attachmentFail(tr("Original attachment metadata unavailable")); return; }
            ready.insert("manifest",activeAttachment_.json());
            ready.insert("metadata",meta);
        }
        if (!write(ready)) attachmentFail(tr("Attachment reply failed"));
        return;
    }
    if (phase_ == Phase::Hello && outgoing_ && !pendingAttachmentRecord_.isEmpty() && !activeAttachment_.valid()) {
        if (op != "attachment-ready" || object.size() != 3 || !object.value("manifest").isObject()
                || !object.value("metadata").isObject()) {
            attachmentFail(tr("Attachment manifest unavailable")); return;
        }
        activeAttachment_ = AttachmentManifest::parse(object.value("manifest").toObject());
        activeAttachmentMetadata_ = object.value("metadata").toObject();
        if (!Store::validArchiveMetadata(activeAttachmentMetadata_,activeAttachment_) || !hub_
                || activeAttachmentMetadata_.value("origin")!=peerId_
                || activeAttachmentMetadata_.value("originPin")!=QString::fromLatin1(peerPin_.toHex())
                || activeAttachmentMetadata_.value("account")!=hub_->experimentalAccountPrincipal()
                || !hub_->accountAttachmentMetadataAllowed(peerId_,activeAttachment_,activeAttachmentMetadata_)
                || !attachmentMaterialize_ || activeAttachment_.id() != pendingAttachmentRecord_
                || !attachmentAuthorized(attachmentScope_, activeAttachment_)) {
            attachmentFail(tr("Attachment manifest identity mismatch")); return;
        }
        pendingAttachment_ = activeAttachment_;
        const auto status = attachments_->begin(attachmentScope_, activeAttachment_, auth);
        if (status == Store::Status::Ready) {
            if (!materializeAttachment()) { attachmentFail(tr("Could not restore chat attachment metadata")); return; }
            attachmentComplete_ = true; attachmentPending_ = false; stop(); return;
        }
        if (status != Store::Status::Receiving) { attachmentFail(tr("Attachment staging unavailable")); return; }
        phase_ = Phase::Pull;
        if (!write({{"op", "attachment-next"}, {"offset", QStringLiteral("0")}}))
            attachmentFail(tr("Attachment request failed"));
        return;
    }
    if (!attachmentAuthorized(attachmentScope_, activeAttachment_)) {
        attachmentFail(tr("Linked attachment access ended")); return;
    }
    if (phase_ == Phase::Hello && outgoing_) {
        if (op != "attachment-ready" || object.size() != 1) {
            attachmentFail(tr("Unexpected attachment reply")); return;
        }
        phase_ = Phase::Pull;
        if (!write({{"op", "attachment-next"}, {"offset", QStringLiteral("0")}}))
            attachmentFail(tr("Attachment request failed"));
        return;
    }
    if (phase_ != Phase::Pull) { attachmentFail(tr("Unexpected attachment state")); return; }
    if (!outgoing_) {
        if (attachmentDoneSent_) {
            if (op != "attachment-ack" || object.size() != 1) { attachmentFail(tr("Invalid completion")); return; }
            phase_ = Phase::Finished;
            socket_->disconnectFromHost();
            return;
        }
        if (op != "attachment-next" || object.size() != 2
                || object.value("offset").toString() != QString::number(attachmentOffset_)) {
            attachmentFail(tr("Invalid attachment offset")); return;
        }
        if (attachments_->sourceComplete()) {
            attachmentDoneSent_ = true;
            if (!write({{"op", "attachment-done"}})) attachmentFail(tr("Attachment completion failed"));
            return;
        }
        const auto bytes = attachments_->nextSourceChunk(attachmentOffset_);
        if (bytes.isEmpty() || !write({{"op", "attachment-chunk"}, {"offset", QString::number(attachmentOffset_)},
                                      {"bytes", QString::fromLatin1(bytes.toBase64())}})) {
            attachmentFail(tr("Attachment source interrupted")); return;
        }
        attachmentOffset_ += bytes.size();
        return;
    }
    if (op == "attachment-done" && object.size() == 1) {
        if (attachmentOffset_ != activeAttachment_.bytes || attachments_->finish() != Store::Status::Ready) {
            attachmentFail(tr("Attachment verification failed")); return;
        }
        if (!materializeAttachment()) { attachmentFail(tr("Could not commit chat attachment")); return; }
        attachmentPending_ = false;
        attachmentComplete_ = true;
        attachmentError_.clear();
        phase_ = Phase::Finished;
        if (!write({{"op", "attachment-ack"}})) stop();
        else socket_->disconnectFromHost();
        return;
    }
    if (op != "attachment-chunk" || object.size() != 3 ||
        object.value("offset").toString() != QString::number(attachmentOffset_)) {
        attachmentFail(tr("Unexpected attachment chunk")); return;
    }
    const auto encoded = object.value("bytes").toString().toLatin1();
    const auto bytes = QByteArray::fromBase64(encoded, QByteArray::AbortOnBase64DecodingErrors);
    if (encoded.isEmpty() || bytes.toBase64() != encoded || bytes.isEmpty() || bytes.size() > Store::ChunkBytes
            || !attachments_->append(attachmentOffset_, bytes)) {
        attachmentFail(tr("Invalid attachment bytes")); return;
    }
    ++attachmentChunksReceived_;
    attachmentOffset_ += bytes.size();
    if (!write({{"op", "attachment-next"}, {"offset", QString::number(attachmentOffset_)}}))
        attachmentFail(tr("Attachment request failed"));
}
void LocalTaskSync::setEnabled(bool enabled) {
    if (enabled_ == enabled) return;
    enabled_ = enabled;
    emit deviceStatusesChanged();
    if (!enabled) {
        tick_.stop();
        stop();
        if (server_.isListening()) {
            server_.close();
            emit portChanged();
        }
        return;
    }
    tick_.start();
    tick();
}

void LocalTaskSync::setRoutes(const QVariantList &routes) {
    const auto next = routes.mid(0, 256);
    if (routes_ == next) return;
    routes_ = next;
    emit deviceStatusesChanged();
    if (enabled_ && !socket_) QTimer::singleShot(0, this, &LocalTaskSync::tick);
}

QVariantList LocalTaskSync::deviceStatuses() const {
    QVariantList rows;
    const auto now = QDateTime::currentMSecsSinceEpoch();
    const auto localDigest = store_->nearbyDigest(true);
    for (const auto &device : pairing_->devices()) {
        const auto row = device.toMap();
        const auto id = row.value("device_id").toString();
        const auto ack = acks_.value(id);
        const auto pin = row.value("fingerprint").toByteArray();
        const bool current = ack.at && now >= ack.at && now - ack.at <= 20000;
        const bool reachable = enabled_ && std::any_of(routes_.cbegin(), routes_.cend(), [&](const auto &route) {
            return route.toMap().value("fingerprint").toByteArray() == pin;
        });
        QString status = QStringLiteral("unknown");
        if (!reachable || (current && ack.reminders && ack.digest != localDigest))
            status = QStringLiteral("pending");
        else if (current && ack.notifications == 1) status = QStringLiteral("off");
        else if (current && ack.reminders && ack.digest == localDigest && ack.notifications == 2)
            status = QStringLiteral("ready");
        rows.append(QVariantMap{{"name", row.value("device_label")}, {"status", status}});
    }
    return rows;
}

void LocalTaskSync::tick() {
    if (!enabled_) return;
    refreshAccountMembership();
    emit deviceStatusesChanged();
    if (pairing_->devices().isEmpty()) {
        stop();
        if (server_.isListening()) {
            server_.close();
            emit portChanged();
        }
        return;
    }
    if (!server_.isListening() && server_.listen(QHostAddress::AnyIPv4, 0)) emit portChanged();
    if (socket_) {
        if (age_.elapsed() >= sessionMs || (phase_ != Phase::Tls && !authorized())) stop();
        else return;
    }
    ownPin_ = NearlineSecurity::deviceFingerprint();
    if (ownPin_.size() != 32 || routes_.isEmpty()) return;
    const auto count = int(routes_.size());
    const int first = routeIndex_ % count;
    for (int i = 0; i < count; ++i) {
        const int index = (first + i) % count;
        const auto route = routes_.at(index).toMap();
        const auto pin = route.value("fingerprint").toByteArray();
        const QHostAddress address(route.value("address").toString());
        const int port = route.value("port").toInt();
        const auto pairedId=pairing_->verifiedPeer(pin);
        if(pin.size()!=32||pin==ownPin_||port<1||port>65535||pairedId.isEmpty()||!lan(address))continue;
        const auto now=QDateTime::currentMSecsSinceEpoch();
        const auto scope=attachmentScopeFor(pairedId,pin);
        const bool reverse=ownPin_>pin;
        const bool autoCap=attachmentRequireMetadata_&&(route.value("linkedTextSync").toInt()==6||route.value("linkedTextSync").toInt()==8||route.value("linkedTextSync").toInt()==10||route.value("linkedTextSync").toInt()==12||route.value("linkedTextSync").toInt()==14||(route.value("linkedTextSync").toInt()==16||route.value("linkedTextSync").toInt()==18))&&!scope.isEmpty();
        if(!reverse&&yieldScope_==scope&&now<yieldUntil_)continue;
        if(!attachmentPending_&&autoCap&&(!reverse||(reverseTurnScope_==scope&&now<reverseTurnUntil_))){
            const auto record=nextAutomaticAttachment(scope,pairedId);
            if(!record.isEmpty()&&requestLinkedAttachmentRecord(pairedId,record)){automaticAttachment_=true;}
        }
        const bool request=attachments_&&attachmentPending_&&(route.value("linkedAttachmentSync").toBool()||autoCap)
            &&pairedId==attachmentPeer_&&scope==attachmentRequestScope_;
        if(reverse&&(!request||!automaticAttachment_||reverseTurnScope_!=scope||now>=reverseTurnUntil_))continue;
        auto *socket=NearlineSecurity::newDirectSocket(this,pin);
        if(!socket)continue;
        routeIndex_=(index+1)%count;expectedPin_=pin;
        attachmentMode_=request;
        if(reverse){reverseTurnUntil_=0;reverseTurnScope_.clear();}
        chatMode_=!attachmentMode_&&hub_&&route.value("linkedTextSync").toBool()&&nextChat_.value(pin,true)
            &&hub_->accountLinkAllowed(pairedId,pin,pairing_->pairingScope(pairedId));
        inventoryMode_=chatMode_&&autoCap;
        memberMode_=chatMode_&&hub_->accountMemberEvidenceEnabled()&&route.value("linkedMemberEvidenceVerified").toBool()&&(route.value("linkedTextSync").toInt()==17||route.value("linkedTextSync").toInt()==18);
        replyMode_=chatMode_&&(route.value("linkedTextSync").toInt()>=15&&route.value("linkedTextSync").toInt()<=18);
        mutationMode_=replyMode_||(chatMode_&&(route.value("linkedTextSync").toInt()==13||route.value("linkedTextSync").toInt()==14));
        longMode_=mutationMode_||(chatMode_&&(route.value("linkedTextSync").toInt()==11||route.value("linkedTextSync").toInt()==12));
        pinMode_=longMode_||(chatMode_&&(route.value("linkedTextSync").toInt()==9||route.value("linkedTextSync").toInt()==10));
        reactionMode_=pinMode_||(chatMode_&&(route.value("linkedTextSync").toInt()==7||route.value("linkedTextSync").toInt()==8));
        sendMode_=chatMode_&&(reactionMode_||route.value("linkedTextSync").toInt()==5||route.value("linkedTextSync").toInt()==6);
        actionMode_=sendMode_||(chatMode_&&route.value("linkedTextSync").toInt()==4);
        nextChat_[pin] = !nextChat_.value(pin, true);
        reminders_ = route.value("reminders").toBool();
        notificationProtocol_ = reminders_ && route.value("taskStatus").toBool();
        attach(socket, true);
        socket->connectToHostEncrypted(address.toString(), quint16(port));
        return;
    }
}

void LocalTaskSync::attach(QSslSocket *socket, bool outgoing) {
    socket_ = socket;
    socket->setParent(this);
    socket->setReadBufferSize(frameLimit + 1);
    phase_ = Phase::Tls;
    outgoing_ = outgoing;
    age_.start();
    if (outgoing) connect(socket, &QSslSocket::encrypted, this, &LocalTaskSync::encrypted);
    connect(socket, &QSslSocket::readyRead, this, &LocalTaskSync::read);
    connect(socket, &QSslSocket::disconnected, this, &LocalTaskSync::stop);
    connect(socket, &QSslSocket::errorOccurred, this, &LocalTaskSync::stop);
}

void LocalTaskSync::encrypted() {
    if (!socket_ || !socket_->isEncrypted() || !lan(socket_->peerAddress(), socket_->localAddress())
        || !NearlineSecurity::validLocalCertificate(socket_->peerCertificate())
        || (outgoing_ && !socket_->property("nearlineTlsVerified").toBool())) {
        stop();
        return;
    }
    ownPin_ = NearlineSecurity::deviceFingerprint();
    peerPin_ = NearlineSecurity::fingerprint(socket_->peerCertificate());
    peerId_ = pairing_->verifiedPeer(peerPin_);
    if (ownPin_.size() != 32 || peerPin_.size() != 32 || ownPin_ == peerPin_ || peerId_.isEmpty()
        || (outgoing_ && (peerPin_ != expectedPin_ || (ownPin_ > peerPin_ && (!attachmentMode_||!automaticAttachment_))))) {
        stop();
        return;
    }
    reverseIncoming_=!outgoing_&&peerPin_>ownPin_;
    if(reverseIncoming_){
        const auto scope=attachmentScopeFor(peerId_,peerPin_);
        if(!attachmentRequireMetadata_||scope.isEmpty()||scope!=yieldScope_||QDateTime::currentMSecsSinceEpoch()>=yieldUntil_){stop();return;}
        yieldScope_.clear();yieldUntil_=0;
    }
    phase_ = Phase::Hello;
    if (outgoing_) {
        if (attachmentMode_) {
            if (!beginAttachmentSession()) return;
            if (attachmentScope_ != attachmentRequestScope_) { attachmentFail(tr("Attachment pairing changed")); return; }
            activeAttachment_ = pendingAttachment_;
            if (!pendingAttachmentRecord_.isEmpty()) {
                activeAttachment_ = {};
                attachmentOffset_ = 0;
                if (!write({{"op", "hello-attachment-by-id-2"}, {"record", pendingAttachmentRecord_}}))
                    attachmentFail(tr("Attachment manifest request failed"));
                else if(automaticAttachment_)++automaticAttachmentRequests_;
                return;
            }
            const auto auth = [this](const QString &scope, const AttachmentManifest &m) {
                return attachmentAuthorized(scope, m);
            };
            const auto status = attachments_->begin(attachmentScope_, activeAttachment_, auth);
            if (status == LinkedAttachmentStore::Status::Ready) {
                attachmentComplete_ = true; attachmentPending_ = false; stop(); return;
            }
            if (status != LinkedAttachmentStore::Status::Receiving ||
                !write({{"op", "hello-attachment-1"}, {"manifest", activeAttachment_.json()}})) {
                attachmentFail(tr("Attachment staging or request failed")); return;
            }
            attachmentOffset_ = 0;
            return;
        }
        if (chatMode_) {
            if (!prepareChatJournal()) return;
            QJsonObject greeting{{"op", chatGreeting(false)}, {"account",chatAccount_}, {"head", LinkedTextJournal::cursor(localHead_)},
                        {"have", LinkedTextJournal::cursor(localHave_)}};
            if(actionMode_){pendingReadIntent_=longMode_?QJsonObject{}:hub_->nextAccountRead(peerId_,peerPin_,pairing_->pairingScope(peerId_),sendMode_,reactionMode_,pinMode_);greeting["intent"]=pendingReadIntent_;}
            if(inventoryMode_)greeting["catalog"]=hub_->accountAttachmentCatalog(peerId_);
            if(memberMode_)greeting["membership"]=hub_->accountMembershipOffer(peerId_,peerPin_,pairing_->pairingScope(peerId_));
            if (!write(greeting)) chatFail(tr("Could not send linked history greeting"));
            return;
        }
        QJsonObject greeting{{"op", "hello"}, {"digest", QString::fromLatin1(store_->nearbyDigest(reminders_).toHex())}};
        if (reminders_) greeting.insert("reminders", true);
        if (notificationProtocol_) greeting.insert("notifications", notificationState_);
        if (!write(greeting)) { stop(); return; }
    }
    read();
}

bool LocalTaskSync::authorized() const {
    return enabled_ && socket_ && socket_->isEncrypted() && !peerId_.isEmpty()
        && pairing_->verifiedPeer(peerPin_) == peerId_
        && (!chatMode_ || (hub_ && hub_->accountLinkAllowed(peerId_,peerPin_,pairing_->pairingScope(peerId_))
             && (chatAccount_.isEmpty() || chatAccount_ == hub_->experimentalAccountPrincipal())));
}

int LocalTaskSync::currentFrameLimit() const { return longFrameReady_?longFrameLimit:frameLimit; }
QString LocalTaskSync::chatGreeting(bool reply) const {
    const QString base=memberMode_?(inventoryMode_?"hello-chat-18":"hello-chat-17"):replyMode_?(inventoryMode_?"hello-chat-16":"hello-chat-15"):mutationMode_?(inventoryMode_?"hello-chat-14":"hello-chat-13"):longMode_?(inventoryMode_?"hello-chat-12":"hello-chat-11"):
        pinMode_?(inventoryMode_?"hello-chat-10":"hello-chat-9"):reactionMode_?(inventoryMode_?"hello-chat-8":"hello-chat-7"):
        inventoryMode_?"hello-chat-6":sendMode_?"hello-chat-5":actionMode_?"hello-chat-4":"hello-chat-3";
    return reply?base+"-reply":base;
}
bool LocalTaskSync::write(const QJsonObject &object) {
    if (!authorized()) return false;
    auto data = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (data.size() >= currentFrameLimit() || socket_->bytesToWrite() > currentFrameLimit()) return false;
    data += '\n';
    return socket_->write(data) == data.size();
}

void LocalTaskSync::read() {
    if (phase_ == Phase::Tls) return;
    while (socket_) {
        if (!authorized() || age_.elapsed() >= sessionMs) { stop(); return; }
        if (!socket_->canReadLine()) {
            if (socket_->bytesAvailable() >= currentFrameLimit()) stop();
            return;
        }
        const auto data = socket_->readLine(currentFrameLimit() + 1);
        if (data.isEmpty() || data.size() > currentFrameLimit() || !data.endsWith('\n')) { stop(); return; }
        const auto doc = QJsonDocument::fromJson(data);
        if (!doc.isObject()) { stop(); return; }
        record(doc.object());
    }
}

void LocalTaskSync::record(const QJsonObject &object) {
    const auto op = object.value("op").toString();
    if(reverseIncoming_&&phase_==Phase::Hello&&op!="hello-attachment-by-id-2"){stop();return;}
    if (attachmentMode_ || (phase_ == Phase::Hello && (op == "hello-attachment-1" || op == "hello-attachment-by-id-2"))) {
        attachmentMode_ = true;
        attachmentRecord(object);
        return;
    }
    if (phase_ == Phase::Hello) {
        if (chatMode_ || op == "hello-chat-3" || op == "hello-chat-4" || op == "hello-chat-5" || op == "hello-chat-6" || op=="hello-chat-7" || op=="hello-chat-8" || op=="hello-chat-9" || op=="hello-chat-10" || op=="hello-chat-11" || op=="hello-chat-12" || op=="hello-chat-13" || op=="hello-chat-14" || op=="hello-chat-15" || op=="hello-chat-16" || op=="hello-chat-17" || op=="hello-chat-18") {
            if(!outgoing_){memberMode_=op=="hello-chat-17"||op=="hello-chat-18";replyMode_=memberMode_||op=="hello-chat-15"||op=="hello-chat-16";mutationMode_=replyMode_||op=="hello-chat-13"||op=="hello-chat-14";longMode_=mutationMode_||op=="hello-chat-11"||op=="hello-chat-12";pinMode_=longMode_||op=="hello-chat-9"||op=="hello-chat-10";reactionMode_=pinMode_||op=="hello-chat-7"||op=="hello-chat-8";inventoryMode_=op=="hello-chat-6"||op=="hello-chat-8"||op=="hello-chat-10"||op=="hello-chat-12"||op=="hello-chat-14"||op=="hello-chat-16"||op=="hello-chat-18";
                sendMode_=reactionMode_||inventoryMode_||op=="hello-chat-5";actionMode_=sendMode_||op=="hello-chat-4";}
            const QString expected=chatGreeting(outgoing_);
            if (!hub_ || object.size() != 4+(memberMode_?1:0)+(actionMode_?(outgoing_?2:1):0)+(inventoryMode_?(outgoing_?2:1):0) || op != expected
                ||(memberMode_&&(!hub_->accountMemberEvidenceEnabled()||!object.value("membership").isObject()))
                ||(inventoryMode_&&(!attachmentRequireMetadata_||!object.value("catalog").isObject()||(outgoing_&&!object.value("needReverse").isBool())))
                ||(actionMode_&&(!object.value("intent").isObject()||(outgoing_&&!object.value("receipt").isObject())))) {
                chatFail(tr("Linked history not enabled or incompatible")); return;
            }
            chatMode_ = true;
            if (!outgoing_ && !prepareChatJournal()) return;
            if (object.value("account").toString()!=chatAccount_) {
                chatFail(tr("Linked history account identity differs")); return;
            }
            if(memberMode_&&!hub_->receiveAccountMembershipOffer(object.value("membership").toObject(),peerId_,peerPin_,pairing_->pairingScope(peerId_))){chatFail(tr("Invalid grouping membership evidence"));return;}
            remoteHead_ = LinkedTextJournal::sequence(object.value("head").toString());
            remoteHave_ = LinkedTextJournal::sequence(object.value("have").toString());
            if (remoteHead_ < localHave_ || remoteHave_ < 0 || remoteHave_ > localHead_) {
                chatFail(tr("Linked history checkpoint is ahead of the source; recovery required")); return;
            }
            if(inventoryMode_&&!rememberAttachmentCatalog(object.value("catalog").toObject())){chatFail(tr("Invalid linked attachment catalog"));return;}
            if(longMode_){
                // Greeting stays at 64KiB. No large body accepted until both
                // identities and account/checkpoint scope were validated.
                if(!object.value("intent").toObject().isEmpty()||(outgoing_&&!object.value("receipt").toObject().isEmpty())){chatFail(tr("Unexpected long-history greeting body"));return;}
                if(!outgoing_){
                    QJsonObject reply{{"op",chatGreeting(true)},{"account",chatAccount_},{"head",LinkedTextJournal::cursor(localHead_)},
                        {"have",LinkedTextJournal::cursor(localHave_)},{"intent",QJsonObject{}},{"receipt",QJsonObject{}}};
                    if(memberMode_)reply["membership"]=hub_->accountMembershipOffer(peerId_,peerPin_,pairing_->pairingScope(peerId_));
                    if(inventoryMode_){reply["catalog"]=hub_->accountAttachmentCatalog(peerId_);reply["needReverse"]=!nextAutomaticAttachment(attachmentScopeFor(peerId_,peerPin_),peerId_).isEmpty();}
                    if(!write(reply)){stop();return;}
                }else if(inventoryMode_)longNeedReverse_=object.value("needReverse").toBool();
                longFrameReady_=true;socket_->setReadBufferSize(longFrameLimit+1);phase_=Phase::Actions;
                if(outgoing_){
                    pendingReadIntent_=hub_->nextAccountRead(peerId_,peerPin_,pairing_->pairingScope(peerId_),true,true,true,true,mutationMode_,replyMode_);
                    if(!write({{"op","long-action"},{"intent",pendingReadIntent_}}))stop();
                }
                return;
            }
            if(actionMode_){
                const auto scope=pairing_->pairingScope(peerId_);
                if(outgoing_&&!hub_->confirmAccountRead(pendingReadIntent_,object.value("receipt").toObject(),peerId_,peerPin_,scope,sendMode_,reactionMode_,pinMode_)){
                    chatFail(tr("Invalid linked action receipt"));return;
                }
                const auto intent=object.value("intent").toObject();
                const auto receipt=hub_->acceptAccountRead(intent,peerId_,peerPin_,scope,sendMode_,reactionMode_,pinMode_);
                if(!intent.isEmpty()&&receipt.isEmpty()){chatFail(tr("Invalid linked action intent"));return;}
                if(!outgoing_){
                    pendingReadIntent_=hub_->nextAccountRead(peerId_,peerPin_,scope,sendMode_,reactionMode_,pinMode_);
                    QJsonObject reply{{"op",pinMode_?(inventoryMode_?"hello-chat-10-reply":"hello-chat-9-reply"):reactionMode_?(inventoryMode_?"hello-chat-8-reply":"hello-chat-7-reply"):inventoryMode_?"hello-chat-6-reply":sendMode_?"hello-chat-5-reply":"hello-chat-4-reply"},{"account",chatAccount_},{"head",LinkedTextJournal::cursor(localHead_)},
                        {"have",LinkedTextJournal::cursor(localHave_)},{"intent",pendingReadIntent_},{"receipt",receipt}};
                    if(inventoryMode_){reply["catalog"]=hub_->accountAttachmentCatalog(peerId_);reply["needReverse"]=!nextAutomaticAttachment(attachmentScopeFor(peerId_,peerPin_),peerId_).isEmpty();}
                    if(!write(reply)){stop();return;}
                    phase_=Phase::Actions;return;
                }
                QJsonObject ack{{"op","action-ack"},{"receipt",receipt}};
                if(inventoryMode_){
                    const auto catalogScope=attachmentScopeFor(peerId_,peerPin_);
                    const bool turn=object.value("needReverse").toBool()&&nextAutomaticAttachment(catalogScope,peerId_).isEmpty();
                    ack["reverseTurn"]=turn;
                    if(turn){yieldScope_=catalogScope;yieldUntil_=QDateTime::currentMSecsSinceEpoch()+9000;}
                }
                if(!write(ack)){stop();return;}
                finishChatGreeting();return;
            }
            if (!outgoing_ && !write({{"op", "hello-chat-3-reply"}, {"account",chatAccount_}, {"head", LinkedTextJournal::cursor(localHead_)},
                                     {"have", LinkedTextJournal::cursor(localHave_)}})) {
                chatFail(tr("Could not reply to linked history greeting")); return;
            }
            finishChatGreeting();return;
        }
        const auto peerDigest = digest(object.value("digest"));
        const bool remoteReminder = object.value("reminders") == QJsonValue(true);
        const bool hasStatus = object.contains("notifications");
        const int remoteNotifications = object.value("notifications").toInt(-1);
        if ((hasStatus && (!remoteReminder || remoteNotifications < 0 || remoteNotifications > 2))
            || object.size() != (remoteReminder ? 3 : 2) + int(hasStatus) || (!remoteReminder && object.contains("reminders"))
            || op != (outgoing_ ? "hello-reply" : "hello") || peerDigest.size() != 32
            || (outgoing_ && (remoteReminder != reminders_ || hasStatus != notificationProtocol_))) { stop(); return; }
        reminders_ = remoteReminder;
        const auto localDigest = store_->nearbyDigest(reminders_);
        const bool same = peerDigest == localDigest;
        acks_[peerId_] = {peerDigest, QDateTime::currentMSecsSinceEpoch(),
                         hasStatus ? remoteNotifications : 0, remoteReminder};
        emit deviceStatusesChanged();
        if (!outgoing_) {
            QJsonObject greeting{{"op", "hello-reply"}, {"digest", QString::fromLatin1(localDigest.toHex())}};
            if (reminders_) greeting.insert("reminders", true);
            if (hasStatus) greeting.insert("notifications", notificationState_);
            if (!write(greeting)) { stop(); return; }
        }
        phase_ = same ? Phase::Finished : Phase::Push;
        if (same && outgoing_) {
            socket_->disconnectFromHost();
        } else if (!same && outgoing_) sendPush();
        return;
    }
    if(phase_==Phase::Actions&&longMode_){
        const auto scope=pairing_->pairingScope(peerId_);
        if(op=="long-action"&&!outgoing_&&!longActionReceived_){
            if(object.size()!=2||!object.value("intent").isObject()){stop();return;}
            const auto intent=object.value("intent").toObject();
            const auto receipt=hub_->acceptAccountRead(intent,peerId_,peerPin_,scope,true,true,true,true,mutationMode_,replyMode_);
            if(!intent.isEmpty()&&receipt.isEmpty()){chatFail(tr("Invalid long action intent"));return;}
            pendingReadIntent_=hub_->nextAccountRead(peerId_,peerPin_,scope,true,true,true,true,mutationMode_,replyMode_);
            longActionReceived_=true;
            if(!write({{"op","long-action-reply"},{"intent",pendingReadIntent_},{"receipt",receipt}}))stop();
            return;
        }
        if(op=="long-action-reply"&&outgoing_){
            if(object.size()!=3||!object.value("intent").isObject()||!object.value("receipt").isObject()||
                !hub_->confirmAccountRead(pendingReadIntent_,object.value("receipt").toObject(),peerId_,peerPin_,scope,true,true,true,true,mutationMode_,replyMode_)){stop();return;}
            const auto intent=object.value("intent").toObject();
            const auto receipt=hub_->acceptAccountRead(intent,peerId_,peerPin_,scope,true,true,true,true,mutationMode_,replyMode_);
            if(!intent.isEmpty()&&receipt.isEmpty()){stop();return;}
            QJsonObject ack{{"op","long-action-ack"},{"receipt",receipt}};
            if(inventoryMode_){const auto catalogScope=attachmentScopeFor(peerId_,peerPin_);
                const bool turn=longNeedReverse_&&nextAutomaticAttachment(catalogScope,peerId_).isEmpty();ack["reverseTurn"]=turn;
                if(turn){yieldScope_=catalogScope;yieldUntil_=QDateTime::currentMSecsSinceEpoch()+9000;}}
            if(!write(ack)){stop();return;}finishChatGreeting();return;
        }
        if(op=="long-action-ack"&&!outgoing_&&longActionReceived_){
            if(object.size()!=(inventoryMode_?3:2)||!object.value("receipt").isObject()||(inventoryMode_&&!object.value("reverseTurn").isBool())
                ||!hub_->confirmAccountRead(pendingReadIntent_,object.value("receipt").toObject(),peerId_,peerPin_,scope,true,true,true,true,mutationMode_,replyMode_)){stop();return;}
            if(inventoryMode_&&object.value("reverseTurn").toBool()){reverseTurnScope_=attachmentScopeFor(peerId_,peerPin_);reverseTurnUntil_=QDateTime::currentMSecsSinceEpoch()+8500;QTimer::singleShot(500,this,&LocalTaskSync::tick);}
            finishChatGreeting();return;
        }
        stop();return;
    }
    if(phase_==Phase::Actions){
        if(outgoing_||op!="action-ack"||object.size()!=(inventoryMode_?3:2)||!object.value("receipt").isObject()||!hub_
            ||(inventoryMode_&&!object.value("reverseTurn").isBool())
            ||!hub_->confirmAccountRead(pendingReadIntent_,object.value("receipt").toObject(),peerId_,peerPin_,pairing_->pairingScope(peerId_),sendMode_,reactionMode_,pinMode_)){stop();return;}
        if(inventoryMode_&&object.value("reverseTurn").toBool()){
            reverseTurnScope_=attachmentScopeFor(peerId_,peerPin_);reverseTurnUntil_=QDateTime::currentMSecsSinceEpoch()+8500;
            QTimer::singleShot(500,this,&LocalTaskSync::tick);
        }
        finishChatGreeting();return;
    }
    if (phase_ == Phase::Push) {
        if (outgoing_) {
            if (op != "ack" || object.size() != 1) { stop(); return; }
            if (!pushEnded_) { sendPush(); return; }
            phase_ = Phase::Pull;
            cursor_ = chatMode_ ? LinkedTextJournal::cursor(localHave_) : QString{};
            pages_ = 0;
            if (!write({{"op", "pull"}, {"after", cursor_}})) stop();
        } else {
            const auto v = object.value("rows");
            const auto rows = v.toArray();
            if (op != "push" || object.size() != 2 || !v.isArray() || ++pages_ > pageLimit
                || !advancePage(rows, false) || (!rows.isEmpty() && !importRows(rows))) { stop(); return; }
            if (!write({{"op", "ack"}})) { stop(); return; }
            if (rows.isEmpty()) {
                phase_ = Phase::Pull;
                cursor_ = chatMode_ ? LinkedTextJournal::cursor(remoteHave_) : QString{};
                pages_ = 0;
            }
        }
        return;
    }
    if (phase_ == Phase::Pull) {
        if (++pages_ > pageLimit) { stop(); return; }
        if (outgoing_) {
            const auto v = object.value("rows");
            const auto rows = v.toArray();
            if (op != "page" || object.size() != 2 || !v.isArray() || !advancePage(rows, false)
                || (!rows.isEmpty() && !importRows(rows))) { stop(); return; }
            if (rows.isEmpty()) {
                if (chatMode_) chatError_.clear();
                phase_ = Phase::Finished;
                socket_->disconnectFromHost();
            } else if (!write({{"op", "pull"}, {"after", cursor_}})) stop();
        } else {
            const auto after = object.value("after");
            if (op != "pull" || object.size() != 2 || !after.isString() || after.toString() != cursor_) {
                stop();
                return;
            }
            const auto rows = exportRows();
            if (!advancePage(rows, true) || !sendPage("page", rows)) { stop(); return; }
            if (rows.isEmpty()) { phase_ = Phase::Finished; if (chatMode_) chatError_.clear(); }
        }
        return;
    }
    stop();
}

void LocalTaskSync::finishChatGreeting(){
    const bool same=remoteHave_==localHead_&&localHave_==remoteHead_;
    if(same){++unchangedChatSessions_;chatError_.clear();}
    phase_=same?Phase::Finished:Phase::Push;
    cursor_=LinkedTextJournal::cursor(outgoing_?remoteHave_:localHave_);
    if(same&&outgoing_)socket_->disconnectFromHost();
    else if(!same&&outgoing_)sendPush();
}
void LocalTaskSync::chatFail(const QString &reason) {
    chatError_ = reason;
    stop();
}
bool LocalTaskSync::prepareChatJournal() {
    // Bind durable receive position to certificate identity and the saved
    // reciprocal pairing scope; a re-pair starts a new checkpoint.
    const auto scope = pairing_->pairingScope(peerId_);
    if (!hub_ || scope.size() != 32 || !authorized()) {
        chatFail(tr("Linked history requires a verified pairing scope")); return false;
    }
    chatAccount_=hub_->experimentalAccountPrincipal();
    if (chatAccount_.isEmpty() || !hub_->accountLinkAllowed(peerId_,peerPin_,scope)) {
        chatFail(tr("Linked history peer is not part of this verified account")); return false;
    }
    chatScope_ = QString::fromLatin1(QCryptographicHash::hash(
        QByteArray(replyMode_?"nearline-linked-text-reply-v1:":longMode_?"nearline-linked-text-long-v1:":pinMode_?"nearline-linked-text-pin-v1:":reactionMode_?"nearline-linked-text-reaction-v1:":"nearline-linked-text-v3:") + chatAccount_.toLatin1() + peerId_.toUtf8() + peerPin_ + scope,
        QCryptographicHash::Sha256).toHex());
    if(!hub_->refreshLinkedTextJournal(replyMode_?15:longMode_?11:pinMode_?9:reactionMode_?7:3)){chatFail(hub_->linkedTextJournalError(reactionMode_,pinMode_,longMode_,replyMode_));return false;}
    localHead_ = hub_->linkedTextJournalHead(reactionMode_,pinMode_,longMode_,replyMode_);
    localHave_ = hub_->linkedTextCheckpoint(chatScope_,reactionMode_,pinMode_,longMode_,replyMode_);
    if (localHead_ < 0 || localHave_ < 0) {
        chatFail(hub_->linkedTextJournalError(reactionMode_,pinMode_,longMode_,replyMode_)); return false;
    }
    return true;
}
bool LocalTaskSync::advancePage(const QJsonArray &rows, bool sending) {
    if (!chatMode_) return advance(rows, cursor_);
    auto n = LinkedTextJournal::sequence(cursor_);
    const auto head = sending ? localHead_ : remoteHead_;
    if (n < 0 || rows.size() > rowsPerPage || n > head || (rows.isEmpty() && n != head)) {
        chatError_ = tr("Linked history page ended before its checkpoint"); return false;
    }
    for (const auto &row : rows)
        if (!row.isObject() || LinkedTextJournal::sequence(row.toObject().value("id").toString()) != ++n || n > head) {
            chatError_ = tr("Linked history operation gap"); return false;
        }
    cursor_ = LinkedTextJournal::cursor(n);
    return true;
}
QJsonArray LocalTaskSync::exportRows() const {
    if(!chatMode_)return store_->exportNearby(cursor_,rowsPerPage,reminders_);
    auto rows=hub_->linkedTextOperationPage(LinkedTextJournal::sequence(cursor_),localHead_,rowsPerPage,reactionMode_,pinMode_,longMode_,replyMode_);
    if(longMode_)while(rows.size()>1&&QJsonDocument(QJsonObject{{"op","page"},{"rows",rows}}).toJson(QJsonDocument::Compact).size()>=longFrameLimit-1)
        rows.removeLast();
    return rows;
}
bool LocalTaskSync::importRows(const QJsonArray &rows) {
    if (!chatMode_) return store_->importNearby(rows, reminders_);
    if (!hub_->receiveLinkedTextOperations(chatScope_, rows, peerId_,reactionMode_,pinMode_,longMode_,replyMode_)) {
        chatError_ = hub_->linkedTextJournalError(reactionMode_,pinMode_,longMode_,replyMode_);
        return false;
    }
    chatRowsReceived_ += rows.size();
    return true;
}
bool LocalTaskSync::sendPage(const QString &op, const QJsonArray &rows) {
    if (!write({{"op", op}, {"rows", rows}})) return false;
    if (chatMode_) chatRowsSent_ += rows.size();
    return true;
}
void LocalTaskSync::sendPush() {
    if (++pages_ > pageLimit) { stop(); return; }
    const auto rows = exportRows();
    if (!advancePage(rows, true)) { stop(); return; }
    pushEnded_ = rows.isEmpty();
    if (!sendPage("push", rows)) stop();
}

void LocalTaskSync::stop() {
    if (auto *socket = socket_.data()) {
        socket_.clear();
        socket->disconnect(this);
        socket->abort();
        socket->deleteLater();
    }
    if(attachmentMode_&&outgoing_&&automaticAttachment_)deferAutomaticAttachment();
    if (attachmentMode_ && attachments_) {
        attachments_->abort();
        attachments_->closeSource();
    }
    attachmentMode_ = attachmentDoneSent_ = false;
    attachmentOffset_ = 0;
    attachmentScope_.clear();
    activeAttachment_ = {};
    activeAttachmentMetadata_ = {};
    phase_ = Phase::Idle;
    outgoing_ = pushEnded_ = reminders_ = notificationProtocol_ = chatMode_ = false;
    memberMode_=false;actionMode_=false;sendMode_=false;reactionMode_=false;pinMode_=false;replyMode_=false;mutationMode_=false;longMode_=longFrameReady_=longNeedReverse_=longActionReceived_=false;inventoryMode_=false;reverseIncoming_=false;pendingReadIntent_={};
    chatScope_.clear();
    chatAccount_.clear();
    localHead_ = localHave_ = remoteHead_ = remoteHave_ = -1;
    pages_ = 0;
    expectedPin_.clear();
    ownPin_.clear();
    peerPin_.clear();
    peerId_.clear();
    cursor_.clear();
}
