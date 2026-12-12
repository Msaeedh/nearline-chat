#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <functional>
#include <utility>

// Storage for authenticated, explicitly authorized incoming schedules. The
// transport must supply the already-verified certificate fingerprint; it must
// never take the source identity from the schedule payload.
class LinkedScheduleInbox final {
public:
    using Permission = std::function<bool(const QByteArray &, const QString &)>;
    using VerifyRevision = std::function<bool(const QByteArray &, const QJsonObject &)>;
    using Execute = std::function<QString(const QString &)>;
    explicit LinkedScheduleInbox(QString filePath);
    void setPermission(Permission permission) { permission_ = std::move(permission); }
    void setVerifyRevision(VerifyRevision verify) { verifyRevision_ = std::move(verify); }
    void setExecutor(Execute execute) { execute_ = std::move(execute); }

    // Ack describes what was durably recorded, not what the OS executed.
    // The sender must match both code and revision before clearing pending.
    QJsonObject receive(const QByteArray &verifiedSource, const QJsonObject &plan, qint64 now);
    void start(qint64 now);
    void tick(qint64 now);
    bool openDeferred(const QByteArray &verifiedSource, const QString &id, qint64 now);
    bool revoke(const QByteArray &verifiedSource, qint64 now);
    QJsonArray rows() const { return rows_; }

private:
    int locate(const QString &sourceHex, const QString &id) const;
    bool write(const QJsonArray &next, qint64 now);
    bool setState(int index, const QString &state, qint64 now);
    QString filePath_;
    QJsonArray rows_;
    qint64 seenTime_ = 0;
    Permission permission_;
    Execute execute_;
    VerifyRevision verifyRevision_;
    bool started_ = false, inTick_ = false;
};
