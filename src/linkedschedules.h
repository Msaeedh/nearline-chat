#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QVariantList>
#include "devicesessionwire.h"
#include "linkedscheduleinbox.h"
#include "linkedscheduleoutbox.h"

class DeviceCompanion;
class LocalPairing;
class PeerHub;

class LinkedSchedules final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    Q_PROPERTY(QVariantList outgoing READ outgoing NOTIFY changed)
    Q_PROPERTY(QVariantList incoming READ incoming NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
public:
    LinkedSchedules(LocalPairing *, PeerHub *, DeviceCompanion *, const QString &path, QObject *parent = nullptr);
    ~LinkedSchedules() override;
    void start(LinkedScheduleInbox::Execute);
    void tick();
    QVariantList devices() const;
    QVariantList outgoing() const;
    QVariantList incoming() const;
    QString error() const { return error_; }
    Q_INVOKABLE bool save(const QString &action, qint64 at, const QStringList &targets);
    Q_INVOKABLE bool edit(const QString &id, qint64 at);
    Q_INVOKABLE bool cancel(const QString &id);
    Q_INVOKABLE bool setAllowed(const QString &deviceId, bool allowed);
    Q_INVOKABLE bool openDeferred(const QString &deviceId, const QString &id);
signals:
    void changed();
private:
    LocalPairing *pairing_;
    DeviceCompanion *companion_;
    LinkedScheduleInbox inbox_;
    LinkedScheduleOutbox outbox_;
    DeviceSessionWire sender_;
    QHash<QByteArray, qint64> nextAttempt_;
    QHash<QByteArray, QString> paired_;
    QElapsedTimer clock_;
    QString error_;
    qint64 lastTick_ = 0;
    bool running_ = false, inFlight_ = false, ticking_ = false;

    bool fail(const QString &);
    QByteArray pinFor(const QString &) const;
    QString label(const QByteArray &) const;
    QString grantKey(const QByteArray &, const QString &) const;
    bool permits(const QByteArray &, const QString &) const;
    void reconcilePairing();
};
