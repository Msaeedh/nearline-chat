#include "diagnostics.h"
#include <QNetworkProxy>
#include "localtransfers.h"
#include "attachmentpayload.h"
#include <QElapsedTimer>
#include "peerhub.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTcpSocket>
#include <QSslSocket>
#include <QTimer>
#include <QTemporaryFile>
#include <QCoreApplication>
#include <QThreadPool>
#include <QPointer>
#include <QUuid>
#include <cmath>
#include <memory>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

using DiagnosticCode = NearlineDiagnostics::Code;
using NearlineDiagnostics::withCode;

namespace {
constexpr qint64 approvalLimit = 100'000'000;
constexpr qint64 chunkSize = 256 * 1024;
constexpr qint64 bufferSize = 1024 * 1024;
constexpr int transferTimeout = 30'000;
constexpr int pausedTimeout = 15 * 60 * 1000;
constexpr int maxTransfers = 12;
constexpr int maxTransferHistory = 250;
constexpr int flowSlots = 4;
constexpr qint64 headerLimit = 64 * 1024;
constexpr auto protocol = "nearline-files/1";

QString identity() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
bool isId(const QString &id) {
    return id.size() == 36 && !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
}
QString filePath(const QUrl &file) {
    if (file.isLocalFile()) return file.toLocalFile();
#ifdef Q_OS_ANDROID
    if (file.scheme() == QStringLiteral("content")) return file.toString(QUrl::FullyEncoded);
#endif
    return {};
}
QString cleanName(const QString &input) {
    QString name;
    for (const auto c : input.left(128)) {
        if (c.category() == QChar::Other_Control
            || (c.category() == QChar::Other_Format && c != QChar(0x200c) && c != QChar(0x200d))
            || c.category() == QChar::Separator_Line || c.category() == QChar::Separator_Paragraph
            || QStringLiteral("<>:\\/\"|?*").contains(c)) continue;
        name += c;
    }
    name = name.trimmed();
    if (name.isEmpty() || name == "." || name == "..") return QStringLiteral("Attachment");
    return name;
}
QString fileName(const QUrl &file, const QString &path) {
    QFileInfo info(path);
    auto label = info.fileName();
#ifdef Q_OS_ANDROID
    if (file.scheme() == QStringLiteral("content")) {
        const auto uri = QJniObject::fromString(path);
        const auto display = QJniObject::callStaticObjectMethod("com/saeed/nearlinechat/NearlineActivity", "documentName",
            "(Ljava/lang/String;)Ljava/lang/String;", uri.object<jstring>()).toString();
        if (!display.isEmpty()) label = display;
    }
#else
    Q_UNUSED(file);
#endif
    return cleanName(label);
}
bool isContentFile(const QString &path) {
#ifdef Q_OS_ANDROID
    return path.startsWith(QStringLiteral("content:"));
#else
    Q_UNUSED(path);
    return false;
#endif
}
bool isRegularOriginal(const QString &path) {
    if (path.isEmpty()) return false;
    if (isContentFile(path)) return true;
    const QFileInfo info(path);
    return info.isFile() && !info.isSymLink();
}
bool definitelyGone(const QString &path) {
    if (path.isEmpty() || isContentFile(path)) return false;
    const QFileInfo info(path);
    if (info.isSymLink()) return true; // Don't expose the replacement target.
    if (info.exists()) return !info.isFile();
    const QFileInfo parent(info.absolutePath());
    // If a volume/provider/folder is inaccessible, preserve the share and
    // let the owner retry. Only a readable parent confirms a missing file.
#ifdef Q_OS_UNIX
    return parent.isDir() && parent.isReadable() && parent.isExecutable();
#else
    return parent.isDir() && parent.isReadable();
#endif
}
bool sourceDisappearedAfterOpen(const QString &path) {
#ifdef Q_OS_ANDROID
    if (isContentFile(path)) {
        const auto context = QNativeInterface::QAndroidApplication::context();
        if (!context.isValid()) return false;
        return QJniObject::callStaticMethod<jboolean>("com/saeed/nearlinechat/NearlineSharedSource",
            "confirmsMissing", "(Landroid/content/Context;Ljava/lang/String;)Z",
            context.object(), QJniObject::fromString(path).object<jstring>());
    }
#endif
    return definitelyGone(path);
}
qint64 sizeOf(const QString &path) {
    QFile file(path);
    if (!isRegularOriginal(path) || !file.open(QIODevice::ReadOnly)) return -1;
    return file.size();
}
qint64 dataSize(const QJsonValue &value) {
    if (!value.isString()) return -1;
    const auto text = value.toString();
    bool valid = false;
    const auto size = text.toLongLong(&valid);
    return valid && size >= 0 && QString::number(size) == text ? size : -1;
}
qint64 pendingWireBytes(const QTcpSocket *socket) {
    return socket->bytesToWrite() + static_cast<const QSslSocket *>(socket)->encryptedBytesToWrite();
}

bool writeLine(QTcpSocket *socket, const QJsonObject &obj) {
    const auto bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
    return bytes.size() <= headerLimit && socket->write(bytes) == bytes.size();
}
}

struct LocalTransfers::Job {
    enum Stage { Incoming, Reply, WaitApproval, Send, Receive, Ack };
    QTcpSocket *socket = nullptr;
    QTcpSocket *controlSocket = nullptr;
    QTimer *timer = nullptr;
    Stage stage = Incoming;
    QString id, copyId, peer, operation, share, name, path, destinationRoot, destinationPath, exportTree;
    qint64 size = -1, moved = 0, sampleStart = 0, sourceModified = 0;
    QElapsedTimer sample, ui;
    int pauseSequence = 0, remotePauseSequence = 0;
    bool pausable = false, localPaused = false, remotePaused = false, pausePending = false;
    bool reportedBytes = false, journaled = false;
    bool paused() const { return localPaused || remotePaused; }
    qint64 transferred() const {
        return stage == Send ? qMax<qint64>(0, moved - pendingWireBytes(socket)) : moved;
    }
    bool approvedLarge = false, client = false, queuedOffer = false;
    quint64 generation = 0;
    std::unique_ptr<QFile> source;
    std::unique_ptr<QSaveFile> destination;
    ~Job() = default;
};

LocalTransfers::LocalTransfers(PeerHub *hub, const QString &path, bool persist, QObject *parent)
    : QObject(parent), hub_(hub),
      directory_(path.isEmpty() ? QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
                   .filePath(QStringLiteral("local-downloads")) : path), persist_(persist) {
    if (persist_) {
        QSettings cfg;
#if defined(Q_OS_ANDROID)
        exportTree_ = cfg.value("localFiles/exportTree").toString();
        exportLabel_ = cfg.value("localFiles/exportLabel").toString();
#elif !defined(Q_OS_IOS)
        const auto stored = cfg.value("localFiles/downloadDestination").toString();
        if (QDir::isAbsolutePath(stored)) customDirectory_ = stored;
#endif
        const auto saved = cfg.value("localFiles/shares").toList();
        for (const auto &row : saved) {
            if (shares_.size() == 48) break;
            if (isId(row.toMap().value("id").toString())) shares_.append(row);
        }
        for (const auto &entry : cfg.value("localFiles/transferHistory").toList()) {
            if (recent_.size() >= maxTransferHistory) break;
            auto row = entry.toMap();
            if (!isId(row.value("id").toString()) || !isId(row.value("peer").toString())
                || row.value("name").toString().isEmpty()) continue;
            const auto outcome = row.value("outcome").toString();
            if (outcome != "completed" && outcome != "incomplete" && outcome != "interrupted") continue;
            row["active"] = false;
            if (outcome == "interrupted") row["status"] = tr("Interrupted before confirmation");
            recent_.append(row);
        }
        const auto known = cfg.value("localFiles/downloads").toList();
        for (const auto &row : known) {
            if (downloads_.size() == 250) break;
            if (isId(row.toMap().value("id").toString())) downloads_.append(row);
        }
    }
    NearlineSecurity::configureDirectServer(server_, this);
    server_.setMaxPendingConnections(12);
    connect(&server_, &QTcpServer::pendingConnectionAvailable, this, [this] {
        while (auto *socket = qobject_cast<QSslSocket *>(server_.nextPendingConnection())) {
            if (!hub_->active() || jobs_.size() >= maxTransfers + flowSlots
                || !NearlineSecurity::validLocalCertificate(socket->peerCertificate())) {
                socket->abort(); socket->deleteLater(); continue;
            }
            auto *job = makeJob(socket);
            if (socket->bytesAvailable()) advance(job);
        }
    });
    if (!server_.sslConfiguration().localCertificate().isNull() && server_.listen(QHostAddress::AnyIPv4))
        hub_->setLocalTransferPort(server_.serverPort());
    connect(hub_, &PeerHub::activeChanged, this, [this] {
        if (!hub_->active()) {
            const auto running = jobs_;
            for (auto *job : running) finish(job, tr("Nearby is paused."), true, false, true);
            remote_.clear();
            remotePeer_.clear();
            remoteMessage_.clear();
            ++remoteGeneration_;
            emit changed();
        }
    });
    snapshotPool_.setMaxThreadCount(1);
    connect(hub_, &PeerHub::queuedStreamCanceled, this, [this](const QString &id) {
        const auto snapshot = snapshots_.constFind(id);
        if (snapshot != snapshots_.cend()) snapshot->canceled->store(true);
        retryAfter_.remove(id);
    });
    queueClock_.start();
    queuedOffers_.setInterval(1200);
    queuedOffers_.setSingleShot(true);
    connect(&queuedOffers_, &QTimer::timeout, this, &LocalTransfers::flushQueuedOffers);
    if (!hub_->queuedStreamedFiles().isEmpty()) queuedOffers_.start();

}
LocalTransfers::~LocalTransfers() {
    for (const auto &snapshot : std::as_const(snapshots_)) snapshot.canceled->store(true);
    snapshotPool_.clear();
    snapshotPool_.waitForDone();
    hub_->setLocalTransferPort(0);
    for (auto *job : jobs_) {
        QObject::disconnect(job->socket, nullptr, this, nullptr);
        job->socket->abort();
        delete job;
    }
}

QVariantMap LocalTransfers::draft(const QUrl &file) const {
    auto path = filePath(file);
    const QFileInfo info(path);
    if (info.isSymLink()) path = info.canonicalFilePath();
    const auto size = sizeOf(path);
    if (size < 0) return {};
    return {{"kind", "file"}, {"name", fileName(file, path)}, {"localSource", file}, {"size", size}};
}
void LocalTransfers::notify(const QString &status) {
    message_ = status;
    emit changed();
}
bool LocalTransfers::offer(const QString &peer, const QUrl &file) {
    const auto prepared = draft(file);
    if (prepared.isEmpty()) { notify(withCode(DiagnosticCode::FileOpen, tr("That file could not be opened."))); return false; }
    auto path = filePath(file);
    const QFileInfo original(path);
    if (!isContentFile(path) && original.isSymLink()) path = original.canonicalFilePath();
    const auto name = prepared.value("name").toString();
    const auto size = prepared.value("size").toLongLong();
    if (!hub_->localTransferAvailable(peer)) return queueOffer(peer, path, name, size);
    return start(peer, "offer", {}, path, name, size);
}

bool LocalTransfers::offerForwarded(const QString &peer, const QUrl &file, const QString &name) {
    if (!file.isLocalFile() || !NearlineAttachment::validName(name)) return false;
    const QFileInfo source(file.toLocalFile());
    const auto path = source.isFile() && !source.isSymLink() ? source.canonicalFilePath() : QString{};
    const auto size = path.isEmpty() ? -1 : sizeOf(path);
    if (size <= 0) return false;
    // Archive names on disk are usually opaque; only send the display
    // name, never the source path or an original conversation identifier.
    if (!hub_->localTransferAvailable(peer)) return queueOffer(peer, path, name, size);
    return start(peer, "offer", {}, path, name, size);
}

bool LocalTransfers::retryIncoming(const QString &peerId, const QString &messageId) {
    if (lookup(messageId)) return false;
    const auto row = hub_->failedStreamedFile(peerId, messageId, false);
    if (row.isEmpty() || hub_->didReceiveStreamedFile(peerId, messageId)) return false;
    const auto size = row.value("_fileSize").toLongLong();
    return start(peerId, "retry", {}, {}, row.value("name").toString(), size, true, messageId);
}

bool LocalTransfers::queueOffer(const QString &peer, const QString &source,
                                const QString &name, qint64 size) {
    const auto id = identity();
    const auto path = hub_->prepareStreamedFile(peer, id, name, size);
    if (path.isEmpty()) {
        notify(withCode(DiagnosticCode::OfflineOutboxUnavailable, tr("The Nearby offline outbox is full or unavailable. It can hold up to 12 files and 512 MiB.")));
        return false;
    }
    const auto canceled = std::make_shared<std::atomic_bool>(false);
    snapshots_.insert(id, {peer, canceled});
    const QPointer<LocalTransfers> guard(this);
    auto *app = QCoreApplication::instance();
    snapshotPool_.start([app, guard, peer, id, source, path, size, canceled] {
        bool ok = false;
        if (!canceled->load() && QDir().mkpath(QFileInfo(path).absolutePath())) {
            QFile original(source);
            QSaveFile snapshot(path);
            snapshot.setDirectWriteFallback(false);
            const auto free = QStorageInfo(QFileInfo(path).absolutePath()).bytesAvailable();
            if ((free < 0 || free - size >= 32LL * 1024 * 1024) && isRegularOriginal(source)
                && original.open(QIODevice::ReadOnly) && original.size() == size
                && snapshot.open(QIODevice::WriteOnly)) {
                qint64 saved = 0;
                while (saved < size && !canceled->load()) {
                    const auto data = original.read(qMin(chunkSize, size - saved));
                    if (data.isEmpty() || snapshot.write(data) != data.size()) break;
                    saved += data.size();
                }
                ok = saved == size && original.read(1).isEmpty() && original.error() == QFile::NoError
                    && !canceled->load() && snapshot.commit();
            }
        }
        if (canceled->load() && ok) {
            QFile::remove(path);
            ok = false;
        }
        QMetaObject::invokeMethod(app, [guard, peer, id, path, ok, canceled] {
            if (!guard) { if (ok) QFile::remove(path); return; }
            guard->snapshots_.remove(id);
            if (canceled->load()) { if (ok) QFile::remove(path); return; }
            if (!guard->hub_->completeStreamedPreparation(peer, id, ok)) {
                if (ok) QFile::remove(path);
                guard->hub_->completeStreamedPreparation(peer, id, false);
                return;
            }
            guard->notify(ok ? tr("File queued. It will send when the other device reconnects.")
                             : withCode(DiagnosticCode::OfflineCopyFailed, tr("Could not save an offline copy. Check available storage and file access.")));
            if (ok) guard->flushQueuedOffers();
        }, Qt::QueuedConnection);
    });
    notify(tr("Preparing a local copy for the offline outbox."));
    return true;
}

void LocalTransfers::flushQueuedOffers() {
    const auto now = queueClock_.elapsed();
    for (auto it = retryAfter_.begin(); it != retryAfter_.end();) {
        if (it.value() <= now) it = retryAfter_.erase(it);
        else ++it;
    }
    const auto pending = hub_->queuedStreamedFiles();
    if (pending.isEmpty()) return;
    if (!queuedOffers_.isActive()) queuedOffers_.start();
    if (!hub_->active() || jobs_.size() >= maxTransfers) return;
    for (const auto &entry : pending) {
        const auto row = entry.toMap();
        const auto peer = row.value("peerId").toString();
        const auto id = row.value("messageId").toString();
        if (!hub_->localTransferAvailable(peer) || retryAfter_.value(id) > now) continue;
        if (std::any_of(jobs_.cbegin(), jobs_.cend(), [&](const Job *job) {
            return job->peer == peer && job->client && job->operation == QStringLiteral("offer");
        })) continue;
        const auto path = row.value("archivePath").toString();
        const auto size = row.value("_streamSize").toLongLong();
        if (path.isEmpty() || sizeOf(path) != size) {
            hub_->finishStreamedFile(peer, id, true, false, withCode(DiagnosticCode::OfflineCopyMissing, tr("The queued copy is no longer available.")), {});
            continue;
        }
        if (start(peer, "offer", {}, path, row.value("name").toString(), size, false, id)) return;
    }
}
bool LocalTransfers::browse(const QString &peer) {
    remote_.clear();
    remotePeer_ = peer;
    remoteMessage_.clear();
    ++remoteGeneration_;
    return start(peer, "list");
}
bool LocalTransfers::download(const QString &peer, const QString &id, bool confirmed) {
    if (peer != remotePeer_ || !isId(id)) return false;
    for (const auto &entry : remote_) {
        const auto item = entry.toMap();
        if (item.value("id").toString() != id) continue;
        if (item.value("size").toLongLong() > approvalLimit && !confirmed) return false;
        return start(peer, "get", id, {}, item.value("name").toString(), item.value("size").toLongLong(), confirmed);
    }
    return false;
}
bool LocalTransfers::addShare(const QUrl &file) {
    return addShares({file});
}
bool LocalTransfers::addShares(const QList<QUrl> &files) {
    if (files.isEmpty()) return false;
    int added = 0, skipped = 0;
    for (const auto &file : files) {
        auto path = filePath(file);
        const QFileInfo original(path);
        if (original.isSymLink()) path = original.canonicalFilePath();
        bool alreadyShared = false;
        for (const auto &entry : shares_) {
            if (entry.toMap().value("path").toString() == path) {
                alreadyShared = true;
                break;
            }
        }
        if (alreadyShared) continue;
        if (shares_.size() >= 48 || sizeOf(path) < 0) {
            ++skipped;
            continue;
        }
        shares_.append(QVariantMap{{"id", identity()}, {"name", fileName(file, path)}, {"path", path}});
        ++added;
    }
    if (added) persist();
    if (skipped)
        notify(tr("Added %1; could not share %2. Shares must be readable, with up to 48 files in total.").arg(added).arg(skipped));
    else if (added == 1)
        notify(tr("Added 1 file to your Nearby shares."));
    else if (added)
        notify(tr("Added %1 files to your Nearby shares.").arg(added));
    else
        notify(tr("The selected files are already shared."));
    return skipped == 0;
}
bool LocalTransfers::eraseShare(const QString &id) {
    for (qsizetype i = 0; i < shares_.size(); ++i) {
        if (shares_.at(i).toMap().value("id").toString() != id) continue;
        shares_.removeAt(i);
        persist();
        return true;
    }
    return false;
}
bool LocalTransfers::renameShare(const QString &id, const QString &requestedName) {
    for (auto &entry : shares_) {
        auto row = entry.toMap();
        if (row.value("id").toString() != id) continue;
        const auto previous = row.value("name").toString();
        const auto lastDot = previous.lastIndexOf('.');
        const auto extension = lastDot > 0 ? previous.mid(lastDot) : QString{};
        const auto base = requestedName.trimmed();
        const auto updated = base + extension;
        if (base.isEmpty() || cleanName(updated) != updated || !NearlineAttachment::validName(updated)) {
            notify(tr("Enter a valid shared file name."));
            return false;
        }
        row["name"] = updated;
        entry = row;
        persist();
        notify(tr("Shared label updated. The original file is unchanged."));
        return true;
    }
    return false;
}

void LocalTransfers::removeShare(const QString &id) {
    if (!eraseShare(id)) return;
    for (auto *job : QList<Job *>(jobs_))
        if (!job->client && job->share == id) finish(job, tr("Sharing was revoked"), true);
    notify(tr("File removed from sharing; the original is unchanged."));
}
void LocalTransfers::forgetRemoteShare(const QString &id) {
    // An older list response might have been sent before the file disappeared.
    ++remoteGeneration_;
    for (qsizetype i = remote_.size(); i > 0; --i) {
        if (remote_.at(i - 1).toMap().value("id").toString() == id) remote_.removeAt(i - 1);
    }
}
QVariantList LocalTransfers::shares() const {
    QVariantList list;
    for (const auto &entry : shares_) {
        auto row = entry.toMap();
        const auto size = sizeOf(row.take("path").toString());
        row["size"] = size;
        list.append(row);
    }
    return list;
}
QVariantMap LocalTransfers::externalSharePayload(const QString &id, bool pruneMissing) {
    for (const auto &entry : std::as_const(shares_)) {
        const auto row = entry.toMap();
        if (row.value("id").toString() != id) continue;
        const auto path = row.value("path").toString();
        QFile source(path);
        if (!isRegularOriginal(path) || !source.open(QIODevice::ReadOnly)) {
            if (pruneMissing && sourceDisappearedAfterOpen(path) && eraseShare(id))
                notify(tr("Removed a missing file from sharing."));
            return {};
        }
        const auto name = row.value("name").toString();
        const auto size = source.size();
        if (!NearlineAttachment::validName(name) || size <= 0 || size > NearlineAttachment::maxBytes) return {};
        const auto bytes = source.read(NearlineAttachment::maxBytes + 1);
        if (bytes.size() != size || source.error() != QFileDevice::NoError
            || !isRegularOriginal(path)) return {};
        return {{"name", name}, {"data", QString::fromLatin1(bytes.toBase64())}};
    }
    return {};
}
QJsonObject LocalTransfers::manifest() const {
    QJsonArray rows;
    for (const auto &entry : shares()) {
        const auto row = entry.toMap();
        if (row.value("size").toLongLong() < 0) continue;
        rows.append(QJsonObject{{"id", row.value("id").toString()}, {"name", row.value("name").toString()},
                                {"size", QString::number(row.value("size").toLongLong())}});
    }
    return {{"status", "list"}, {"items", rows}};
}
void LocalTransfers::persist() {
    if (!persist_) return;
    QSettings cfg;
    cfg.setValue("localFiles/shares", shares_);
    cfg.setValue("localFiles/downloads", downloads_);
}
QString LocalTransfers::storedFile(const QString &id, const QString &name) const {
    if (!isId(id)) return {};
    QString fileName = name;
    QString root = directory_; // Legacy rows predate the optional root setting.
    for (const auto &entry : downloads_) {
        const auto row = entry.toMap();
        if (row.value("id").toString() != id) continue;
        if (fileName.isEmpty()) fileName = row.value("name").toString();
        const auto saved = row.value("root").toString();
        if (QDir::isAbsolutePath(saved)) root = saved;
        break;
    }
    if (fileName.isEmpty()) return {};
    const auto canonicalRoot = QFileInfo(root).canonicalFilePath();
    if (canonicalRoot.isEmpty()) return {};
    const auto expected = QDir(canonicalRoot).filePath(id);
    const QFileInfo folder(expected);
    if (!folder.isDir() || folder.isSymLink()
            || QDir::cleanPath(folder.canonicalFilePath()) != QDir::cleanPath(expected)) return {};
    const auto path = QDir(expected).filePath(QStringLiteral("Nearline-") + cleanName(fileName));
    return QFileInfo(path).isSymLink() ? QString{} : path;
}
QString LocalTransfers::downloadLocation() const {
#ifdef Q_OS_ANDROID
    return exportTree_.isEmpty() ? tr("Nearline’s private Downloads") : exportLabel_;
#else
    return QDir::toNativeSeparators(customDirectory_.isEmpty() ? directory_ : customDirectory_);
#endif
}
bool LocalTransfers::customDownloadLocation() const { return !customDirectory_.isEmpty() || !exportTree_.isEmpty(); }
QUrl LocalTransfers::downloadsFolder() const {
    const auto root = customDirectory_.isEmpty() ? directory_ : customDirectory_;
    return (customDirectory_.isEmpty() ? QDir().mkpath(root) : QFileInfo(root).isDir())
        ? QUrl::fromLocalFile(root) : QUrl();
}
bool LocalTransfers::setDownloadsFolder(const QUrl &folder) {
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    Q_UNUSED(folder);
    return false;
#else
    const auto file = folder.isLocalFile() ? QFileInfo(folder.toLocalFile()) : QFileInfo();
    const auto root = file.isDir() ? file.canonicalFilePath() : QString{};
    if (root.isEmpty()) {
        notify(withCode(DiagnosticCode::InvalidDownloadFolder, tr("Choose an existing folder you can write to.")));
        return false;
    }
    QTemporaryFile probe(QDir(root).filePath(QStringLiteral(".nearline-check-XXXXXX")));
    if (!probe.open()) {
        notify(withCode(DiagnosticCode::DownloadFolderNotWritable, tr("Nearline cannot write to that folder.")));
        return false;
    }
    customDirectory_ = root;
    if (persist_) QSettings().setValue("localFiles/downloadDestination", root);
    emit downloadLocationChanged();
    notify(tr("Download folder changed for new transfers."));
    return true;
#endif
}
void LocalTransfers::resetDownloadsFolder() {
    customDirectory_.clear();
    exportTree_.clear();
    exportLabel_.clear();
    if (persist_) {
        QSettings cfg;
        cfg.remove("localFiles/downloadDestination");
        cfg.remove("localFiles/exportTree");
        cfg.remove("localFiles/exportLabel");
    }
    emit downloadLocationChanged();
    notify(tr("New downloads will use Nearline’s default folder."));
}
void LocalTransfers::chooseAndroidDownloadsFolder() {
#ifdef Q_OS_ANDROID
    if (findChild<QTimer *>(QStringLiteral("downloadFolderPickerPoll"), Qt::FindDirectChildrenOnly)) return;
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]() -> QVariant {
        QJniObject::callStaticMethod<jboolean>("com/saeed/nearlinechat/NearlineActivity", "openDownloadFolderPicker", "()Z");
        return {};
    });
    // The result may arrive just before or after Qt's foreground transition.
    // Listen only while the chooser is pending; canceled pickers expire.
    auto *timer = new QTimer(this);
    timer->setObjectName(QStringLiteral("downloadFolderPickerPoll"));
    int attempts = 0;
    connect(timer, &QTimer::timeout, this, [this, timer, attempts]() mutable {
        const auto choice = QJniObject::callStaticObjectMethod("com/saeed/nearlinechat/NearlineActivity",
            "takeDownloadFolderSelection", "()Ljava/lang/String;").toString();
        if (choice.isEmpty()) {
            if (++attempts >= 240) timer->deleteLater();
            return;
        }
        timer->stop();
        timer->deleteLater();
        const auto result = QJsonDocument::fromJson(choice.toUtf8()).object();
        const auto tree = result.value("uri").toString(), label = result.value("label").toString();
        if (tree.isEmpty() || QUrl(tree).scheme() != "content") {
            if (result.contains("error")) notify(withCode(DiagnosticCode::AndroidFolderAccessNotSaved, tr("Could not save access to that folder.")));
            return;
        }
        exportTree_ = tree;
        exportLabel_ = label.isEmpty() ? tr("Selected Android folder") : label;
        if (persist_) {
            QSettings cfg;
            cfg.setValue("localFiles/exportTree", exportTree_);
            cfg.setValue("localFiles/exportLabel", exportLabel_);
        }
        emit downloadLocationChanged();
        notify(tr("New downloads will also be copied to the selected folder."));
    });
    timer->start(500);
#endif
}
void LocalTransfers::exportCompletedDownload(const QString &tree, const QString &path, const QString &name) {
#ifdef Q_OS_ANDROID
    if (tree.isEmpty()) return;
    // Serialize writes so several downloads cannot overload a document provider.
    static QThreadPool exportPool;
    exportPool.setMaxThreadCount(1);
    const QPointer<LocalTransfers> guard(this);
    exportPool.start([tree, path, name, guard] {
        const auto uri = QJniObject::callStaticObjectMethod("com/saeed/nearlinechat/NearlineActivity",
            "exportDownloadToTree", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;",
            QJniObject::fromString(tree).object<jstring>(), QJniObject::fromString(path).object<jstring>(),
            QJniObject::fromString(name).object<jstring>()).toString();
        if (auto *app = QCoreApplication::instance())
            QMetaObject::invokeMethod(app, [guard, exported = !uri.isEmpty()] {
                if (guard && !exported) guard->notify(withCode(DiagnosticCode::DownloadExportFailed, tr("Saved in Nearline. Could not copy to your selected folder; check its availability and permissions.")));
            }, Qt::QueuedConnection);
    });
#else
    Q_UNUSED(tree); Q_UNUSED(path); Q_UNUSED(name);
#endif
}
QUrl LocalTransfers::ownShareUrl(const QString &id) const {
    for (const auto &entry : shares_) {
        const auto row = entry.toMap();
        if (row.value("id").toString() != id) continue;
        const auto path = row.value("path").toString();
        if (!isRegularOriginal(path)) return {};
#ifdef Q_OS_ANDROID
        if (isContentFile(path)) return QUrl(path);
#endif
        return QUrl::fromLocalFile(path);
    }
    return {};
}
QUrl LocalTransfers::copyUrl(const QString &id) const {
    const auto path = storedFile(id);
    return !path.isEmpty() && QFileInfo::exists(path) ? QUrl::fromLocalFile(path) : QUrl();
}
bool LocalTransfers::saveDownloadAs(const QString &id, const QUrl &destination) {
    if (savingCopy_) {
        notify(tr("Wait for the current Save as copy to finish."));
        return false;
    }
    const auto source = copyUrl(id).toLocalFile();
    const auto target = filePath(destination);
    if (source.isEmpty() || target.isEmpty() || QFileInfo(target).canonicalFilePath() == source) {
        notify(tr("Choose a different destination for an available download."));
        return false;
    }
    savingCopy_ = true;
    notify(tr("Saving a copy…"));
    const QPointer<LocalTransfers> guard(this);
    auto *app = QCoreApplication::instance();
    QThreadPool::globalInstance()->start([app, guard, source, target, destination] {
        QFile input(source);
        const auto writeCopy = [&input](QIODevice &output) {
            while (!input.atEnd()) {
                const auto bytes = input.read(256 * 1024);
                if (bytes.isEmpty() || output.write(bytes) != bytes.size()) return false;
            }
            return input.error() == QFileDevice::NoError;
        };
        bool saved = false;
        if (input.open(QIODevice::ReadOnly)) {
#ifdef Q_OS_ANDROID
            if (destination.scheme() == QStringLiteral("content")) {
                QFile output(target);
                saved = output.open(QIODevice::WriteOnly | QIODevice::Truncate) && writeCopy(output) && output.flush();
            } else
#endif
            {
                QSaveFile output(target);
                saved = output.open(QIODevice::WriteOnly) && writeCopy(output) && output.commit();
            }
        }
        QMetaObject::invokeMethod(app, [guard, saved] {
            if (!guard) return;
            guard->savingCopy_ = false;
            guard->notify(saved ? tr("Saved a copy to the location you chose.") : withCode(DiagnosticCode::SaveAsCopyFailed, tr("Could not save a copy; the original download was kept.")));
        }, Qt::QueuedConnection);
    });
    return true;
}
void LocalTransfers::removeDownload(const QString &id, bool removeFile) {
    for (qsizetype i = 0; i < downloads_.size(); ++i) {
        if (downloads_.at(i).toMap().value("id").toString() != id) continue;
        const auto path = storedFile(id);
        if (removeFile && path.isEmpty()) {
            notify(tr("The folder is unavailable. Reconnect it or remove only the history entry."));
            return;
        }
        if (removeFile && QFileInfo::exists(path) && !QFile::remove(path)) {
            notify(withCode(DiagnosticCode::DownloadDeleteFailed, tr("Could not delete the downloaded file.")));
            return;
        }
        if (removeFile && !path.isEmpty()) {
            QDir parent(QFileInfo(path).absolutePath());
            if (parent.cdUp()) parent.rmdir(id);
        }
        downloads_.removeAt(i);
        persist();
        notify(removeFile ? tr("Downloaded copy deleted.") : tr("History entry removed; the file was kept."));
        return;
    }
}
bool LocalTransfers::removeConversationCopy(const QString &peer, const QVariantMap &row) {
    if (row.value("outgoing").toBool() || row.value("kind").toString() != QStringLiteral("file")
        || row.value("peerId").toString() != peer || !row.value("streamed").toBool()) return false;
    const auto path = QDir::cleanPath(row.value("localCopy").toString());
    const auto root = QFileInfo(directory_).canonicalFilePath();
    if (root.isEmpty() || !QDir::isAbsolutePath(path)) return true;
    // Do not touch copies in a user-selected folder; only the private app-managed directory.
    const auto parts = QDir(root).relativeFilePath(path).split('/');
    if (parts.size() != 2 || !isId(parts[0]) || !parts[1].startsWith(QStringLiteral("Nearline-"))) return true;
    const auto folder = QDir(root).filePath(parts[0]);
    const QFileInfo dir(folder), file(path);
    if (!file.exists() && !file.isSymLink()) return true;
    if (dir.isSymLink() || file.isSymLink() || !file.isFile()
        || QDir::cleanPath(dir.canonicalFilePath()) != QDir::cleanPath(folder)
        || file.canonicalFilePath() != path) return false;
    const auto id = parts[0];
    const auto saved = std::find_if(downloads_.cbegin(), downloads_.cend(), [&](const QVariant &entry) {
        return entry.toMap().value("id").toString() == id;
    });
    if (saved != downloads_.cend()) {
        const auto record = saved->toMap();
        if (storedFile(id) != path || (record.contains("peer") && record.value("peer").toString() != peer)
            || (record.contains("transfer") && record.value("transfer") != row.value("messageId"))) return false;
        removeDownload(id, true);
        return !QFileInfo::exists(path);
    }
    // History may outlive the general Downloads index. The locally generated
    // path is still strictly under the app-owned directory.
    if (parts[1] != QStringLiteral("Nearline-") + cleanName(row.value("name").toString())
        || !QFile::remove(path)) return false;
    QDir(root).rmdir(id);
    return true;
}

QVariantList LocalTransfers::tasks() const {
    QVariantList list;
    for (auto *job : jobs_) {
        if (job->name.isEmpty() || !isId(job->id)) continue;
        const bool wait = job->stage == Job::WaitApproval;
        const bool streaming = job->stage == Job::Send || job->stage == Job::Receive || job->stage == Job::Ack;
        const auto moved = job->transferred();
        const qint64 elapsed = job->sample.isValid() ? job->sample.elapsed() : 0;
        const double rate = elapsed >= 350 ? double(moved - job->sampleStart) * 1000.0 / elapsed : 0.0;
        const double eta = !job->paused() && rate > 0 && moved < job->size
            ? double(job->size - moved) / rate : -1;
        const auto status = job->localPaused ? tr("Paused") : job->remotePaused ? tr("Paused by the other device")
            : wait ? tr("Approve incoming file") : job->stage == Job::Reply && job->operation == "offer"
            ? (job->size > approvalLimit ? tr("Waiting for recipient approval") : tr("Connecting"))
            : job->stage == Job::Ack ? tr("Waiting for delivery confirmation")
            : job->stage == Job::Send ? tr("Sending") : job->stage == Job::Receive ? tr("Receiving") : tr("Connecting");
        list.append(QVariantMap{{"id", job->id}, {"name", job->name}, {"size", job->size},
            {"status", status}, {"approve", wait}, {"active", true}, {"moved", moved},
            {"peer", job->peer}, {"direct", job->operation == "offer" || job->operation == "retry"},
            {"download", job->client && (job->operation == "get" || job->operation == "retry")}, {"share", job->share},
            {"streaming", streaming}, {"paused", job->paused()}, {"localPaused", job->localPaused},
            {"pauseSupported", job->pausable && streaming && job->stage != Job::Ack},
            {"canPause", job->pausable && streaming && job->stage != Job::Ack
                && !job->pausePending && (!job->remotePaused || job->localPaused)},
            {"eta", eta}});
    }
    for (const auto &entry : recent_) {
        auto row = entry.toMap();
        const auto id = row.value("id").toString(), peer = row.value("peer").toString();
        if (lookup(id)) continue;
        row["retryable"] = row.value("incomingDirect").toBool()
            && row.value("outcome") != "completed" && !hub_->failedStreamedFile(peer, id, false).isEmpty()
            && !hub_->didReceiveStreamedFile(peer, id);
        list.append(row);
    }
    return list;
}
LocalTransfers::Job *LocalTransfers::lookup(const QString &id) const {
    for (auto *job : jobs_) if (!id.isEmpty() && job->id == id) return job;
    return nullptr;
}
LocalTransfers::Job *LocalTransfers::makeJob(QTcpSocket *socket) {
    auto *job = new Job;
    job->socket = socket;
    socket->setParent(this);
    socket->setReadBufferSize(bufferSize);
    job->timer = new QTimer(socket);
    job->timer->setSingleShot(true);
    jobs_.append(job);
    connect(job->timer, &QTimer::timeout, this, [this, job] {
        const bool waitingApproval = job->stage == Job::Reply && job->size > approvalLimit;
        finish(job, withCode(DiagnosticCode::TransferTimedOut, tr("Transfer timed out")), true, false, !waitingApproval);
    });
    connect(socket, &QTcpSocket::readyRead, this, [this, job] { advance(job); });
    connect(static_cast<QSslSocket *>(socket), &QSslSocket::encryptedBytesWritten, this, [this, job] {
        if (job->stage == Job::Send) pump(job);
    });
    connect(socket, &QTcpSocket::disconnected, this, [this, job] { finish(job, withCode(DiagnosticCode::TransferDisconnected, tr("Connection ended")), true, false, true); });
    connect(socket, &QTcpSocket::errorOccurred, this, [this, job](QAbstractSocket::SocketError error) {
        if (error != QAbstractSocket::RemoteHostClosedError)
            finish(job, withCode(DiagnosticCode::TransferSocketFailure, tr("Could not reach the other device")), true, false, true);
    });
    job->timer->start(10000);
    return job;
}
bool LocalTransfers::start(const QString &peer, const QString &operation, const QString &item,
                           const QString &path, const QString &name, qint64 size, bool approvedLarge,
                           const QString &queuedId) {
    const auto endpoint = hub_->localTransferRoute(peer);
    if (!endpoint.second || jobs_.size() >= maxTransfers) {
        const auto status = withCode(DiagnosticCode::TransferRouteUnavailable, tr("This peer is offline, needs an update, or there are too many transfers."));
        if (operation != "offer" && peer == remotePeer_) remoteMessage_ = status;
        notify(status);
        return false;
    }
    auto *connection = NearlineSecurity::newDirectSocket(this, hub_->nearbyPinnedCertificate(peer));
    if (!connection) { notify(withCode(DiagnosticCode::TransferRouteUnverified, tr("Could not verify the other device’s encrypted file route."))); return false; }
    auto *job = makeJob(connection);
    job->stage = Job::Reply;
    job->client = true;
    job->pausable = true; // Advertised; reply confirms whether a streamed job supports it.
    job->peer = peer;
    job->id = queuedId.isEmpty() ? identity() : queuedId;
    job->queuedOffer = operation == "offer" && !queuedId.isEmpty();
    job->operation = operation;
    job->share = item;
    job->generation = remoteGeneration_;
    job->name = name;
    job->path = path;
    if (operation == "offer" && !isContentFile(path))
        job->sourceModified = QFileInfo(path).lastModified().toMSecsSinceEpoch();
    job->size = size;
    job->approvedLarge = approvedLarge;
    connect(connection, &QSslSocket::encrypted, this, [this, job, item] {
        if (!job->socket->property("nearlineTlsVerified").toBool()) return;
        const QJsonObject request{{"protocol", protocol}, {"from", hub_->localTransferIdentity()}, {"to", job->peer},
            {"id", job->id}, {"op", job->operation}, {"item", item}, {"name", job->name}, {"large", job->approvedLarge},
            {"size", QString::number(job->size)}, {"pause", true}};
        if (!writeLine(job->socket, request)) { finish(job, withCode(DiagnosticCode::TransferStartFailed, tr("Could not start transfer")), true); return; }
        job->timer->start(job->operation == "offer" && job->size > approvalLimit ? 120000 : 10000);
    });
    const auto status = operation == "list" ? tr("Loading shared files...") : tr("Transfer requested");
    if (operation != "offer" && peer == remotePeer_) remoteMessage_ = status;
    if ((operation == "offer" || operation == "get" || operation == "retry")
        && !hub_->beginStreamedFile(peer, job->id, name, operation == "offer", operation == "get", size)
        && (job->queuedOffer || operation == "retry")) {
        finish(job, withCode(DiagnosticCode::TransferUpdateFailed, tr("Could not update this transfer.")), true);
        return false;
    }
    rememberTransfer(job, QStringLiteral("interrupted"), tr("Interrupted before confirmation"));
    notify(status);
    connection->connectToHostEncrypted(endpoint.first.toString(), endpoint.second);
    return true;
}
bool LocalTransfers::beginReceive(Job *job) {
    if (job->size < 0 || (customDirectory_.isEmpty() && !QDir().mkpath(directory_))) return false;
    const auto root = QFileInfo(customDirectory_.isEmpty() ? directory_ : customDirectory_).canonicalFilePath();
    if (root.isEmpty()) return false;
    const auto avail = QStorageInfo(root).bytesAvailable();
    if (avail >= 0 && job->size > avail) return false;
    const auto copy = identity();
    if (!QDir(root).mkdir(copy)) return false;
    job->copyId = copy;
    job->destinationRoot = root;
    job->destinationPath = QDir(root).filePath(copy + QStringLiteral("/Nearline-") + cleanName(job->name));
    job->exportTree = exportTree_;
    job->destination = std::make_unique<QSaveFile>(job->destinationPath);
    return job->destination->open(QIODevice::WriteOnly);
}
void LocalTransfers::accept(const QString &id) {
    auto *job = lookup(id);
    if (!job || job->stage != Job::WaitApproval) return;
    if (!beginReceive(job) || !writeLine(job->socket, {{"status","accept"}, {"pause", job->pausable}})) {
        finish(job, withCode(DiagnosticCode::TransferDestinationUnavailable, tr("Not enough storage or could not open destination")), true); return;
    }
    job->stage = Job::Receive;
    updatePause(job);
}
void LocalTransfers::decline(const QString &id) {
    auto *job = lookup(id);
    if (!job || job->stage != Job::WaitApproval) return;
    writeLine(job->socket, {{"status", "declined"}});
    finish(job, tr("Declined"));
}
void LocalTransfers::cancelChatOffers(const QString &peerId) {
    if (peerId.isEmpty()) return;
    QStringList offers;
    for (const auto *job : jobs_) {
        if (job->peer == peerId && job->operation == QStringLiteral("offer")) offers.append(job->id);
    }
    for (const auto &id : offers) cancel(id);
}

void LocalTransfers::cancel(const QString &id) {
    if (auto *job = lookup(id)) finish(job, tr("Canceled"), true);
}
void LocalTransfers::setPaused(const QString &id, bool paused) {
    auto *job = lookup(id);
    if (!job || !job->pausable || job->pausePending || job->localPaused == paused
        || (job->stage != Job::Send && job->stage != Job::Receive)) return;
    const auto endpoint = hub_->localTransferRoute(job->peer);
    if (!endpoint.second) { notify(withCode(DiagnosticCode::TransferControlPeerUnavailable, tr("The other device is not reachable."))); return; }
    auto *socket = NearlineSecurity::newDirectSocket(this, hub_->nearbyPinnedCertificate(job->peer));
    if (!socket) { notify(withCode(DiagnosticCode::TransferRouteUnverified, tr("Could not verify the other device’s encrypted file route."))); return; }
    job->controlSocket = socket;
    socket->setReadBufferSize(headerLimit);
    const auto sequence = ++job->pauseSequence;
    const bool previous = job->localPaused;
    if (paused) job->localPaused = true;
    job->pausePending = true;
    // File payloads are streamed as bytes inside TLS. Use a short
    // second authenticated TLS connection for flow control.
    const QJsonObject request{{"protocol", protocol}, {"from", hub_->localTransferIdentity()},
        {"to", job->peer}, {"id", identity()}, {"op", "flow"}, {"item", id},
        {"sequence", sequence}, {"paused", paused}};
    const auto complete = [this, socket, id, sequence, previous, paused](bool ok) {
        socket->disconnect(this);
        if (auto *deadline = socket->findChild<QTimer*>()) deadline->stop();
        socket->abort();
        socket->deleteLater();
        auto *active = lookup(id);
        if (!active || active->pauseSequence != sequence) return;
        active->controlSocket = nullptr;
        active->pausePending = false;
        if (!ok) {
            // The remote may have applied the command without a usable reply.
            // End instead of leaving the two devices in contradictory states.
            active->localPaused = previous;
            finish(active, withCode(DiagnosticCode::TransferControlNotConfirmed, tr("The other device did not confirm the transfer control.")), true);
            return;
        }
        active->localPaused = paused;
        updatePause(active);
    };
    auto *timer = new QTimer(socket);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, socket, [complete] { complete(false); });
    connect(socket, &QSslSocket::encrypted, this, [socket, request, complete] {
        if (!socket->property("nearlineTlsVerified").toBool() || !writeLine(socket, request)) complete(false);
    });
    connect(socket, &QTcpSocket::readyRead, this, [socket, complete] {
        if (!socket->canReadLine()) return;
        const auto obj = QJsonDocument::fromJson(socket->readLine()).object();
        complete(obj.value("status").toString() == "flow-ok");
    });
    connect(socket, &QTcpSocket::disconnected, this, [complete] { complete(false); });
    connect(socket, &QTcpSocket::errorOccurred, this, [complete] { complete(false); });
    // Do not resume locally until the remote acknowledges the command.
    if (paused) updatePause(job);
    else emit changed();
    if (lookup(id) != job) return;
    timer->start(5000);
    socket->connectToHostEncrypted(endpoint.first.toString(), endpoint.second);
}
void LocalTransfers::updatePause(Job *job) {
    job->sampleStart = job->transferred();
    job->sample.restart();
    job->timer->start(job->paused() ? pausedTimeout : transferTimeout);
    if (!job->paused()) {
        const auto id = job->id;
        QTimer::singleShot(0, job->socket, [this, id] {
            if (auto *active = lookup(id)) {
                if (active->stage == Job::Send) pump(active);
                else if (active->stage == Job::Receive || active->stage == Job::Ack) advance(active);
            }
        });
    }
    reportProgress(job, true);
}
// Only record start/finish transitions, not every progress update. The durable
// start marker is shown as interrupted if the process dies before completion.
void LocalTransfers::rememberTransfer(Job *job, const QString &state, const QString &status) {
    if (!isId(job->id) || !isId(job->peer) || job->name.isEmpty()
        || (job->operation != "offer" && job->operation != "get" && job->operation != "retry")) return;
    if (state == "interrupted" && job->journaled) return;
    job->journaled = true;
    for (qsizetype i = recent_.size(); i > 0; --i) {
        const auto row = recent_.at(i - 1).toMap();
        if (row.value("id") == job->id && row.value("peer") == job->peer) recent_.removeAt(i - 1);
    }
    const bool incomingDirect = (job->operation == "offer" && !job->client)
        || (job->operation == "retry" && job->client);
    recent_.prepend(QVariantMap{{"id", job->id}, {"peer", job->peer}, {"name", cleanName(job->name)},
        {"size", job->size}, {"status", status}, {"active", false}, {"outcome", state},
        {"incomingDirect", incomingDirect}, {"timeMs", QDateTime::currentMSecsSinceEpoch()}});
    while (recent_.size() > maxTransferHistory) recent_.removeLast();
    if (persist_) {
        QSettings cfg;
        cfg.setValue("localFiles/transferHistory", recent_);
        cfg.sync();
    }
}
void LocalTransfers::reportProgress(Job *job, bool force) {
    rememberTransfer(job, QStringLiteral("interrupted"), tr("Interrupted before confirmation"));
    const bool hasBytes = job->transferred() > 0;
    if (force || (hasBytes && !job->reportedBytes) || !job->ui.isValid() || job->ui.elapsed() >= 250) {
        job->reportedBytes = hasBytes;
        job->ui.restart();
        emit changed();
    }
}
void LocalTransfers::finish(Job *job, const QString &status, bool abort, bool delivered, bool retry) {
    if (!jobs_.removeOne(job)) return;
    if (job->operation == "offer" || job->operation == "get" || job->operation == "retry") {
        const bool outgoing = job->operation == "offer" ? job->client : !job->client;
        const auto copy = delivered ? (outgoing ? job->path : job->destinationPath) : QString();
        if (job->queuedOffer && retry && outgoing && !delivered) {
            retryAfter_[job->id] = queueClock_.elapsed() + 3000;
            if (!queuedOffers_.isActive()) queuedOffers_.start();
        } else retryAfter_.remove(job->id);
        hub_->finishStreamedFile(job->peer, job->id, outgoing, delivered, status, copy, retry);
        if (outgoing && (job->operation == "offer" || job->operation == "retry")) {
            if (delivered) {
                retrySources_.remove(job->id);
            } else if (retry && !job->queuedOffer && !isContentFile(job->path)
                       && job->sourceModified > 0 && !job->path.isEmpty()) {
                const auto now = queueClock_.elapsed();
                for (auto it = retrySources_.begin(); it != retrySources_.end();) {
                    if (it->deadline <= now) it = retrySources_.erase(it);
                    else ++it;
                }
                if (retrySources_.size() < 48 || retrySources_.contains(job->id))
                    retrySources_.insert(job->id, {job->peer, job->path, job->name, job->size,
                        job->sourceModified, now + 30 * 60 * 1000});
            }
        }
    }
    if (job->client && job->peer == remotePeer_ &&
        (job->operation == "get" || (job->operation == "list" && job->generation == remoteGeneration_)))
        remoteMessage_ = status;
    if (!status.isEmpty())
        rememberTransfer(job, delivered ? QStringLiteral("completed") : QStringLiteral("incomplete"), status);
    job->timer->stop();
    if (auto *control = job->controlSocket) {
        control->disconnect(this);
        if (auto *deadline = control->findChild<QTimer*>()) deadline->stop();
        control->abort();
        control->deleteLater();
    }
    auto *socket = job->socket;
    socket->disconnect(this);
    if (abort) socket->abort();
    else socket->disconnectFromHost();
    if (socket->state() == QAbstractSocket::UnconnectedState) socket->deleteLater();
    else {
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        QTimer::singleShot(4000, socket, [socket] { socket->abort(); socket->deleteLater(); });
    }
    const auto copy = job->copyId;
    const auto root = job->destinationRoot;
    delete job;
    if (!copy.isEmpty() && !root.isEmpty()) QDir(root).rmdir(copy); // Removes empty directory only.
    if (!status.isEmpty()) notify(status);
}
void LocalTransfers::pump(Job *job) {
    auto *socket = job->socket;
    if (!job->source || job->stage != Job::Send || job->paused()) return;
    if (job->moved == job->size && pendingWireBytes(socket) == 0) {
        job->stage = Job::Ack;
        job->timer->start(transferTimeout);
        updatePause(job);
        return;
    }
    while (job->moved < job->size && pendingWireBytes(socket) < bufferSize) {
        const auto count = qMin(chunkSize, job->size - job->moved);
        const auto bytes = job->source->read(count);
        if (bytes.size() != count || socket->write(bytes) != count) {
            finish(job, withCode(DiagnosticCode::TransferSourceReadFailed, tr("The original file changed or transfer was interrupted")), true);
            return;
        }
        job->moved += count;
    }
    job->timer->start(transferTimeout);
    reportProgress(job);
}
void LocalTransfers::advance(Job *job) {
    auto *socket = job->socket;
    if (job->stage == Job::WaitApproval) {
        // Legitimate sender waits for an explicit accept control frame.
        if (socket->bytesAvailable()) finish(job, withCode(DiagnosticCode::TransferDataBeforeApproval, tr("Data arrived before approval")), true);
        return;
    }
    if (job->stage == Job::Send || (job->paused() && (job->stage == Job::Receive || job->stage == Job::Ack))) return;
    if (job->stage != Job::Receive) {
        if (!socket->canReadLine()) {
            if (socket->bytesAvailable() >= headerLimit) finish(job, withCode(DiagnosticCode::TransferRequestInvalid, tr("Invalid transfer request")), true);
            return;
        }
        const auto line = socket->readLine(headerLimit + 1);
        const auto doc = QJsonDocument::fromJson(line);
        const auto obj = doc.object();
        if (!line.endsWith('\n') || line.size() > headerLimit || !doc.isObject()) {
            finish(job, withCode(DiagnosticCode::TransferMessageInvalid, tr("Invalid transfer message")), true); return;
        }
        const auto status = obj.value("status").toString();
        if (job->stage == Job::Ack) {
            if (status != "done") { finish(job, withCode(DiagnosticCode::RecipientSaveFailed, tr("Recipient could not save the file")), true); return; }
            finish(job, tr("Delivered"), false, true);
            return;
        }
        if (job->stage == Job::Reply) {
            if (job->queuedOffer && status == "done") {
                finish(job, tr("Delivered"), false, true);
                return;
            }
            if (job->operation == "offer" && status == "accept") {
                job->source = std::make_unique<QFile>(job->path);
                if (!job->source->open(QIODevice::ReadOnly) || job->source->size() != job->size) {
                    finish(job, withCode(DiagnosticCode::TransferSourceChanged, tr("The original file is no longer available or changed size")), true); return;
                }
                job->pausable = obj.value("pause").toBool();
                job->stage = Job::Send;
                updatePause(job);
                return;
            }
            if (job->operation == "list" && status == "list") {
                if (remotePeer_ == job->peer && job->generation == remoteGeneration_) {
                    remote_.clear();
                    for (const auto &raw : obj.value("items").toArray()) {
                        const auto row = raw.toObject();
                        const auto id = row.value("id").toString();
                        const auto size = dataSize(row.value("size"));
                        if (!isId(id) || size < 0 || remote_.size() == 48) continue;
                        remote_.append(QVariantMap{{"id", id}, {"size", size},
                            {"name", cleanName(row.value("name").toString())}});
                    }
                }
                finish(job, tr("Shared files loaded"));
                return;
            }
            if (job->operation == "get" && status == "gone") {
                if (remotePeer_ == job->peer) forgetRemoteShare(job->share);
                finish(job, tr("The shared file was removed or moved. It is no longer listed."));
                return;
            }
            if (job->operation == "get" && status == "changed") {
                finish(job, tr("The shared file changed. Reload the list before trying again."));
                return;
            }
            if (job->operation == "get" && status == "unavailable") {
                finish(job, tr("The owner’s device cannot open this file right now. Try again later."));
                return;
            }
            if ((job->operation == "get" || job->operation == "retry") && status == "data") {
                const auto actual = dataSize(obj.value("size"));
                if (actual != job->size || (actual > approvalLimit && !job->approvedLarge) || !beginReceive(job)) {
                    finish(job, tr("File changed or not enough space"), true); return;
                }
                job->pausable = obj.value("pause").toBool();
                job->stage = Job::Receive;
                updatePause(job);
                return;
            } else {
                if (job->operation == "retry")
                    finish(job, tr("The sender no longer has this transfer. Ask them to send the file again."));
                else if (job->operation == "get" && status == "missing")
                    finish(job, tr("File unavailable. Reload the shared list to check what the owner still offers."));
                else
                    finish(job, status == "declined" ? tr("Recipient declined") : tr("File unavailable"));
                return;
            }
        } else {
            const auto from = obj.value("from").toString(), id = obj.value("id").toString();
            if (obj.value("protocol").toString() != protocol || obj.value("to").toString() != hub_->localTransferIdentity()
                || !isId(id) || lookup(id) || !hub_->localTransferPeer(from, socket->peerAddress())
                || !hub_->matchesNearbyCertificate(from, static_cast<QSslSocket *>(socket)->peerCertificate())
                || socket->bytesAvailable()) {
                finish(job, withCode(DiagnosticCode::TransferUnknown, tr("Unknown Nearby transfer")), true);
                return;
            }
            job->peer = from;
            job->id = id;
            job->operation = obj.value("op").toString();
            job->pausable = obj.value("pause").toBool();
            if (job->operation == "flow") {
                auto *target = lookup(obj.value("item").toString());
                const auto seq = obj.value("sequence").toInt();
                const bool valid = target && target != job && target->peer == from && target->pausable
                    && (target->stage == Job::Send || target->stage == Job::Receive || target->stage == Job::Ack
                        || (target->stage == Job::Reply && (target->operation == "offer" || target->operation == "get" || target->operation == "retry")))
                    && obj.value("paused").isBool() && seq > 0;
                writeLine(socket, {{"status", valid ? "flow-ok" : "flow-failed"}});
                finish(job, QString());
                if (valid && seq > target->remotePauseSequence) {
                    target->remotePauseSequence = seq;
                    target->remotePaused = obj.value("paused").toBool();
                    if (target->stage != Job::Reply) updatePause(target);
                }
                return;
            }
            if (jobs_.size() > maxTransfers) {
                writeLine(socket, {{"status", "busy"}});
                finish(job, QString());
                return;
            }
            if (job->operation == "retry") {
                const auto record = retrySources_.value(id);
                const auto row = hub_->failedStreamedFile(from, id, true);
                const QFileInfo original(record.path);
                if (record.peer != from || record.deadline <= queueClock_.elapsed()
                    || row.isEmpty() || record.bytes != dataSize(obj.value("size"))
                    || (record.bytes > approvalLimit && !obj.value("large").toBool())
                    || !isRegularOriginal(record.path) || original.size() != record.bytes
                    || original.lastModified().toMSecsSinceEpoch() != record.modified) {
                    writeLine(socket, {{"status", "missing"}});
                    finish(job, {});
                    return;
                }
                job->source = std::make_unique<QFile>(record.path);
                if (!job->source->open(QIODevice::ReadOnly) || job->source->size() != record.bytes
                    || !hub_->beginStreamedFile(from, id, record.name, true, false, record.bytes)) {
                    writeLine(socket, {{"status", "unavailable"}});
                    finish(job, {});
                    return;
                }
                job->path = record.path;
                job->name = record.name;
                job->size = record.bytes;
                job->sourceModified = record.modified;
                if (!writeLine(socket, {{"status", "data"}, {"size", QString::number(job->size)}, {"pause", job->pausable}})) {
                    finish(job, withCode(DiagnosticCode::TransferOfferReadFailed, tr("Could not start transfer")), true, false, true);
                    return;
                }
                job->stage = Job::Send;
                updatePause(job);
                return;
            }
            if (job->operation == "list") {
                writeLine(socket, manifest());
                finish(job, tr("Shared list sent"));
                return;
            }
            if (job->operation == "get") {
                const auto item = obj.value("item").toString();
                for (const auto &entry : shares_) {
                    const auto row = entry.toMap();
                    if (row.value("id").toString() != item) continue;
                    job->share = item;
                    job->path = row.value("path").toString();
                    job->name = row.value("name").toString();
                    break;
                }
                if (job->share.isEmpty() || definitelyGone(job->path)) {
                    const bool removed = !job->share.isEmpty() && eraseShare(job->share);
                    writeLine(socket, {{"status", "gone"}});
                    finish(job, removed ? tr("Removed a missing file from sharing.") : tr("Shared file no longer listed."));
                    return;
                }
                if (isRegularOriginal(job->path)) job->source = std::make_unique<QFile>(job->path);
                if (!job->source || !job->source->open(QIODevice::ReadOnly)) {
                    // The file can disappear between checking the entry and opening it.
                    const bool gone = sourceDisappearedAfterOpen(job->path);
                    if (gone) eraseShare(job->share);
                    writeLine(socket, {{"status", gone ? "gone" : "unavailable"}});
                    finish(job, gone ? tr("Removed a missing file from sharing.") : tr("Could not read the shared file."));
                    return;
                }
                job->size = job->source->size();
                if (job->size != dataSize(obj.value("size"))
                    || (job->size > approvalLimit && !obj.value("large").toBool())) {
                    writeLine(socket, {{"status", "changed"}});
                    finish(job, tr("Shared file changed; a refreshed request is needed."));
                    return;
                }
                if (!writeLine(socket, {{"status", "data"}, {"size", QString::number(job->size)}, {"pause", job->pausable}})) {
                    finish(job, withCode(DiagnosticCode::SharedDownloadStartFailed, tr("Could not start transfer")), true);
                    return;
                }
                job->stage = Job::Send;
                hub_->beginStreamedFile(job->peer, job->id, job->name, true, true, job->size);
                updatePause(job);
                return;
            }
            if (job->operation != "offer" || (job->size = dataSize(obj.value("size"))) < 0) {
                finish(job, withCode(DiagnosticCode::TransferRequestInvalid, tr("Invalid transfer request")), true);
                return;
            }
            job->name = cleanName(obj.value("name").toString());
            const bool downloaded = std::any_of(downloads_.cbegin(), downloads_.cend(), [&](const QVariant &entry) {
                const auto row = entry.toMap();
                return row.value("transfer").toString() == job->id && row.value("peer").toString() == job->peer;
            });
            if (downloaded || hub_->didReceiveStreamedFile(job->peer, job->id)) {
                writeLine(socket, {{"status", "done"}});
                finish(job, {});
                return;
            }
            job->stage = Job::WaitApproval;
            hub_->beginStreamedFile(job->peer, job->id, job->name, false, false, job->size);
            rememberTransfer(job, QStringLiteral("interrupted"), tr("Interrupted before confirmation"));
            if (job->size > approvalLimit) {
                job->timer->start(115000);
                emit changed();
                emit incomingOffer();
            } else accept(job->id);
            return;
        }
    }
    while (!job->paused() && job->moved < job->size && socket->bytesAvailable()) {
        const auto chunk = socket->read(qMin(job->size - job->moved, bufferSize));
        if (chunk.isEmpty() || job->destination->write(chunk) != chunk.size()) {
            finish(job, withCode(DiagnosticCode::TransferOutputCommitFailed, tr("Could not save this file")), true); return;
        }
        job->moved += chunk.size();
        job->timer->start(transferTimeout);
    }
    if (job->paused() || job->moved != job->size) {
        reportProgress(job);
        return;
    }
    if (socket->bytesAvailable() || !job->destination->commit()) {
        finish(job, withCode(DiagnosticCode::TransferOutputWriteFailed, tr("File data could not be saved")), true); return;
    }
    if (downloads_.size() == 250) downloads_.removeLast();
    QVariantMap saved{{"id", job->copyId}, {"name", job->name}, {"size", job->size},
                      {"date", QDateTime::currentDateTime().toString(Qt::ISODate)}, {"root", job->destinationRoot}};
    if (job->operation == QStringLiteral("offer") || job->operation == QStringLiteral("get") || job->operation == QStringLiteral("retry")) {
        saved["transfer"] = job->id;
        saved["peer"] = job->peer;
    }
    downloads_.prepend(saved);
    persist();
    exportCompletedDownload(job->exportTree, job->destinationPath, job->name);
    writeLine(socket, {{"status", "done"}});
    finish(job, tr("Saved to Downloads"), false, true);
}
