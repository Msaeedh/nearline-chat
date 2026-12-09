#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include "devicecontrol_windows.h"
#include "devicesessionwire.h"

class PeerHub;

class DeviceCompanion final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool supported READ supported CONSTANT)
    Q_PROPERTY(bool listening READ listening NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed)
    Q_PROPERTY(bool requestedPointer READ requestedPointer NOTIFY changed)
    Q_PROPERTY(bool requestedControl READ requestedControl NOTIFY changed)
    Q_PROPERTY(bool androidInputEnabled READ androidInputEnabled NOTIFY changed)
    Q_PROPERTY(bool androidTarget READ androidTarget NOTIFY changed)
    Q_PROPERTY(bool controlling READ controlling NOTIFY changed)
    Q_PROPERTY(QString imageUrl READ imageUrl NOTIFY frameChanged)
public:
    DeviceCompanion(AccountClient *, PeerHub *, QObject * = nullptr);
    bool supported() const;
    bool listening() const { return wire_.port() != 0; }
    QString state() const { return state_; }
    QString message() const { return message_; }
    QVariantList devices() const;
    bool requestedPointer() const { return requested_ == Policy::Pointer; }
    bool requestedControl() const { return (requested_ & Policy::Control) != 0; }
    bool androidInputEnabled() const { return androidInputEnabled_; }
    bool androidTarget() const { return androidTarget_; }
    bool controlling() const { return state_ == "viewing" && (granted_ & Policy::Control); }
    QString imageUrl() const { return imageUrl_; }
    Q_INVOKABLE bool enableIncoming();
    Q_INVOKABLE bool startTouchpad(const QString &id);
    Q_INVOKABLE bool touchpadMove(int dx, int dy);
    Q_INVOKABLE bool touchpadClick(bool right);
    Q_INVOKABLE bool touchpadScroll(int steps);
    Q_INVOKABLE bool startViewing(const QString &id, bool requestControl);
    Q_INVOKABLE void approve(bool control);
    Q_INVOKABLE void openAndroidInputSettings();
    Q_INVOKABLE void chooseAndroidInputApp();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void disable();
    Q_INVOKABLE bool tap(double x, double y);
    Q_INVOKABLE bool key(int code);
    Q_INVOKABLE bool typeText(const QString &text);
signals:
    void changed();
    void frameChanged();
private:
    using Policy = NearlineDeviceSession::Policy;
    bool startSession(const QString &id, quint32 caps);
    void receive(quint32 cap, const QJsonObject &args);
    void tick();
    void setState(const QString &state, const QString &message);
    AccountClient *account_;
    PeerHub *peerHub_;
    DeviceSessionWire wire_;
    NearlineDeviceSession::WindowsDeviceControl windows_;
    QTimer tick_;
    QElapsedTimer androidApprovalAge_;
    quint32 requested_ = 0, granted_ = 0;
    bool wantsListener_ = false;
    bool androidInputEnabled_ = false, androidTarget_ = false, androidWantsControl_ = false;
    bool androidStarted_ = false;
    qint64 androidSession_ = 0;
    QString state_ = QStringLiteral("idle");
    QString message_;
    QString imageUrl_;
};
