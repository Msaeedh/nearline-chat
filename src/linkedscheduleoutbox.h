#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

// Stores the desired revision plus each authenticated target's last answer.
// A receipt proves persistence, not execution; a disconnected target may
// still carry out an earlier revision that was already sent.
class LinkedScheduleOutbox final {
public:
    struct Submission { QByteArray target; QJsonObject plan; };
    explicit LinkedScheduleOutbox(QString path);

    QString add(const QString &action, qint64 at, const QList<QByteArray> &targets, qint64 now);
    bool edit(const QString &id, qint64 at, qint64 now);
    bool cancel(const QString &id, qint64 now);
    bool recordReply(const QByteArray &verifiedTarget, const QJsonObject &reply, qint64 now);
    bool forgetTarget(const QByteArray &verifiedTarget, qint64 now);
    QList<Submission> pending(qint64 now) const;
    bool permitsLocalRevision(const QByteArray &source, const QJsonObject &entry) const;
    QJsonArray rows() const { return rows_; }

private:
    bool write(const QJsonArray &next, qint64 now);
    int locate(const QString &id) const;
    bool revise(const QString &id, qint64 at, bool cancel, qint64 now);
    QString path_;
    QJsonArray rows_;
    qint64 clockFloor_ = 0;
};
