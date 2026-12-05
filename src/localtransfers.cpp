#include <QNetworkProxy>
#include "localtransfers.h"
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
#include <QTimer>
#include <QUuid>
#include <cmath>
#include <memory>
#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif

namespace {
constexpr qint64 approvalLimit = 100'000'000;
constexpr qint64 bufferSize = 256 * 1024;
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
        if (c.category() == QChar::Other_Control || c.category() == QChar::Other_Format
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
    if (file.scheme() == QStringLiteral("content") && label.isEmpty()) label = file.fileName();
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
bool writeLine(QTcpSocket *socket, const QJsonObject &obj) {
    const auto bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
    return bytes.size() <= headerLimit && socket->write(bytes) == bytes.size();
}
}

struct LocalTransfers::Job {
    enum Stage { Incoming, Reply, WaitApproval, Send, Receive, Ack };
    QTcpSocket *socket = nullptr;
    QTimer *timer = nullptr;
    Stage stage = Incoming;
    QString id, copyId, peer, operation, share, name, path;
    qint64 size = -1, moved = 0, lastUi = 0;
    bool approvedLarge = false, client = false;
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
        const auto saved = cfg.value("localFiles/shares").toList();
        for (const auto &row : saved) {
            if (shares_.size() == 48) break;
            if (isId(row.toMap().value("id").toString())) shares_.append(row);
        }
        const auto known = cfg.value("localFiles/downloads").toList();
        for (const auto &row : known) {
            if (downloads_.size() == 250) break;
            if (isId(row.toMap().value("id").toString())) downloads_.append(row);
        }
    }
    server_.setMaxPendingConnections(12);
    connect(&server_, &QTcpServer::newConnection, this, [this] {
        while (auto *socket = server_.nextPendingConnection()) {
            if (!hub_->active() || jobs_.size() >= 12) { socket->abort(); socket->deleteLater(); continue; }
            makeJob(socket);
        }
    });
    server_.setProxy(QNetworkProxy::NoProxy);
    if (server_.listen(QHostAddress::AnyIPv4))
        hub_->setLocalTransferPort(server_.serverPort());
    connect(hub_, &PeerHub::activeChanged, this, [this] {
        if (!hub_->active()) {
            const auto running = jobs_;
            for (auto *job : running) finish(job, tr("Nearby is paused."), true);
            remote_.clear();
            remotePeer_.clear();
            remoteMessage_.clear();
            ++remoteGeneration_;
            emit changed();
        }
    });
}
LocalTransfers::~LocalTransfers() {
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
    if (prepared.isEmpty()) { notify(tr("That file could not be opened.")); return false; }
    return start(peer, "offer", {}, filePath(file), prepared.value("name").toString(), prepared.value("size").toLongLong());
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
    if (fileName.isEmpty()) {
        for (const auto &entry : downloads_) {
            const auto row = entry.toMap();
            if (row.value("id").toString() == id) { fileName = row.value("name").toString(); break; }
        }
    }
    if (fileName.isEmpty()) return {};
    // Prefix keeps Windows special filenames (CON, NUL, etc.) as ordinary files.
    return QDir(directory_).filePath(id + QStringLiteral("/Nearline-") + cleanName(fileName));
}
QUrl LocalTransfers::downloadsFolder() const {
    return QDir().mkpath(directory_) ? QUrl::fromLocalFile(directory_) : QUrl();
}
QUrl LocalTransfers::copyUrl(const QString &id) const {
    const auto path = storedFile(id);
    return !path.isEmpty() && QFileInfo::exists(path) ? QUrl::fromLocalFile(path) : QUrl();
}
void LocalTransfers::removeDownload(const QString &id, bool removeFile) {
    for (qsizetype i = 0; i < downloads_.size(); ++i) {
        if (downloads_.at(i).toMap().value("id").toString() != id) continue;
        const auto path = storedFile(id);
        if (removeFile && QFileInfo::exists(path) && !QFile::remove(path)) {
            notify(tr("Could not delete the downloaded file."));
            return;
        }
        if (removeFile) QDir(directory_).rmdir(id);
        downloads_.removeAt(i);
        persist();
        notify(removeFile ? tr("Downloaded copy deleted.") : tr("History entry removed; the file was kept."));
        return;
    }
}
QVariantList LocalTransfers::tasks() const {
    QVariantList list;
    for (auto *job : jobs_) {
        if (job->name.isEmpty() || !isId(job->id)) continue;
        const bool wait = job->stage == Job::WaitApproval;
        const auto status = wait ? tr("Approve incoming file") : job->stage == Job::Reply && job->operation == "offer"
            ? (job->size > approvalLimit ? tr("Waiting for recipient approval") : tr("Connecting"))
            : job->stage == Job::Ack ? tr("Waiting for delivery confirmation") : tr("Transferring");
        list.append(QVariantMap{{"id", job->id}, {"name", job->name}, {"size", job->size},
            {"status", status}, {"approve", wait}, {"active", true}, {"moved", job->moved}});
    }
    for (const auto &entry : recent_) list.append(entry);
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
    connect(job->timer, &QTimer::timeout, this, [this, job] { finish(job, tr("Transfer timed out"), true); });
    connect(socket, &QTcpSocket::readyRead, this, [this, job] { advance(job); });
    connect(socket, &QTcpSocket::bytesWritten, this, [this, job] { if (job->stage == Job::Send) pump(job); });
    connect(socket, &QTcpSocket::disconnected, this, [this, job] { finish(job, tr("Connection ended"), true); });
    connect(socket, &QTcpSocket::errorOccurred, this, [this, job] { finish(job, tr("Could not reach the other device"), true); });
    job->timer->start(10000);
    return job;
}
bool LocalTransfers::start(const QString &peer, const QString &operation, const QString &item,
                           const QString &path, const QString &name, qint64 size, bool approvedLarge) {
    const auto endpoint = hub_->localTransferRoute(peer);
    if (!endpoint.second || jobs_.size() >= 12) {
        const auto status = tr("This peer is offline, needs an update, or there are too many transfers.");
        if (operation != "offer" && peer == remotePeer_) remoteMessage_ = status;
        notify(status);
        return false;
    }
    auto *job = makeJob(new QTcpSocket(this));
    job->socket->setProxy(QNetworkProxy::NoProxy);
    job->stage = Job::Reply;
    job->client = true;
    job->peer = peer;
    job->id = identity();
    job->operation = operation;
    job->share = item;
    job->generation = remoteGeneration_;
    job->name = name;
    job->path = path;
    job->size = size;
    job->approvedLarge = approvedLarge;
    connect(job->socket, &QTcpSocket::connected, this, [this, job, item] {
        const QJsonObject request{{"protocol", protocol}, {"from", hub_->localTransferIdentity()}, {"to", job->peer},
            {"id", job->id}, {"op", job->operation}, {"item", item}, {"name", job->name}, {"large", job->approvedLarge},
            {"size", QString::number(job->size)}};
        if (!writeLine(job->socket, request)) { finish(job, tr("Could not start transfer"), true); return; }
        job->timer->start(job->operation == "offer" && job->size > approvalLimit ? 120000 : 10000);
    });
    const auto socket = job->socket;
    const auto status = operation == "list" ? tr("Loading shared files...") : tr("Transfer requested");
    if (operation != "offer" && peer == remotePeer_) remoteMessage_ = status;
    notify(status);
    socket->connectToHost(endpoint.first, endpoint.second);
    return true;
}
bool LocalTransfers::beginReceive(Job *job) {
    if (job->size < 0 || !QDir().mkpath(directory_)) return false;
    const auto avail = QStorageInfo(directory_).bytesAvailable();
    if (avail >= 0 && job->size > avail) return false;
    job->copyId = identity();
    if (!QDir(directory_).mkpath(job->copyId)) return false;
    job->destination = std::make_unique<QSaveFile>(storedFile(job->copyId, job->name));
    return job->destination->open(QIODevice::WriteOnly);
}
void LocalTransfers::accept(const QString &id) {
    auto *job = lookup(id);
    if (!job || job->stage != Job::WaitApproval) return;
    if (!beginReceive(job) || !writeLine(job->socket, {{"status","accept"}})) {
        finish(job, tr("Not enough storage or could not open destination"), true); return;
    }
    job->stage = Job::Receive;
    job->timer->start(30000);
    const auto socket = job->socket;
    QTimer::singleShot(0, socket, [this, id] { if (auto *active = lookup(id)) advance(active); });
    emit changed();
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
void LocalTransfers::finish(Job *job, const QString &status, bool abort) {
    if (!jobs_.removeOne(job)) return;
    if (job->client && job->peer == remotePeer_ &&
        (job->operation == "get" || (job->operation == "list" && job->generation == remoteGeneration_)))
        remoteMessage_ = status;
    if (!job->name.isEmpty() && !job->id.isEmpty()) {
        if (recent_.size() == 16) recent_.removeLast();
        recent_.prepend(QVariantMap{{"id", job->id}, {"name", job->name}, {"size", job->size},
                                  {"status", status}, {"active", false}});
    }
    job->timer->stop();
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
    delete job;
    if (!copy.isEmpty()) QDir(directory_).rmdir(copy); // Removes empty directory only.
    notify(status);
}
void LocalTransfers::pump(Job *job) {
    auto *socket = job->socket;
    if (!job->source || job->stage != Job::Send) return;
    if (job->moved == job->size) {
        if (socket->bytesToWrite() == 0) {
            job->stage = Job::Ack;
            job->timer->start(30000);
            if (socket->bytesAvailable()) advance(job);
        }
        return;
    }
    if (socket->bytesToWrite() >= bufferSize) return;
    const auto count = qMin(bufferSize, job->size - job->moved);
    const auto bytes = job->source->read(count);
    if (bytes.size() != count || socket->write(bytes) != count) {
        finish(job, tr("The original file changed or transfer was interrupted"), true);
        return;
    }
    job->moved += count;
    job->timer->start(30000);
    // Keep progress updates light enough for large file transfers.
    if (job->moved == job->size || job->moved - job->lastUi >= 4 * 1024 * 1024) {
        job->lastUi = job->moved;
        emit changed();
    }
}
void LocalTransfers::advance(Job *job) {
    auto *socket = job->socket;
    if (job->stage == Job::WaitApproval) {
        // Legitimate sender waits for an explicit accept control frame.
        if (socket->bytesAvailable()) finish(job, tr("Data arrived before approval"), true);
        return;
    }
    if (job->stage == Job::Send) return;
    if (job->stage != Job::Receive) {
        if (!socket->canReadLine()) {
            if (socket->bytesAvailable() >= headerLimit) finish(job, tr("Invalid transfer request"), true);
            return;
        }
        const auto line = socket->readLine(headerLimit + 1);
        const auto doc = QJsonDocument::fromJson(line);
        const auto obj = doc.object();
        if (!line.endsWith('\n') || line.size() > headerLimit || !doc.isObject()) {
            finish(job, tr("Invalid transfer message"), true); return;
        }
        const auto status = obj.value("status").toString();
        if (job->stage == Job::Ack) {
            if (status != "done") { finish(job, tr("Recipient could not save the file"), true); return; }
            if (job->operation == "offer")
                hub_->recordStreamedFile(job->peer, job->id, job->name,
                    QFileInfo(job->path).isAbsolute() ? job->path : QString(), true);
            finish(job, tr("Delivered"));
            return;
        }
        if (job->stage == Job::Reply) {
            if (job->operation == "offer" && status == "accept") {
                job->source = std::make_unique<QFile>(job->path);
                if (!job->source->open(QIODevice::ReadOnly) || job->source->size() != job->size) {
                    finish(job, tr("The original file is no longer available or changed size"), true); return;
                }
                job->stage = Job::Send;
                job->timer->start(30000);
                pump(job);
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
            if (job->operation == "get" && status == "data") {
                const auto actual = dataSize(obj.value("size"));
                if (actual != job->size || (actual > approvalLimit && !job->approvedLarge) || !beginReceive(job)) {
                    finish(job, tr("File changed or not enough space"), true); return;
                }
                job->stage = Job::Receive;
                job->timer->start(30000);
            } else {
                if (job->operation == "get" && status == "missing")
                    finish(job, tr("File unavailable. Reload the shared list to check what the owner still offers."));
                else
                    finish(job, status == "declined" ? tr("Recipient declined") : tr("File unavailable"));
                return;
            }
        } else {
            const auto from = obj.value("from").toString(), id = obj.value("id").toString();
            if (obj.value("protocol").toString() != protocol || obj.value("to").toString() != hub_->localTransferIdentity()
                || !isId(id) || lookup(id) || !hub_->localTransferPeer(from, socket->peerAddress()) || socket->bytesAvailable()) {
                finish(job, tr("Unknown Nearby transfer"), true);
                return;
            }
            job->peer = from;
            job->id = id;
            job->operation = obj.value("op").toString();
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
                if (!writeLine(socket, {{"status", "data"}, {"size", QString::number(job->size)}})) {
                    finish(job, tr("Could not start transfer"), true);
                    return;
                }
                job->stage = Job::Send;
                job->timer->start(30000);
                pump(job);
                return;
            }
            if (job->operation != "offer" || (job->size = dataSize(obj.value("size"))) < 0) {
                finish(job, tr("Invalid transfer request"), true);
                return;
            }
            job->name = cleanName(obj.value("name").toString());
            job->stage = Job::WaitApproval;
            if (job->size > approvalLimit) {
                job->timer->start(115000);
                emit changed();
                emit incomingOffer();
            } else accept(job->id);
            return;
        }
    }
    while (job->moved < job->size && socket->bytesAvailable()) {
        const auto chunk = socket->read(qMin(job->size - job->moved, bufferSize));
        if (chunk.isEmpty() || job->destination->write(chunk) != chunk.size()) {
            finish(job, tr("Could not save this file"), true); return;
        }
        job->moved += chunk.size();
        job->timer->start(30000);
        if (job->moved - job->lastUi >= 4 * 1024 * 1024) {
            job->lastUi = job->moved;
            emit changed();
        }
    }
    if (job->moved != job->size) return;
    if (socket->bytesAvailable() || !job->destination->commit()) {
        finish(job, tr("File data could not be saved"), true); return;
    }
    if (downloads_.size() == 250) downloads_.removeLast();
    downloads_.prepend(QVariantMap{{"id", job->copyId}, {"name", job->name}, {"size", job->size},
                            {"date", QDateTime::currentDateTime().toString(Qt::ISODate)}});
    persist();
    if (job->operation == "offer")
        hub_->recordStreamedFile(job->peer, job->id, job->name, storedFile(job->copyId), false);
    writeLine(socket, {{"status", "done"}});
    finish(job, tr("Saved to Downloads"));
}
