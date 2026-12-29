#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonObject>
#include <QSaveFile>
#include <QString>
#include <functional>
#include <memory>

// Experimental, local-only building block. No network endpoint, automatic
// offer, or chat identity inference. A future paired-TLS handler must provide
// the authenticated scope and verify its current consent on every operation.
class LinkedAttachmentStore {
public:
    static constexpr qsizetype ChunkBytes = 32 * 1024;
    static constexpr qint64 DefaultFileLimit = 8LL * 1024 * 1024 * 1024;
    static constexpr qint64 DefaultQuota = 16LL * 1024 * 1024 * 1024;
    struct Manifest {
        QString peer, message, kind, name;
        bool outgoing = false;
        qint64 bytes = -1;
        QByteArray sha256;
        bool valid(qint64 limit = DefaultFileLimit) const;
        QString id() const;
        QJsonObject json() const;
        static Manifest parse(const QJsonObject &obj, qint64 limit = DefaultFileLimit);
    };
    static bool validArchiveMetadata(const QJsonObject &metadata, const Manifest &manifest);
    enum class Status { Disabled, Unauthorized, Unsupported, Missing, Receiving, Ready, Failed };
    using Authorize = std::function<bool(const QString &verifiedScope, const Manifest &record)>;

    // Root must be the application's private cache directory. State is
    // disabled by default; neither permission nor scope comes from JSON.
    explicit LinkedAttachmentStore(QString root, qint64 fileLimit = DefaultFileLimit,
                                   qint64 quota = DefaultQuota);
    ~LinkedAttachmentStore();
    void setEnabled(bool enabled);
    Status status(const QString &scope, const Manifest &manifest, const Authorize &authorized) const;
    QString lastError() const { return error_; }
    // A verified, caller-authorized local chat archive is the only allowed
    // sender source. This helper hashes it in bounded chunks (run on a worker).
    static Manifest describeLocalArchive(Manifest identity, const QString &localArchive,
                                         qint64 limit = DefaultFileLimit);
    // Source read handle is bound to the same explicit manifest and scope.
    // Called with a local archive path resolved by the owning history, never
    // with an arbitrary path supplied by a wire request.
    bool openSource(const QString &scope, const Manifest &m, const QString &localArchive, Authorize authorized);
    QByteArray nextSourceChunk(qint64 offset);
    bool sourceComplete() const;
    void closeSource();
    // Exactly one staged receive. An identical committed file is Ready and
    // not rewritten. Interrupts cancel staging; retry begins at offset zero.
    Status begin(const QString &scope, const Manifest &manifest, Authorize authorized);
    bool append(qint64 offset, const QByteArray &chunk);
    Status finish();
    void abort();
    // Return only an authenticated, verified local copy; never a remote path.
    QString verifiedPath(const QString &scope, const Manifest &manifest,
                         const Authorize &authorized) const;
private:
    QString pathFor(const QString &scope, const Manifest &m) const;
    bool permitted(const QString &scope, const Manifest &m, const Authorize &auth) const;
    bool hasCapacity(qint64 incoming) const;
    bool fail(const QString &message);
    static QByteArray hashFile(const QString &path, qint64 bytes);
    QString root_, error_, receiveScope_, sourceScope_;
    qint64 limit_, quota_, received_ = 0, sent_ = 0;
    bool enabled_ = false, sourceFinished_ = false;
    Manifest receiving_, sending_;
    Authorize receiveAuth_, sourceAuth_;
    std::unique_ptr<QSaveFile> staging_;
    std::unique_ptr<QCryptographicHash> receiveHash_, sourceHash_;
    QFile source_;
};
