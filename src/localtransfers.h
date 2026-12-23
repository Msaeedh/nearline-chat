#pragma once
#include <QObject>
#include "transportsecurity.h"
#include <QVariantList>
#include <QUrl>
#include <QJsonObject>
#include <QHash>
#include <QTimer>
#include <QElapsedTimer>
#include <QThreadPool>
#include <atomic>
#include <memory>

class QTcpSocket;
class PeerHub;

class LocalTransfers final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList tasks READ tasks NOTIFY changed)
    Q_PROPERTY(QVariantList downloads READ downloads NOTIFY changed)
    Q_PROPERTY(QVariantList shares READ shares NOTIFY changed)
    Q_PROPERTY(QVariantList remoteShares READ remoteShares NOTIFY changed)
    Q_PROPERTY(QString downloadLocation READ downloadLocation NOTIFY downloadLocationChanged)
    Q_PROPERTY(bool customDownloadLocation READ customDownloadLocation NOTIFY downloadLocationChanged)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString remoteMessage READ remoteMessage NOTIFY changed)
    Q_PROPERTY(QString remotePeer READ remotePeer NOTIFY changed)
public:
    explicit LocalTransfers(PeerHub *hub, const QString &directory = {}, bool persist = true, QObject *parent = nullptr);
    ~LocalTransfers() override;
    QVariantList tasks() const;
    QVariantList downloads() const { return downloads_; }
    QVariantList shares() const;
    QVariantList remoteShares() const { return remote_; }
    QString message() const { return message_; }
    QString remoteMessage() const { return remoteMessage_; }
    QString remotePeer() const { return remotePeer_; }

    // Local C++ only: resolve an owner-selected catalog item for an explicit Internet offer.
    QVariantMap externalSharePayload(const QString &id, bool pruneMissing);
    Q_INVOKABLE QVariantMap draft(const QUrl &file) const;
    Q_INVOKABLE bool offer(const QString &peerId, const QUrl &file);
    Q_INVOKABLE bool offerForwarded(const QString &peerId, const QUrl &file, const QString &name);
    Q_INVOKABLE bool retryIncoming(const QString &peerId, const QString &messageId);
    Q_INVOKABLE bool browse(const QString &peerId);
    Q_INVOKABLE bool addShare(const QUrl &file);
    Q_INVOKABLE bool addShares(const QList<QUrl> &files);
    Q_INVOKABLE bool renameShare(const QString &id, const QString &requestedName);
    Q_INVOKABLE void removeShare(const QString &id);
    Q_INVOKABLE bool download(const QString &peerId, const QString &shareId, bool confirmed);
    Q_INVOKABLE void accept(const QString &id);
    Q_INVOKABLE void decline(const QString &id);
    Q_INVOKABLE void cancel(const QString &id);
    Q_INVOKABLE void setPaused(const QString &id, bool paused);
    Q_INVOKABLE void cancelChatOffers(const QString &peerId);
    Q_INVOKABLE void removeDownload(const QString &id, bool removeFile);
    Q_INVOKABLE bool removeConversationCopy(const QString &peer, const QVariantMap &row);
    Q_INVOKABLE bool saveDownloadAs(const QString &id, const QUrl &destination);
    Q_INVOKABLE QUrl copyUrl(const QString &id) const;
    Q_INVOKABLE QUrl ownShareUrl(const QString &id) const;
    QString downloadLocation() const;
    bool customDownloadLocation() const;
    Q_INVOKABLE bool setDownloadsFolder(const QUrl &folder);
    Q_INVOKABLE void resetDownloadsFolder();
    Q_INVOKABLE void chooseAndroidDownloadsFolder();
    Q_INVOKABLE QUrl downloadsFolder() const;
signals:
    void changed();
    void incomingOffer();
    void downloadLocationChanged();
private:
    struct Job;
    bool start(const QString &peer, const QString &operation, const QString &item = {}, const QString &path = {},
               const QString &name = {}, qint64 size = -1, bool approvedLarge = false,
               const QString &queuedId = {});
    bool queueOffer(const QString &peer, const QString &path, const QString &name, qint64 size);
    void flushQueuedOffers();
    Job *makeJob(QTcpSocket *socket);
    Job *lookup(const QString &id) const;
    void advance(Job *job);
    void pump(Job *job);
    void updatePause(Job *job);
    void reportProgress(Job *job, bool force = false);
    void finish(Job *job, const QString &status, bool abort = false, bool delivered = false,
                bool retry = false);
    void notify(const QString &status);
    bool beginReceive(Job *job);
    bool eraseShare(const QString &id);
    void forgetRemoteShare(const QString &id);
    void persist();
    void rememberTransfer(Job *job, const QString &state, const QString &status = {});
    QJsonObject manifest() const;
    QString storedFile(const QString &id, const QString &name = {}) const;

    PeerHub *const hub_;
    NearlineSecurity::BoundedTlsServer server_;
    QString directory_, customDirectory_, exportTree_, exportLabel_, message_, remotePeer_, remoteMessage_;
    void exportCompletedDownload(const QString &tree, const QString &path, const QString &name);
    quint64 remoteGeneration_ = 0;
    bool persist_;
    bool savingCopy_ = false;
    struct PendingSnapshot {
        QString peer;
        std::shared_ptr<std::atomic_bool> canceled;
    };
    QThreadPool snapshotPool_;
    QTimer queuedOffers_;
    QElapsedTimer queueClock_;
    QHash<QString, PendingSnapshot> snapshots_;
    QHash<QString, qint64> retryAfter_;
    struct RetrySource { QString peer, path, name; qint64 bytes, modified, deadline; };
    QHash<QString, RetrySource> retrySources_;
    QList<Job*> jobs_;
    QVariantList shares_, remote_, downloads_, recent_;
};
