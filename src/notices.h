#pragma once

#include <QHash>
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
    bool backgroundDelivery() const { return backgroundDelivery_; }
    bool deliveryNotificationsAllowed() const { return deliveryNotificationsAllowed_; }
    QString androidDeliveryStatus() const { return deliveryStatus_; }
    bool fullScreenCallsAllowed() const { return fullScreenCalls_; }
    Q_INVOKABLE void setEnabled(bool value);
    Q_INVOKABLE void setSystemAlerts(bool value);
    Q_INVOKABLE void setBackgroundDelivery(bool value);
    Q_INVOKABLE void requestDeliveryNotifications();
    Q_INVOKABLE bool moveAppToBackground();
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
    // Hold only the notification on transient disconnect; delivery still sees
    // raw presence immediately. A zero/short delay is useful in tests.
    void noteNearbyPresence(const QString &peerId, const QString &name, bool online, int graceMs = 20'000);
    void dismissMessage(const QString &messageKey);
    void clearIncomingCallAlert();
signals:
    void changed();
    void enabledChanged();
    void systemNotificationRequested(const QString &kind);
    void systemPreviewRequested(const QString &title, const QString &body);
    void systemAlertsChanged();
    void androidDeliveryChanged();
private:
    void startAndroidDeliveryIfAllowed();
    void updateAndroidDelivery();
    QHash<QString, QTimer *> nearbyPresence_;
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
    bool enabled_ = true;
    bool systemAlerts_ = false;
};
