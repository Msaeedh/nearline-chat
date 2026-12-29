#include "linkedattachmentstore.h"
#include <QDir>
#include <QDateTime>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>
#include <QUuid>

namespace {
bool uuid(const QString &s) {
    return s.size() == 36 && !QUuid(s).isNull()
        && QUuid(s).toString(QUuid::WithoutBraces).compare(s, Qt::CaseSensitive) == 0;
}
bool scopeValid(const QString &s) {
    static const QRegularExpression hex(QStringLiteral("^[a-f0-9]{64}$"));
    return hex.match(s).hasMatch();
}
bool safeName(const QString &s) {
    if (s.isEmpty() || s == "." || s == ".." || s.size() > 255 || s.toUtf8().size() > 512) return false;
    for (QChar ch : s)
        if (ch.isNull() || ch.category() == QChar::Other_Control || ch == '/' || ch == '\\' || ch == ':') return false;
    return true;
}
bool plainFile(const QString &path) {
    const QFileInfo f(path);
    return f.isFile() && !f.isSymLink();
}
}

bool LinkedAttachmentStore::Manifest::valid(qint64 limit) const {
    return uuid(peer) && uuid(message) && (kind == "file" || kind == "voice") && safeName(name)
        && bytes >= 0 && bytes <= limit && sha256.size() == 32;
}
QString LinkedAttachmentStore::Manifest::id() const {
    return peer + message + (outgoing ? "1" : "0");
}
QJsonObject LinkedAttachmentStore::Manifest::json() const {
    return {{"peer", peer}, {"message", message}, {"id", id()}, {"kind", kind}, {"name", name},
            {"outgoing", outgoing}, {"bytes", QString::number(bytes)}, {"sha256", QString::fromLatin1(sha256.toHex())}};
}
LinkedAttachmentStore::Manifest LinkedAttachmentStore::Manifest::parse(const QJsonObject &o, qint64 limit) {
    Manifest m;
    if (o.size() != 8 || !o.value("outgoing").isBool()) return {};
    m.peer = o.value("peer").toString(); m.message = o.value("message").toString();
    m.kind = o.value("kind").toString(); m.name = o.value("name").toString();
    m.outgoing = o.value("outgoing").toBool();
    bool ok = false;
    const auto size = o.value("bytes").toString();
    m.bytes = size.toLongLong(&ok);
    const auto hash = o.value("sha256").toString().toLatin1();
    m.sha256 = QByteArray::fromHex(hash);
    if (!ok || QString::number(m.bytes) != size || m.sha256.toHex() != hash
            || m.id() != o.value("id").toString() || !m.valid(limit)) return {};
    return m;
}
bool LinkedAttachmentStore::validArchiveMetadata(const QJsonObject &meta,const Manifest &m) {
    const auto origin=meta.value("origin").toString(), owner=meta.value("ownerId").toString();
    const auto originPin=meta.value("originPin").toString(), peerPin=meta.value("peerPin").toString(), ownerPin=meta.value("ownerPin").toString();
    const auto name=meta.value("peerName").toString();
    bool ok=false;const auto at=meta.value("at").toString().toLongLong(&ok);
    return m.valid()&&meta.size()==9&&meta.value("peerName").isString()&&!name.isEmpty()&&name.size()<=80
        &&meta.value("at").isString()&&ok&&QString::number(at)==meta.value("at").toString()
        &&at>=0&&at<=QDateTime::currentMSecsSinceEpoch()+86400000LL&&meta.value("read").isBool()
        &&uuid(origin)&&origin!=m.peer&&scopeValid(originPin)&&scopeValid(peerPin)&&originPin!=peerPin
        &&scopeValid(meta.value("account").toString())&&meta.value("ownerId").isString()&&meta.value("ownerPin").isString()
        &&((owner.isEmpty()&&ownerPin.isEmpty())||(uuid(owner)&&owner!=m.peer&&owner!=origin&&scopeValid(ownerPin)&&ownerPin!=peerPin&&ownerPin!=originPin));
}
LinkedAttachmentStore::LinkedAttachmentStore(QString root, qint64 fileLimit, qint64 quota)
    : root_(root.isEmpty() ? QString{} : QDir(root).absolutePath()), limit_(fileLimit), quota_(quota) {}
LinkedAttachmentStore::~LinkedAttachmentStore() { abort(); closeSource(); }
void LinkedAttachmentStore::setEnabled(bool enabled) {
    enabled_ = enabled;
    if (!enabled) { abort(); closeSource(); }
}
QString LinkedAttachmentStore::pathFor(const QString &scope, const Manifest &m) const {
    if (root_.isEmpty() || !scopeValid(scope) || !m.valid(limit_)) return {};
    // User-controlled names never enter a storage path. Separate every
    // certificate-bound scope and stable record, even when hashes coincide.
    const auto dir = QDir(root_).filePath(scope);
    if (QFileInfo(root_).isSymLink() || QFileInfo(dir).isSymLink()) return {};
    const auto key = QCryptographicHash::hash(m.id().toLatin1(), QCryptographicHash::Sha256).toHex();
    return QDir(dir).filePath(QString::fromLatin1(key) + ".payload");
}
bool LinkedAttachmentStore::permitted(const QString &scope, const Manifest &m, const Authorize &auth) const {
    return enabled_ && scopeValid(scope) && m.valid(limit_) && auth && auth(scope, m);
}
QByteArray LinkedAttachmentStore::hashFile(const QString &path, qint64 bytes) {
    if (!plainFile(path)) return {};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() != bytes) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 count = 0;
    while (count < bytes) {
        const auto data = f.read(qMin<qint64>(ChunkBytes, bytes - count));
        if (data.isEmpty()) return {};
        count += data.size();
        hash.addData(data);
    }
    if (!f.atEnd() || f.size() != bytes) return {};
    return hash.result();
}
LinkedAttachmentStore::Manifest LinkedAttachmentStore::describeLocalArchive(Manifest m, const QString &path, qint64 limit) {
    if (!plainFile(path)) return {};
    m.bytes = QFileInfo(path).size();
    if (m.bytes < 0 || m.bytes > limit) return {};
    m.sha256 = hashFile(path, m.bytes);
    return m.valid(limit) ? m : Manifest{};
}
LinkedAttachmentStore::Status LinkedAttachmentStore::status(const QString &scope, const Manifest &m, const Authorize &auth) const {
    if (!enabled_) return Status::Disabled;
    if (!m.valid(limit_)) return Status::Unsupported;
    if (!permitted(scope, m, auth)) return Status::Unauthorized;
    const auto path = pathFor(scope, m);
    if (path.isEmpty()) return Status::Failed;
    const QFileInfo f(path);
    if (f.isSymLink()) return Status::Failed;
    if (!f.exists()) return Status::Missing;
    // Existing bytes are never trusted solely by size/name. Corruption or
    // conflicting manifests fail closed rather than replacing retained data.
    return hashFile(path, m.bytes) == m.sha256 ? Status::Ready : Status::Failed;
}
QString LinkedAttachmentStore::verifiedPath(const QString &scope, const Manifest &m, const Authorize &auth) const {
    if (status(scope, m, auth) != Status::Ready || !permitted(scope, m, auth)) return {};
    return pathFor(scope, m);
}
bool LinkedAttachmentStore::hasCapacity(qint64 incoming) const {
    if (quota_ < 0 || incoming > quota_ || root_.isEmpty()) return false;
    qint64 used = 0;
    int count = 0;
    // No eviction. Bound traversal; abandoned staged files conservatively
    // count against capacity until recovery rather than deleting user data.
    QDirIterator entries(root_, QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                         QDirIterator::Subdirectories);
    while (entries.hasNext()) {
        entries.next(); const auto f = entries.fileInfo();
        if (f.isSymLink() || ++count >= 16384 || f.size() < 0 || f.size() > quota_ - used) return false;
        used += f.size();
    }
    return incoming <= quota_ - used;
}
bool LinkedAttachmentStore::fail(const QString &message) {
    error_ = message; abort(); return false;
}
LinkedAttachmentStore::Status LinkedAttachmentStore::begin(const QString &scope, const Manifest &m, Authorize auth) {
    abort();
    error_.clear();
    const auto state = status(scope, m, auth);
    if (state != Status::Missing) {
        if (state != Status::Ready) error_ = QStringLiteral("Payload unavailable or not authorized");
        return state;
    }
    if (!hasCapacity(m.bytes)) { error_ = QStringLiteral("Payload capacity exceeded; retained data unchanged"); return Status::Failed; }
    const auto path = pathFor(scope, m);
    if (path.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())
        || pathFor(scope, m) != path || !permitted(scope, m, auth)) {
        error_ = QStringLiteral("Payload staging unavailable"); return Status::Failed;
    }
    staging_ = std::make_unique<QSaveFile>(path);
    staging_->setDirectWriteFallback(false);
    if (!staging_->open(QIODevice::WriteOnly)
            || !staging_->setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        fail(QStringLiteral("Payload staging failed")); return Status::Failed;
    }
    receiveScope_ = scope; receiving_ = m; receiveAuth_ = std::move(auth);
    receiveHash_ = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    received_ = 0;
    return Status::Receiving;
}
bool LinkedAttachmentStore::append(qint64 offset, const QByteArray &chunk) {
    if (!staging_ || !permitted(receiveScope_, receiving_, receiveAuth_))
        return fail(QStringLiteral("Payload permission ended"));
    if (offset != received_ || chunk.isEmpty() || chunk.size() > ChunkBytes || chunk.size() > receiving_.bytes - received_)
        return fail(QStringLiteral("Invalid payload chunk; retry from start"));
    if (staging_->write(chunk) != chunk.size()) return fail(QStringLiteral("Payload write failed"));
    receiveHash_->addData(chunk); received_ += chunk.size();
    return true;
}
LinkedAttachmentStore::Status LinkedAttachmentStore::finish() {
    if (!staging_ || !permitted(receiveScope_, receiving_, receiveAuth_)) {
        fail(QStringLiteral("Payload permission ended")); return Status::Unauthorized;
    }
    if (received_ != receiving_.bytes || receiveHash_->result() != receiving_.sha256) {
        fail(QStringLiteral("Payload incomplete or hash mismatch; retry from start")); return Status::Failed;
    }
    // Never replace a stable record already committed by a separate local job.
    const auto path = pathFor(receiveScope_, receiving_);
    if (path.isEmpty() || QFileInfo::exists(path) || QFileInfo(path).isSymLink()) {
        fail(QStringLiteral("Existing payload retained")); return Status::Failed;
    }
    if (!staging_->commit()) {
        fail(QStringLiteral("Could not commit verified payload")); return Status::Failed;
    }
    staging_.reset(); // Already atomically committed; do not cancel.
    abort();
    return Status::Ready;
}
void LinkedAttachmentStore::abort() {
    if (staging_) staging_->cancelWriting();
    staging_.reset(); receiveHash_.reset(); receiveAuth_ = {}; receiveScope_.clear(); receiving_ = {};
    received_ = 0;
}

bool LinkedAttachmentStore::openSource(const QString &scope, const Manifest &m, const QString &archive, Authorize auth) {
    closeSource(); error_.clear();
    if (!permitted(scope, m, auth) || !plainFile(archive) || hashFile(archive, m.bytes) != m.sha256
            || !permitted(scope, m, auth)) {
        error_ = QStringLiteral("Original payload unavailable, changed or unauthorized"); return false;
    }
    source_.setFileName(archive);
    if (!source_.open(QIODevice::ReadOnly) || source_.size() != m.bytes) {
        closeSource(); error_ = QStringLiteral("Original payload could not be opened"); return false;
    }
    sending_ = m; sourceScope_ = scope; sourceAuth_ = std::move(auth);
    sourceHash_ = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    if (m.bytes == 0) sourceFinished_ = sourceHash_->result() == m.sha256;
    return true;
}
QByteArray LinkedAttachmentStore::nextSourceChunk(qint64 offset) {
    if (!source_.isOpen() || !permitted(sourceScope_, sending_, sourceAuth_) || offset != sent_
            || source_.size() != sending_.bytes) {
        closeSource(); error_ = QStringLiteral("Original payload interrupted or permission ended"); return {};
    }
    if (sourceFinished_) return {};
    auto bytes = source_.read(qMin<qint64>(ChunkBytes, sending_.bytes - sent_));
    if (bytes.isEmpty()) { closeSource(); error_ = QStringLiteral("Original payload read failed"); return {}; }
    sourceHash_->addData(bytes);
    sent_ += bytes.size();
    if (sent_ == sending_.bytes) {
        if (sourceHash_->result() != sending_.sha256 || !source_.atEnd()) {
            closeSource(); error_ = QStringLiteral("Original payload changed during transfer"); return {};
        }
        sourceFinished_ = true;
    }
    if (!permitted(sourceScope_, sending_, sourceAuth_)) {
        closeSource(); error_ = QStringLiteral("Original payload permission ended"); return {};
    }
    return bytes;
}
bool LinkedAttachmentStore::sourceComplete() const {
    return sourceFinished_ && permitted(sourceScope_, sending_, sourceAuth_);
}
void LinkedAttachmentStore::closeSource() {
    source_.close(); sourceHash_.reset(); sourceAuth_ = {}; sourceScope_.clear(); sending_ = {};
    sent_ = 0; sourceFinished_ = false;
}
