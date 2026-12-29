#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QSqlDatabase>
#include <functional>

// Development-only Nearby text journal. Source operations and receiver
// checkpoints commit in a transactional indexed database. The history callback must itself persist
// idempotently before returning success; a crash between history commit and
// checkpoint commit causes a safe replay, not an acknowledged data loss.
class LinkedTextJournal {
public:
    using Apply = std::function<bool(const QJsonObject &)>;
    using Visit = std::function<bool(const Apply &)>;
    explicit LinkedTextJournal(QString path, int maxOperations = 0,
                               qsizetype maxBytes = 0, bool longText = false, bool replies = false);
    ~LinkedTextJournal();
    LinkedTextJournal(const LinkedTextJournal &) = delete;
    LinkedTextJournal &operator=(const LinkedTextJournal &) = delete;
    static QString cursor(qint64 sequence);
    static qint64 sequence(const QString &cursor);
    static bool validScope(const QString &scope);

    bool healthy() const { return healthy_; }
    bool captureReady() const { return healthy_&&!captureBlocked_; }
    QString lastError() const { return error_; }
    qint64 head() const;
    qint64 checkpoint(const QString &scope) const;
    // Append only changed original source rows. Absence is not a deletion.
    bool capture(const QJsonArray &snapshot);
    bool capture(const Visit &visit);
    // Redact source content for a deliberately local clear/hide, keeping
    // sequence positions as explicit no-op markers for offline receivers.
    bool redact(const QString &peer, const QString &record = {});
    QJsonArray page(qint64 after, qint64 through, int limit) const;
    bool receive(const QString &scope, const QJsonArray &operations, const Apply &apply);
private:
    bool open(const QString &path);
    void close();
    bool initialize();
    bool verify() const;
    bool migrationMarker() const;
    bool insert(qint64 n,const QJsonObject &op);
    bool capacity() const;
    bool checkpointWrite(const QString &scope,qint64 n);
    bool fail(const QString &message) const;
    bool blockCapture(const QString &message);
    bool envelope(const QJsonObject &op, qint64 expected) const;
    QString path_, connection_;
    mutable QString error_;
    int maxOperations_;
    qsizetype maxBytes_;
    mutable bool healthy_ = true;
    bool captureBlocked_ = false, longText_ = false, replies_ = false;
    QSqlDatabase db_;
};
