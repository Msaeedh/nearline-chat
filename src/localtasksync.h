#pragma once

#include <QElapsedTimer>
#include <QJsonArray>
#include <QObject>
#include <QPointer>
#include <QHash>
#include <QTimer>
#include <QVariantList>

#include "transportsecurity.h"

class LocalPairing;
class TaskStore;

// One direct LAN session per device. Peer identity comes from the approved
// pairing roster and the TLS peer certificate, never from discovery metadata.
class LocalTaskSync final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList deviceStatuses READ deviceStatuses NOTIFY deviceStatusesChanged)
public:
    explicit LocalTaskSync(TaskStore *store, LocalPairing *pairing, QObject *parent = nullptr);
    ~LocalTaskSync() override;
    void setEnabled(bool enabled);
    void setRoutes(const QVariantList &routes);
    void setNotificationState(int state) { notificationState_ = state; }
    QVariantList deviceStatuses() const;
    quint16 port() const { return server_.serverPort(); }

signals:
    void portChanged();
    void deviceStatusesChanged();

private:
    enum class Phase { Idle, Tls, Hello, Push, Pull, Finished };
    void tick();
    void attach(QSslSocket *socket, bool outgoing);
    void encrypted();
    void read();
    void record(const QJsonObject &object);
    bool write(const QJsonObject &object);
    void sendPush();
    bool authorized() const;
    void stop();

    TaskStore *store_;
    LocalPairing *pairing_;
    NearlineSecurity::BoundedTlsServer server_;
    QPointer<QSslSocket> socket_;
    QVariantList routes_;
    QTimer tick_;
    QElapsedTimer age_;
    QByteArray expectedPin_, ownPin_, peerPin_;
    QString peerId_, cursor_;
    Phase phase_ = Phase::Idle;
    struct Ack { QByteArray digest; qint64 at = 0; int notifications = 0; bool reminders = false; };
    QHash<QString, Ack> acks_;
    int notificationState_ = 0;
    bool notificationProtocol_ = false;
    bool enabled_ = false, outgoing_ = false, pushEnded_ = false, reminders_ = false;
    int pages_ = 0, routeIndex_ = 0;
};
