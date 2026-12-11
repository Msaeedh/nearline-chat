#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>

class LocalPairing;
class PeerHub;
class QSslSocket;
namespace NearlinePresenter {
class Host;

class Link final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    Q_PROPERTY(QString armedDevice READ armedDevice NOTIFY changed)
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
public:
    Link(LocalPairing *, PeerHub *, Host *, QObject *parent = nullptr);
    ~Link() override;
    bool connected() const { return ready_; }
    QString armedDevice() const { return armed_; }
    QVariantMap snapshot() const { return snapshot_.toVariantMap(); }
    QString message() const { return message_; }
    Q_INVOKABLE bool arm(const QString &device);
    Q_INVOKABLE void disarm();
    Q_INVOKABLE bool connectPc(const QString &device);
    Q_INVOKABLE void disconnectPc();
    Q_INVOKABLE bool control(const QString &operation, int value = -1);
signals:
    void changed();
private:
    void open();
    void inspect();
    void adopt(QSslSocket *, const QString &, const QByteArray &, bool host);
    void close();
    void read();
    void publish();
    void schedulePublish();
    bool send(const QJsonObject &);
    QByteArray paired(const QString &id, const QString &type) const;
    LocalPairing *pairing_;
    PeerHub *hub_;
    Host *host_;
    QPointer<QSslSocket> socket_;
    QTimer watchdog_;
    QElapsedTimer activity_, lastSend_, connectAge_;
    QString target_, armed_, remote_, message_;
    QByteArray pin_;
    QJsonObject snapshot_;
    bool hosting_ = false, ready_ = false, publishScheduled_ = false;
};
}
