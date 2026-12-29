#pragma once

#include <QPair>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include "linkedattachmentstore.h"

// Local app data, scoped by a one-way digest. No room invite or network
// credentials are stored in message records. Attachments are isolated from
// user-managed download copies; clearing chat removes only its private cache.
class ChatHistory {
public:
    explicit ChatHistory(QString scope = {});

    static QString scopeFor(const QString &transport, const QString &conversation);
    QString ownId() const;
    QPair<QString, QString> memberIdentity() const;
    QMap<QString, QString> savedPeers(qsizetype limit = -1) const;
    QString roomOwnershipProof() const;
    void setRoomOwnershipProof(const QString &proof) const;
    qint64 roomDiscardBefore() const;
    bool resetRoomDiscardBefore() const;
    QVariantList load(const QString &peerId) const;
    QVariantMap loadContactMetadata(const QString &peerId) const;
    void saveContactMetadata(const QString &peerId, const QVariantMap &metadata) const;
    bool save(const QString &peerId, const QString &name, const QVariantList &rows) const;
    bool clear(const QString &peerId) const;
    bool forgetReceivedFiles(const QString &peerId, const QString &name, QVariantList &rows,
                             const QStringList &ids, bool persist) const;
    bool clearContents(const QString &peerId, const QString &name, const QStringList &discarded,
                       qint64 roomCursor = -1) const;
    QStringList discardedIncoming(const QString &peerId) const;
    static QStringList includeDiscarded(QStringList previous, const QVariantList &rows);
    void archive(const QString &peerId, QVariantMap &row) const;
    QString outgoingAttachmentPath(const QString &peerId, const QString &id) const;
    // Development sync source: resolve only a retained original archive
    // using the durable chat index and canonical app-managed path.
    QVariantMap originalAttachmentArchive(const QString &peerId, const QString &id, bool outgoing) const;
    // Materialize an authenticated linked replica from the already verified
    // scoped attachment store, without rewriting/pruning existing history.
    bool materializeLinkedAttachment(const LinkedAttachmentStore &store, const QString &scope,
        const LinkedAttachmentStore::Manifest &manifest, const QString &origin, const QJsonObject &metadata,
        const LinkedAttachmentStore::Authorize &authorized) const;
    QString queuedAttachmentData(const QVariantMap &row) const;

private:
    QString peerDir(const QString &peerId) const;
    QString archiveFile(const QString &directory, const QVariantMap &row) const;
    QString root_;
    QString scope_;
};
