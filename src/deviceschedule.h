#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QJsonArray>
#include <functional>
#include <utility>

class DeviceSchedule final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
public:
    using Execute = std::function<QString(const QString &)>;
    explicit DeviceSchedule(const QString &path, QObject *parent = nullptr);
    QVariantList entries() const { return rows_.toVariantList(); }
    QString error() const { return error_; }
    Q_INVOKABLE bool save(const QString &id, const QString &action, qint64 at);
    Q_INVOKABLE bool cancel(const QString &id);
    Q_INVOKABLE bool removeFinished(const QString &id);
    Q_INVOKABLE bool openDeferred(const QString &id);
    void setExecutor(Execute execute) { execute_ = std::move(execute); }
    void start(qint64 now);
    void tick(qint64 now);
signals:
    void changed();
private:
    static bool known(const QString &action);
    static bool valid(const QJsonArray &rows);
    bool write(const QJsonArray &next);
    int locate(const QString &id) const;
    void change(const QString &id, const QString &status);
    QString path_, error_;
    QJsonArray rows_;
    Execute execute_;
    bool running_ = false, inTick_ = false;
};
