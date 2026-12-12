#include "chathistory.h"
#include "attachmentpayload.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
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
constexpr qint64 maxArchive = 1024LL * 1024 * 1024;
constexpr qsizetype maxRows = 160;
// Larger than the maximum retained history and relay replay window.
constexpr qsizetype maxDiscarded = 4096;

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
bool pendingRow(const QVariantMap &row) {
    return row.value("_nearbyQueued").toBool() || row.value("_relayQueued").toBool()
        || row.contains("_nearbyMutationOp") || (row.value("outgoing").toBool()
            && row.value("delivery").toString() == QStringLiteral("sending"));
}
QVariantList retainPendingAndRecent(const QVariantList &rows) {
    qsizetype settled = 0;
    for (const auto &entry : rows) if (!pendingRow(entry.toMap())) ++settled;
    auto omit = qMax(qsizetype(0), settled - maxRows);
    QVariantList result;
    for (const auto &entry : rows) {
        if (omit && !pendingRow(entry.toMap())) { --omit; continue; }
        result.push_back(entry);
    }
    return result;
}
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
    if (scope_.isEmpty() || limit <= 0) return result;
    const auto files = QDir(scope_).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Time);
    for (const auto &info : files) {
        const auto id = info.fileName();
        if (!isUuid(id)) continue;
        const auto object = readObject(QDir(info.absoluteFilePath()).filePath(QStringLiteral("chat.json")));
        const auto name = object.value("name").toString().left(80);
        if (!name.isEmpty() && (object.value("retained").toBool() || !object.value("rows").toList().isEmpty()))
            result.insert(id, name);
        if (result.size() >= limit) break;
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
    for (const auto &entry : retainPendingAndRecent(rows)) {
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
    if (rows.isEmpty()) return clear(peerId);
    QVariantList records;
    QSet<QString> referenced;
    bool mediaAdded = false;
    for (const auto &entry : retainPendingAndRecent(rows)) {
        auto row = entry.toMap();
        if (!isUuid(row.value("messageId").toString())) continue;
        const auto path = archiveFile(directory, row);
        row.remove("archived");
        if (!row.value("fileRemoved").toBool() && !path.isEmpty() && QFileInfo(path).isFile()) {
            mediaAdded |= row.value("_newArchive").toBool();
            row["archived"] = true;
            referenced.insert(QFileInfo(path).fileName());
        }
        row.remove("_newArchive");
        row.remove("data");
        row.remove("archivePath");
        row.remove("canCancel");
        records.push_back(row);
    }
    const auto index = QDir(directory).filePath(QStringLiteral("chat.json"));
    const auto before = readObject(index);
    QVariantMap after{{"name", name.left(80)}, {"rows", records}};
    if (before.value("retained").toBool()) {
        after["retained"] = true;
        after["discarded"] = before.value("discarded");
    }
    if (before.contains("through")) after["through"] = before.value("through");
    if (!writeObject(index, after)) return false;
    for (const auto &file : QDir(directory).entryList({"*.bin"}, QDir::Files | QDir::NoSymLinks)) {
        if (!referenced.contains(file)) QFile::remove(QDir(directory).filePath(file));
    }
    if (mediaAdded) pruneAttachments();
    return true;
}

QStringList ChatHistory::discardedIncoming(const QString &peerId) const {
    const auto directory = peerDir(peerId);
    if (directory.isEmpty()) return {};
    return readObject(QDir(directory).filePath(QStringLiteral("chat.json")))
        .value("discarded").toStringList().mid(0, maxDiscarded);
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
    return previous.mid(qMax(qsizetype(0), previous.size() - maxDiscarded));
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
    // history. A later save retries removing any cache file the OS held open.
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

void ChatHistory::pruneAttachments() const {
    constexpr auto maxScan = 20000;
    QList<QFileInfo> files;
    qint64 bytes = 0;
    QDirIterator iter(root_, {"*.bin"}, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (iter.hasNext() && files.size() < maxScan) {
        iter.next();
        auto info = iter.fileInfo();
        bytes += info.size();
        files.push_back(std::move(info));
    }
    if (bytes <= maxArchive) return;
    std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) { return a.lastModified() < b.lastModified(); });
    QHash<QString, QSet<QString>> protectedByDirectory;
    for (const auto &file : files) {
        if (bytes <= maxArchive) break;
        if (file.fileName().startsWith(QStringLiteral("out-"))) {
            const auto directory = file.absolutePath();
            if (!protectedByDirectory.contains(directory)) {
                QSet<QString> protectedFiles;
                const auto rows = readObject(QDir(directory).filePath(QStringLiteral("chat.json")))
                    .value("rows").toList();
                for (const auto &entry : rows) {
                    const auto row = entry.toMap();
                    if ((row.value("_nearbyQueued").toBool() || row.value("_relayQueued").toBool())
                        && row.value("outgoing").toBool())
                        protectedFiles.insert(QFileInfo(archiveFile(directory, row)).fileName());
                }
                protectedByDirectory.insert(directory, protectedFiles);
            }
            if (protectedByDirectory.value(directory).contains(file.fileName())) continue;
        }
        if (QFile::remove(file.absoluteFilePath())) bytes -= file.size();
    }
}
