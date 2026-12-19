#pragma once

#include <QObject>
#include <QSettings>
#include <QString>
#include <QTimer>
#include <QVariantList>

class Notices final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(int unreadCount READ unreadCount NOTIFY changed)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool systemAlerts READ systemAlerts WRITE setSystemAlerts NOTIFY systemAlertsChanged)
    Q_PROPERTY(bool directMessageAlerts READ directMessageAlerts WRITE setDirectMessageAlerts NOTIFY chatAlertsChanged)
    Q_PROPERTY(bool roomMentionAlerts READ roomMentionAlerts WRITE setRoomMentionAlerts NOTIFY chatAlertsChanged)
    Q_PROPERTY(bool windowsStartAtSignIn READ windowsStartAtSignIn NOTIFY windowsStartupChanged)
    Q_PROPERTY(bool windowsStartupChoiceMade READ windowsStartupChoiceMade NOTIFY windowsStartupChanged)
    Q_PROPERTY(QString windowsStartupStatus READ windowsStartupStatus NOTIFY windowsStartupChanged)
    Q_PROPERTY(bool backgroundDelivery READ backgroundDelivery WRITE setBackgroundDelivery NOTIFY androidDeliveryChanged)
    Q_PROPERTY(bool deliveryNotificationsAllowed READ deliveryNotificationsAllowed NOTIFY androidDeliveryChanged)
    Q_PROPERTY(QString androidDeliveryStatus READ androidDeliveryStatus NOTIFY androidDeliveryChanged)
    Q_PROPERTY(bool fullScreenCallsAllowed READ fullScreenCallsAllowed NOTIFY androidDeliveryChanged)
public:
    explicit Notices(QObject *parent = nullptr);
    QVariantList entries() const { return entries_; }
    int unreadCount() const;
    bool enabled() const { return enabled_; }
    bool systemAlerts() const { return systemAlerts_; }
    bool directMessageAlerts() const { return directMessageAlerts_; }
    bool roomMentionAlerts() const { return roomMentionAlerts_; }
    bool windowsStartAtSignIn() const;
    bool windowsStartupChoiceMade() const;
    QString windowsStartupStatus() const { return windowsStartupStatus_; }
    void setWindowsStartupAvailable(bool available) { windowsStartupAvailable_ = available; }
    Q_INVOKABLE void setWindowsStartAtSignIn(bool value);
    Q_INVOKABLE void setDirectMessageAlerts(bool value);
    Q_INVOKABLE void setRoomMentionAlerts(bool value);
    bool backgroundDelivery() const { return backgroundDelivery_; }
    bool deliveryNotificationsAllowed() const { return deliveryNotificationsAllowed_; }
    QString androidDeliveryStatus() const { return deliveryStatus_; }
    bool fullScreenCallsAllowed() const { return fullScreenCalls_; }
    Q_INVOKABLE void setEnabled(bool value);
    Q_INVOKABLE void setSystemAlerts(bool value);
    Q_INVOKABLE void setBackgroundDelivery(bool value);
    Q_INVOKABLE void requestDeliveryNotifications();
    Q_INVOKABLE bool moveAppToBackground(bool keepForPlayback);
    Q_INVOKABLE void openFullScreenCallSettings();
    void setDeliveryProfileReady(bool ready);
    void stopBackgroundDeliveryForSession();
    Q_INVOKABLE QString takeOpenedCallRoom();
    Q_INVOKABLE void markRead(const QString &id);
    Q_INVOKABLE void markAllRead();
    Q_INVOKABLE void clear();
    Q_INVOKABLE void copyText(const QString &text);

    void post(const QString &kind, const QString &title, const QString &body,
              const QString &roomId = {}, bool system = false,
              const QString &messageKey = {}, bool fullPreview = false);
    void dismissMessage(const QString &messageKey);
    void clearIncomingCallAlert();
signals:
    void changed();
    void enabledChanged();
    void systemNotificationRequested(const QString &kind);
    void systemPreviewRequested(const QString &title, const QString &body);
    void systemAlertsChanged();
    void chatAlertsChanged();
    void windowsStartupChanged();
    void androidDeliveryChanged();
private:
    void startAndroidDeliveryIfAllowed();
    void updateAndroidDelivery();
    QSettings settings_;
    QTimer deliveryTimer_;
    QVariantList entries_;
    QString deliveryStatus_;
    int deliveryState_ = 0;
    bool fullScreenCalls_ = false;
    bool backgroundDelivery_ = true;
    bool deliveryProfileReady_ = false;
    bool deliverySessionEnded_ = false;
    bool deliveryNotificationsAllowed_ = false;
    bool directMessageAlerts_ = true;
    bool roomMentionAlerts_ = true;
    bool windowsStartupAvailable_ = false;
    QString windowsStartupStatus_;
    bool enabled_ = true;
    bool systemAlerts_ = false;
};
