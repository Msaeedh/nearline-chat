#pragma once

#include <QByteArray>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <functional>

class LocalPairing;
class PeerHub;
class QSslSocket;
class QJsonObject;

class LinkedClipboard final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool pending READ pending NOTIFY changed)
    Q_PROPERTY(bool sending READ sending NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QVariantList deliveries READ deliveries NOTIFY changed)
public:
    LinkedClipboard(LocalPairing *pairing, PeerHub *hub, std::function<bool()> enabled,
                    std::function<int(const QString &)> permissions,
                    std::function<bool()> canUseSystemClipboard, bool accountOwnerHost,
                    std::function<QString()> accountOwner, QObject *parent = nullptr);
    void syncPolicy();
    bool pending() const { return !pending_.isEmpty(); }
    bool sending() const { return outstanding_ > 0; }
    QString status() const { return status_; }
    QVariantList deliveries() const { return deliveries_; }

    Q_INVOKABLE bool sendClipboard();
    Q_INVOKABLE bool sendShared(const QList<QUrl> &files, const QString &text);
    Q_INVOKABLE bool copyReceived();
    Q_INVOKABLE void dismiss();
    Q_INVOKABLE int takeShortcut();

signals:
    void changed();

private:
    bool allowed(const QString &id, const QByteArray &pin) const;
    bool send(const QString &kind, const QByteArray &payload);
    bool sendImage(const QByteArray &input);
    bool import(const QString &sender, const QByteArray &pin, const QString &kind, const QByteArray &bytes);
    void receive(const QString &sender, QSslSocket *socket, const QJsonObject &hello);
    void showStatus(const QString &message);
    QString peerType(const QString &id) const;
    QString resultText(const QString &code) const;
    using Delivery = std::function<void(const QString &, const QVariantList &)>;
    void sendOne(const QString &id, const QByteArray &pin, const QString &kind, const QByteArray &payload,
                 bool relay, std::function<bool()> sourceStillAllowed, Delivery complete);
    void relayToMembers(const QString &sender, const QByteArray &pin, const QString &kind, const QByteArray &bytes,
                        std::function<void(const QVariantList &)> complete);

    LocalPairing *pairing_;
    PeerHub *hub_;
    std::function<bool()> syncEnabled_, canUseSystemClipboard_;
    std::function<int(const QString &)> permissions_;
    const bool accountOwnerHost_;
    std::function<QString()> accountOwner_;
    QTimer expiry_;
    QByteArray pending_, pendingPin_;
    QString pendingKind_, pendingFrom_, status_;
    QVariantList deliveries_;
    QSet<QSslSocket *> active_;
    int outstanding_ = 0;
    int inbound_ = 0;
    bool enabled_ = false;
};
