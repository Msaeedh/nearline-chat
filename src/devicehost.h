#pragma once

#include <QObject>
#include <QHash>
#include <QHostAddress>
#include "transportsecurity.h"
#include <QTimer>
#include <QStringList>
#include <memory>

class DeviceProtocol;

class DeviceHost final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(bool online READ online NOTIFY changed)
    Q_PROPERTY(QStringList roomNames READ roomNames NOTIFY changed)
    Q_PROPERTY(QString address READ address NOTIFY changed)
    Q_PROPERTY(QString room READ room NOTIFY changed)
    Q_PROPERTY(QString key READ key NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QStringList networks READ networks NOTIFY changed)
    Q_PROPERTY(bool usingAlternatePort READ usingAlternatePort NOTIFY changed)
    Q_PROPERTY(bool inviteEndpointChanged READ inviteEndpointChanged NOTIFY changed)
public:
    explicit DeviceHost(QObject *parent = nullptr);
    explicit DeviceHost(bool testLoopback, QObject *parent = nullptr);
    ~DeviceHost() override;
    bool active() const { return !rooms_.isEmpty(); }
    bool online() const { return active() && server_.isListening(); }
    QString address() const { return address_; }
    QString room() const { return room_; }
    QString key() const { return key_; }
    QString ownerKey() const { return ownerKey_; }
    QString error() const { return error_; }
    QStringList networks() const;
    QStringList roomNames() const { return roomOrder_; }
    Q_INVOKABLE bool stopRoom(const QString &room);
    void abortNewRoom(const QString &room, const QString &reason);
    bool usingAlternatePort() const;
    bool inviteEndpointChanged() const { return inviteEndpointChanged_; }
    Q_INVOKABLE void refreshNetworks() { emit changed(); }
    Q_INVOKABLE bool start(const QString &room);
    Q_INVOKABLE bool start(const QString &room, const QString &network);
    Q_INVOKABLE void stop();
signals:
    void changed();
    void started();
private:
    void accept();
    bool listenAvailable(quint16 preferredPort);
    QString listenError(quint16 attemptedPort, bool allPortsAttempted) const;
    void maintain();
    bool fail(const QString &why);
    const bool testLoopback_;
    NearlineSecurity::BoundedTlsServer server_;
    QList<QTcpSocket *> clients_;
    qsizetype ingress_ = 0;
    struct HostedRoom {
        QString key, ownerKey;
        std::shared_ptr<DeviceProtocol> protocol;
    };
    QHash<QString, HostedRoom> rooms_;
    QStringList roomOrder_;
    QTimer monitor_;
    QHostAddress bind_;
    int prefix_ = 0;
    quint16 activePort_ = 0;
    bool inviteEndpointChanged_ = false;
    QString address_, room_, key_, ownerKey_, error_;
};
