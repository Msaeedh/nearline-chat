#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QString>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QVariantList>

class PeerHub final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString displayName READ displayName WRITE setDisplayName NOTIFY displayNameChanged)
    Q_PROPERTY(QVariantList peers READ peers NOTIFY peersChanged)
    Q_PROPERTY(QVariantList messages READ messages NOTIFY messagesChanged)
    Q_PROPERTY(QString selectedPeerId READ selectedPeerId NOTIFY selectedPeerChanged)
    Q_PROPERTY(QString selectedPeerName READ selectedPeerName NOTIFY selectedPeerChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusTextChanged)

public:
    // The test configuration sends discovery over deterministic loopback UDP
    // endpoints. Normal launches use the standard Nearline LAN broadcast port.
    struct DiscoveryOptions {
        quint16 bindPort = 45454;
        QList<quint16> loopbackTargets;
        int heartbeatMs = 2200;
        int expiryMs = 8500;
        bool savePreferences = true;
    };

    explicit PeerHub(QObject *parent = nullptr);
    explicit PeerHub(DiscoveryOptions options, QObject *parent = nullptr);
    QString displayName() const { return displayName_; }
    void setDisplayName(const QString &name);
    QVariantList peers() const;
    QVariantList messages() const;
    QString selectedPeerId() const { return selected_; }
    QString selectedPeerName() const;
    QString statusText() const;
    quint16 discoveryPort() const { return discovery_.localPort(); }

    Q_INVOKABLE void selectPeer(const QString &id);
    Q_INVOKABLE bool send(const QString &message);
    Q_INVOKABLE void refresh();

signals:
    void displayNameChanged();
    void peersChanged();
    void messagesChanged();
    void selectedPeerChanged();
    void statusTextChanged();

private:
    struct Peer {
        QString name;
        QHostAddress address;
        QSet<QHostAddress> sources;
        quint16 port = 0;
        qint64 seen = 0;
        bool online = false;
        QVariantList messages;
    };
    void broadcast();
    void receiveDiscovery();
    void expirePeers();
    void receiveConnections();
    bool recordMessage(const QString &peerId, const QString &messageId, const QString &text,
                       bool outgoing, const QString &delivery);
    void updateDelivery(const QString &peerId, const QString &messageId, const QString &delivery);
    void setNotice(const QString &notice);
    bool listen();

    DiscoveryOptions options_;
    QElapsedTimer clock_;
    QTimer heartbeat_;
    QTcpServer server_;
    QUdpSocket discovery_;
    QHash<QString, Peer> peers_;
    QString id_;
    QString displayName_;
    QString selected_;
    QString notice_;
    int activeInbound_ = 0;
    int activeOutbound_ = 0;
};
