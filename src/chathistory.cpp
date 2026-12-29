#include "chathistory.h"
#include "attachmentpayload.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QDateTime>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>

namespace {
constexpr qint64 maxMetadata = 1024 * 1024;

QString uuid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
bool isUuid(const QString &value) {
    return value.size() == 36 && !QUuid(value).isNull()
        && QUuid(value).toString(QUuid::WithoutBraces) == value;
}
bool validProof(const QString &value) {
    static const QRegularExpression allowed(QStringLiteral(R"(\A[A-Za-z0-9_-]{32,128}\z)"));
    return allowed.match(value).hasMatch();
}
bool isPeer(const QString &value) { return isUuid(value) || value == QStringLiteral("@room"); }
QString hash(const QString &value) {
    return QString::fromLatin1(QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256).toHex());
}
bool isChatIndex(const QString &path) { return path.endsWith(QStringLiteral("/chat.json")); }
QVariantMap readObject(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || (!isChatIndex(path) && file.size() > maxMetadata)) return {};
    return QJsonDocument::fromJson(isChatIndex(path) ? file.readAll() : file.read(maxMetadata + 1)).object().toVariantMap();
}
bool writeBytes(const QString &path, const QByteArray &bytes) {
    if (!QDir().mkpath(QFileInfo(path).path())) return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return file.write(bytes) == bytes.size() && file.commit();
}
bool writeObject(const QString &path, const QVariantMap &object) {
    const auto bytes = QJsonDocument::fromVariant(object).toJson(QJsonDocument::Compact);
    return !bytes.isEmpty() && (isChatIndex(path) || bytes.size() <= maxMetadata) && writeBytes(path, bytes);
}
}

ChatHistory::ChatHistory(QString scope) {
    if (scope.isEmpty()) return;
    const auto path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (path.isEmpty()) return;
    root_ = QDir(path).filePath(QStringLiteral("history-v1"));
    scope_ = QDir(root_).filePath(hash(scope));
}

QString ChatHistory::scopeFor(const QString &transport, const QString &conversation) {
    return transport + u'\n' + hash(conversation);
}

QPair<QString, QString> ChatHistory::memberIdentity() const {
    if (scope_.isEmpty()) return {uuid(), uuid() + uuid()};
    const auto path = QDir(scope_).filePath(QStringLiteral("member.json"));
    const auto previous = readObject(path);
    auto id = previous.value("id").toString();
    auto proof = previous.value("proof").toString();
    if (isUuid(id) && proof.size() == 72 && isUuid(proof.left(36)) && isUuid(proof.right(36)))
        return {id, proof};
    id = uuid();
    proof = uuid() + uuid();
    writeObject(path, {{"id", id}, {"proof", proof}});
    return {id, proof};
}

QString ChatHistory::ownId() const { return memberIdentity().first; }

QString ChatHistory::roomOwnershipProof() const {
    if (scope_.isEmpty()) return {};
    const auto path = QDir(scope_).filePath(QStringLiteral("room-owner.json"));
    const auto proof = readObject(path).value(QStringLiteral("proof")).toString();
    return validProof(proof) ? proof : QString();
}

void ChatHistory::setRoomOwnershipProof(const QString &proof) const {
    if (scope_.isEmpty() || !validProof(proof)) return;
    const auto path = QDir(scope_).filePath(QStringLiteral("room-owner.json"));
    writeObject(path, {{QStringLiteral("proof"), proof}});
}

qint64 ChatHistory::roomDiscardBefore() const {
    if (scope_.isEmpty()) return 0;
    const auto index = readObject(QDir(peerDir(QStringLiteral("@room"))).filePath(QStringLiteral("chat.json")));
    const auto legacy = QDir(scope_).filePath(QStringLiteral("room-discard.json"));
    const auto cursor = (index.contains("through") ? index : readObject(legacy)).value("through").toLongLong();
    return qBound(qint64(0), cursor, qint64(9007199254740991LL));
}

bool ChatHistory::resetRoomDiscardBefore() const {
    if (scope_.isEmpty()) return false;
    const auto path = QDir(peerDir(QStringLiteral("@room"))).filePath(QStringLiteral("chat.json"));
    auto index = readObject(path);
    if (index.contains("through")) {
        index["through"] = QStringLiteral("0");
        return writeObject(path, index);
    }
    const auto legacy = QDir(scope_).filePath(QStringLiteral("room-discard.json"));
    return !QFileInfo::exists(legacy) || QFile::remove(legacy);
}

QString ChatHistory::peerDir(const QString &peerId) const {
    if (scope_.isEmpty() || !isPeer(peerId)) return {};
    return QDir(scope_).filePath(peerId);
}

QMap<QString, QString> ChatHistory::savedPeers(qsizetype limit) const {
    QMap<QString, QString> result;
    if (scope_.isEmpty() || limit == 0) return result;
    const auto files = QDir(scope_).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Time);
    for (const auto &info : files) {
        const auto id = info.fileName();
        if (!isUuid(id)) continue;
        const auto object = readObject(QDir(info.absoluteFilePath()).filePath(QStringLiteral("chat.json")));
        const auto name = object.value("name").toString().left(80);
        if (!name.isEmpty() && (object.value("retained").toBool() || !object.value("rows").toList().isEmpty()))
            result.insert(id, name);
        if (limit > 0 && result.size() >= limit) break;
    }
    return result;
}

QString ChatHistory::archiveFile(const QString &directory, const QVariantMap &row) const {
    const auto id = row.value("messageId").toString();
    if (directory.isEmpty() || !isUuid(id)) return {};
    return QDir(directory).filePath((row.value("outgoing").toBool() ? QStringLiteral("out-")
                                                                   : QStringLiteral("in-"))
                                    + id + QStringLiteral(".bin"));
}

QVariantMap ChatHistory::loadContactMetadata(const QString &peerId) const {
    if (!isUuid(peerId)) return {};
    const auto directory = peerDir(peerId);
    return directory.isEmpty() ? QVariantMap{} : readObject(QDir(directory).filePath(QStringLiteral("contact.json")));
}

void ChatHistory::saveContactMetadata(const QString &peerId, const QVariantMap &metadata) const {
    if (!isUuid(peerId)) return;
    const auto directory = peerDir(peerId);
    if (directory.isEmpty() || !QFileInfo::exists(QDir(directory).filePath(QStringLiteral("chat.json")))) return;
    writeObject(QDir(directory).filePath(QStringLiteral("contact.json")), metadata);
}

QVariantList ChatHistory::load(const QString &peerId) const {
    const auto directory = peerDir(peerId);
    if (directory.isEmpty()) return {};
    const auto rows = readObject(QDir(directory).filePath(QStringLiteral("chat.json"))).value("rows").toList();
    QVariantList result;
    for (const auto &entry : rows) {
        auto row = entry.toMap();
        const auto id = row.value("messageId").toString();
        if (!isUuid(id)) continue;
        row["peerId"] = peerId;
        const auto kind = row.value("kind").toString();
        const auto path = archiveFile(directory, row);
        const bool committedSnapshot = row.value("_streamQueued").toBool()
            && row.value("delivery") == QStringLiteral("preparing")
            && QFileInfo(path).size() == row.value("_streamSize").toLongLong();
        if ((row.value("archived").toBool() || committedSnapshot) && QFileInfo(path).isFile())
            row["archivePath"] = path;
        const bool queueMarker = row.value("_nearbyQueued").toBool() || row.value("_relayQueued").toBool();
        const bool durableAttachment = queueMarker
            && (kind == QStringLiteral("file") || kind == QStringLiteral("voice"))
            && !row.value("archivePath").toString().isEmpty()
            && (!row.value("_streamQueued").toBool()
                || QFileInfo(path).size() == row.value("_streamSize").toLongLong());
        const bool durableText = row.value("_nearbyQueued").toBool() && kind == QStringLiteral("text");
        const auto delivery = row.value("delivery").toString();
        const bool pending = delivery == QStringLiteral("sending") || delivery == QStringLiteral("queued")
            || delivery == QStringLiteral("preparing");
        if (pending)
            row["delivery"] = row.value("outgoing").toBool() && (durableText || durableAttachment)
                ? QStringLiteral("queued") : QStringLiteral("failed");
        if (row.value("delivery") == QStringLiteral("queued") && (durableAttachment || durableText))
            row["canCancel"] = true;
        else {
            row.remove("canCancel");
            if (pending && !durableText) {
                row.remove("_nearbyQueued");
                row.remove("_relayQueued");
                row.remove("_queueBytes");
                row.remove("_streamSize");
                row.remove("_streamQueued");
            }
        }
        const auto external = row.value(QStringLiteral("localCopy")).toString();
        if (!external.isEmpty()) {
            const QFileInfo file(external);
            if (!file.isAbsolute() || !file.isFile()
                || (row.contains(QStringLiteral("localSourceModified"))
                    && (file.size() != row.value(QStringLiteral("localSourceLength")).toLongLong()
                        || file.lastModified().toMSecsSinceEpoch() != row.value(QStringLiteral("localSourceModified")).toLongLong())))
                row.remove(QStringLiteral("localCopy"));
        }
        row.remove("archived");
        if (row.value("fileRemoved").toBool()) {
            row.remove("archivePath");
            row.remove("localCopy");
        }
        if (kind == QStringLiteral("file") && !row.contains("_fileSize")) {
            const auto path = row.value("archivePath", row.value("localCopy")).toString();
            if (!path.isEmpty()) row["_fileSize"] = QFileInfo(path).size();
        }
        result.push_back(row);
    }
    return result;
}

bool ChatHistory::save(const QString &peerId, const QString &name, const QVariantList &rows) const {
    const auto directory = peerDir(peerId);
    if (directory.isEmpty()) return false;
    // Empty replacement is not an implicit authorization to erase a history.
    if (rows.isEmpty()) return !QFileInfo::exists(QDir(directory).filePath("chat.json"));
    QVariantList records;
    QSet<QString> explicitlyRemoved, rowKeys;
    for (const auto &entry : rows) {
        auto row = entry.toMap();
        if (!isUuid(row.value("messageId").toString())) continue;
        rowKeys.insert(row.value("messageId").toString()+(row.value("outgoing").toBool()?"1":"0"));
        const auto path = archiveFile(directory, row);
        row.remove("archived");
        if (!row.value("fileRemoved").toBool() && !path.isEmpty() && QFileInfo(path).isFile()) {
            row["archived"] = true;
        }
        if (!path.isEmpty() && (row.value("fileRemoved").toBool() || row.value("messageDeleted").toBool())) {
            explicitlyRemoved.insert(QFileInfo(path).fileName());
            row.remove("archived");
        }
        row.remove("_newArchive");
        row.remove("data");
        row.remove("archivePath");
        row.remove("canCancel");
        records.push_back(row);
    }
    const auto index = QDir(directory).filePath(QStringLiteral("chat.json"));
    const auto before = readObject(index);
    if (QFileInfo::exists(index) && before.isEmpty()) return false; // fail closed on unreadable index
    // Save is a complete snapshot. A partial/stale caller may not overwrite
    // existing valid rows; explicit clear/delete have separate APIs.
    for (const auto &entry : before.value("rows").toList()) {
        const auto row=entry.toMap();
        const auto id=row.value("messageId").toString();
        if (isUuid(id) && !rowKeys.contains(id+(row.value("outgoing").toBool()?"1":"0"))) return false;
    }
    QVariantMap after{{"name", name.left(80)}, {"rows", records}};
    if (before.value("retained").toBool()) {
        after["retained"] = true;
        after["discarded"] = before.value("discarded");
    }
    if (before.contains("through")) after["through"] = before.value("through");
    if (!writeObject(index, after)) return false;
    for (const auto &file : explicitlyRemoved) QFile::remove(QDir(directory).filePath(file));
    return true;
}

QStringList ChatHistory::discardedIncoming(const QString &peerId) const {
    const auto directory = peerDir(peerId);
    if (directory.isEmpty()) return {};
    return readObject(QDir(directory).filePath(QStringLiteral("chat.json")))
        .value("discarded").toStringList();
}

QStringList ChatHistory::includeDiscarded(QStringList previous, const QVariantList &rows) {
    QSet<QString> seen(previous.cbegin(), previous.cend());
    for (const auto &entry : rows) {
        const auto row = entry.toMap();
        const auto id = row.value("messageId").toString();
        if (!row.value("outgoing").toBool() && isUuid(id) && !seen.contains(id)) {
            seen.insert(id);
            previous.push_back(id);
        }
    }
    return previous;
}

bool ChatHistory::clearContents(const QString &peerId, const QString &name, const QStringList &discarded,
                                 qint64 roomCursor) const {
    const auto directory = peerDir(peerId);
    if (directory.isEmpty()) return false;
    const QDir dir(directory);
    QVariantMap index{{"name", name.left(80)}, {"rows", QVariantList{}},
                      {"retained", true}, {"discarded", discarded}};
    // The local room replay cutoff must commit atomically with the emptied
    // history so a failed clear never advances it independently.
    if (peerId == QStringLiteral("@room") && roomCursor >= 0)
        index["through"] = QString::number(roomCursor);
    if (!writeObject(dir.filePath(QStringLiteral("chat.json")), index)) return false;
    // Once the index is committed, no cached media is reachable through this
    // history. Any file the OS holds open remains an unreachable archive.
    for (const auto &entry : dir.entryList({"*.bin"}, QDir::Files | QDir::NoSymLinks))
        QFile::remove(dir.filePath(entry));
    return true;
}

bool ChatHistory::clear(const QString &peerId) const {
    const auto directory = peerDir(peerId);
    if (directory.isEmpty()) return false;
    QDir dir(directory);
    if (!dir.exists()) return true;
    const auto index = dir.filePath(QStringLiteral("chat.json"));
    if (QFileInfo::exists(index) && !QFile::remove(index)) return false;
    bool ok = true;
    const auto contact = dir.filePath(QStringLiteral("contact.json"));
    if (QFileInfo::exists(contact) && !QFile::remove(contact)) ok = false;
    for (const auto &entry : dir.entryList({"*.bin"}, QDir::Files | QDir::NoSymLinks))
        if (!QFile::remove(dir.filePath(entry))) ok = false;
    if (ok) QDir().rmdir(directory);
    return ok;
}

bool ChatHistory::forgetReceivedFiles(const QString &peerId, const QString &name, QVariantList &rows,
                                      const QStringList &ids, bool persist) const {
    auto updated = rows;
    QStringList archives;
    for (auto &entry : updated) {
        auto row = entry.toMap();
        if (row.value("kind").toString() != QStringLiteral("file") || row.value("outgoing").toBool()
            || row.value("delivery").toString() == QStringLiteral("sending")
            || row.value("fileRemoved").toBool() || !ids.contains(row.value("messageId").toString())) continue;
        const auto path = archiveFile(peerDir(peerId), row);
        if (!path.isEmpty()) archives.append(path);
        row.remove("data");
        row.remove("localCopy");
        row.remove("archivePath");
        row.remove("archived");
        row["fileRemoved"] = true;
        entry = row;
    }
    if (updated == rows) return true;
    // Commit metadata first so a removed file can never reappear after restart.
    if (persist && !save(peerId, name, updated)) return false;
    rows = std::move(updated);
    bool removed = true;
    for (const auto &path : archives)
        if (QFileInfo::exists(path) && !QFile::remove(path)) removed = false;
    return removed;
}

void ChatHistory::archive(const QString &peerId, QVariantMap &row) const {
    const auto kind = row.value("kind").toString();
    if (kind != QStringLiteral("file") && kind != QStringLiteral("voice")) return;
    const auto path = archiveFile(peerDir(peerId), row);
    if (path.isEmpty()) return;
    if (!QFileInfo::exists(path)) {
        const auto data = NearlineAttachment::decode(row.value("data").toString(),
            kind == QStringLiteral("voice") ? NearlineAttachment::maxVoiceBytes : NearlineAttachment::maxBytes);
        if (data.isEmpty() || !writeBytes(path, data)) return;
        row["_newArchive"] = true;
    }
    if (QFileInfo::exists(path)) {
        row["archivePath"] = path;
        if (kind == QStringLiteral("file")) row["_fileSize"] = QFileInfo(path).size();
    }
}

QString ChatHistory::outgoingAttachmentPath(const QString &peerId, const QString &id) const {
    return archiveFile(peerDir(peerId), {{"messageId", id}, {"outgoing", true}});
}

QVariantMap ChatHistory::originalAttachmentArchive(const QString &peerId, const QString &id, bool outgoing) const {
    if (!isUuid(peerId) || !isUuid(id) || root_.isEmpty() || scope_.isEmpty()) return {};
    const auto directory = peerDir(peerId);
    if (directory.isEmpty() || QFileInfo(root_).isSymLink() || QFileInfo(scope_).isSymLink()
            || QFileInfo(directory).isSymLink() || QFileInfo(QDir(directory).filePath("chat.json")).isSymLink()) return {};
    for (const auto &value : load(peerId)) {
        const auto row = value.toMap();
        if (row.value("messageId").toString() != id || row.value("outgoing").toBool() != outgoing) continue;
        const auto kind = row.value("kind").toString(), delivery = row.value("delivery").toString();
        if ((kind != "file" && kind != "voice") || row.contains("_linkedHistoryOrigin") || row.value("hiddenLocal").toBool()
            || row.value("messageDeleted").toBool() || row.value("fileRemoved").toBool()
            || row.value("_nearbyQueued").toBool() || row.value("_relayQueued").toBool()
            || row.value("_streamQueued").toBool() || row.contains("_nearbyMutationOp")
            || (outgoing && delivery != "sent" && delivery != "read")) return {};
        const auto path = archiveFile(directory, row);
        const QFileInfo file(path);
        if (path.isEmpty() || row.value("archivePath").toString() != path || !file.isFile() || file.isSymLink()
            || file.canonicalPath().isEmpty() || file.canonicalPath() != QFileInfo(directory).canonicalFilePath()) return {};
        const auto index = readObject(QDir(directory).filePath("chat.json"));
        return {{"peer", peerId}, {"message", id}, {"outgoing", outgoing}, {"kind", kind},
                {"name", row.value("name").toString()}, {"archivePath", file.canonicalFilePath()},
                {"peerName", index.value("name").toString().left(80)}, {"at", QString::number(row.value("receivedAt").toLongLong())},
                {"read", outgoing ? delivery == "read" : !row.value("homeUnread").toBool()}};
    }
    return {};
}

bool ChatHistory::materializeLinkedAttachment(const LinkedAttachmentStore &store, const QString &scope,
        const LinkedAttachmentStore::Manifest &m, const QString &origin, const QJsonObject &meta,
        const LinkedAttachmentStore::Authorize &authorized) const {
    // All callers must bind this to the current authenticated source scope.
    // The path comes from the verified store, never from wire metadata.
    if (!isUuid(origin) || !authorized || !authorized(scope, m)
            || !LinkedAttachmentStore::validArchiveMetadata(meta,m) || meta.value("origin").toString()!=origin) return false;
    const auto at=meta.value("at").toString().toLongLong();
    const auto source = store.verifiedPath(scope, m, authorized);
    if (source.isEmpty()) return false;
    const auto directory = peerDir(m.peer);
    if (directory.isEmpty() || QFileInfo(root_).isSymLink() || QFileInfo(scope_).isSymLink()
            || QFileInfo(directory).isSymLink() || !QDir().mkpath(directory)) return false;
    const auto indexPath = QDir(directory).filePath("chat.json");
    if (QFileInfo(indexPath).isSymLink()) return false;
    auto index = readObject(indexPath);
    if (QFileInfo::exists(indexPath) && index.isEmpty()) return false;
    auto rows = index.value("rows").toList();
    if (index.value("discarded").toStringList().contains(m.message)) return false;
    bool duplicate = false, upgraded = false;
    for (auto &value : rows) {
        auto row = value.toMap();
        if (row.value("messageId").toString() != m.message || row.value("outgoing").toBool() != m.outgoing) continue;
        // Never overwrite an original or a replica attributed to another origin.
        if (row.value("_linkedHistoryOrigin").toString() != origin
            || row.value("_linkedAttachmentHash").toString() != QString::fromLatin1(m.sha256.toHex())
            || row.value("kind").toString() != m.kind || row.value("name").toString() != m.name
            || row.value("receivedAt").toLongLong() != at || row.value("hiddenLocal").toBool() || row.value("messageDeleted").toBool()
            || row.value("fileRemoved").toBool()) return false;
        const QMap<QString,QString> evidence{{"_linkedPeerPin","peerPin"},{"_linkedRemoteOwner","ownerId"},
            {"_linkedRemoteOwnerPin","ownerPin"},{"_linkedSourcePin","originPin"},{"_linkedAccountPrincipal","account"}};
        for(auto it=evidence.cbegin();it!=evidence.cend();++it) {
            const auto prior=row.value(it.key()).toString(), next=meta.value(it.value()).toString();
            if(!prior.isEmpty()&&prior!=next)return false;
            if(!row.contains(it.key())||prior!=next){row[it.key()]=next;upgraded=true;}
        }
        if(row.contains("_linkedAttachmentBytes")&&row.value("_linkedAttachmentBytes").toLongLong()!=m.bytes)return false;
        if(!row.contains("_linkedAttachmentBytes")){row["_linkedAttachmentBytes"]=m.bytes;upgraded=true;}
        value=row;
        duplicate = true;
        break;
    }
    const auto path = archiveFile(directory, {{"messageId", m.message}, {"outgoing", m.outgoing}});
    const QFileInfo target(path);
    if (target.isSymLink() || !authorized(scope,m)) return false;
    auto verifyOrCopy = [&] {
        if (target.exists()) {
            if (!target.isFile() || target.size() != m.bytes) return false;
            QFile existing(path);
            if (!existing.open(QIODevice::ReadOnly)) return false;
            QCryptographicHash hash(QCryptographicHash::Sha256);
            qint64 count = 0;
            while (count < m.bytes) {
                if (!authorized(scope,m)) return false;
                const auto data = existing.read(qMin<qint64>(LinkedAttachmentStore::ChunkBytes,m.bytes-count));
                if (data.isEmpty()) return false;
                hash.addData(data); count += data.size();
            }
            return count == m.bytes && existing.atEnd() && hash.result() == m.sha256;
        }
        QFile input(source);
        if (!input.open(QIODevice::ReadOnly) || input.size() != m.bytes) return false;
        QSaveFile output(path);
        output.setDirectWriteFallback(false);
        if (!output.open(QIODevice::WriteOnly) || !output.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner))
            return false;
        QCryptographicHash hash(QCryptographicHash::Sha256);
        qint64 count = 0;
        while (count < m.bytes) {
            if (!authorized(scope,m)) return false;
            const auto data = input.read(qMin<qint64>(LinkedAttachmentStore::ChunkBytes,m.bytes-count));
            if (data.isEmpty() || output.write(data) != data.size()) return false;
            hash.addData(data); count += data.size();
        }
        return count == m.bytes && input.atEnd() && hash.result() == m.sha256 && authorized(scope,m)
            && !QFileInfo::exists(path) && output.commit();
    };
    if (!verifyOrCopy() || !authorized(scope,m)) return false;
    if (duplicate) {
        if(!upgraded)return true;
        index["rows"]=rows;return authorized(scope,m)&&writeObject(indexPath,index);
    }
    QVariantMap row{{"messageId",m.message}, {"kind",m.kind}, {"name",m.name}, {"outgoing",m.outgoing},
        {"delivery",m.outgoing && meta.value("read").toBool() ? "read" : "sent"}, {"receivedAt",at},
        {"time",QDateTime::fromMSecsSinceEpoch(at).toString("HH:mm")}, {"_linkedHistoryOrigin",origin},
        {"_linkedAttachmentHash",QString::fromLatin1(m.sha256.toHex())}, {"_linkedAttachmentBytes",m.bytes}, {"archived",true},
        {"_linkedPeerPin",meta.value("peerPin").toString()}, {"_linkedRemoteOwner",meta.value("ownerId").toString()},
        {"_linkedRemoteOwnerPin",meta.value("ownerPin").toString()}, {"_linkedSourcePin",meta.value("originPin").toString()},
        {"_linkedAccountPrincipal",meta.value("account").toString()}};
    if (m.kind == "file") row["_fileSize"] = m.bytes;
    if (!m.outgoing && !meta.value("read").toBool()) row["homeUnread"] = true;
    qsizetype i = 0;
    while (i < rows.size() && rows.at(i).toMap().value("receivedAt").toLongLong() <= at) ++i;
    rows.insert(i,row);
    if (index.value("name").toString().isEmpty()) index["name"] = meta.value("peerName").toString();
    index["rows"] = rows;
    // Keep all existing archive bytes and rows as with ordinary save().
    // If metadata commit fails, verified bytes are retained for safe retry.
    return authorized(scope,m) && writeObject(indexPath,index);
}

QString ChatHistory::queuedAttachmentData(const QVariantMap &row) const {
    const auto existing = row.value("data").toString();
    if (!existing.isEmpty()) return existing;
    const auto path = row.value("archivePath").toString();
    QFile file(path);
    const auto expected = row.value("_queueBytes").toLongLong();
    const auto maximum = row.value("kind").toString() == QStringLiteral("voice")
        ? NearlineAttachment::maxVoiceBytes : NearlineAttachment::maxBytes;
    if (expected <= 0 || expected > maximum || path.isEmpty() || !file.open(QIODevice::ReadOnly)
        || file.size() != expected) return {};
    const auto data = file.read(expected + 1);
    return data.size() == expected ? QString::fromLatin1(data.toBase64()) : QString{};
}
