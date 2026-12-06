#pragma once

#include <QPair>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// Local app data, scoped by a one-way digest. No room invite or network
// credentials are stored in message records. Attachments are isolated from
// user-managed download copies; clearing chat removes only its private cache.
class ChatHistory {
public:
    explicit ChatHistory(QString scope = {});

    static QString scopeFor(const QString &transport, const QString &conversation);
    QString ownId() const;
    QPair<QString, QString> memberIdentity() const;
    QMap<QString, QString> savedPeers(qsizetype limit) const;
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
    QString queuedAttachmentData(const QVariantMap &row) const;

private:
    QString peerDir(const QString &peerId) const;
    QString archiveFile(const QString &directory, const QVariantMap &row) const;
    void pruneAttachments() const;
    QString root_;
    QString scope_;
};
