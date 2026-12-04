#pragma once

#include <QObject>
#include <QSettings>
#include <QString>
#include <QVariantList>

class Notices final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(int unreadCount READ unreadCount NOTIFY changed)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool systemAlerts READ systemAlerts WRITE setSystemAlerts NOTIFY systemAlertsChanged)
public:
    explicit Notices(QObject *parent = nullptr);
    QVariantList entries() const { return entries_; }
    int unreadCount() const;
    bool enabled() const { return enabled_; }
    bool systemAlerts() const { return systemAlerts_; }
    Q_INVOKABLE void setEnabled(bool value);
    Q_INVOKABLE void setSystemAlerts(bool value);
    Q_INVOKABLE void markRead(const QString &id);
    Q_INVOKABLE void markAllRead();
    Q_INVOKABLE void clear();
    Q_INVOKABLE void copyText(const QString &text);

    void post(const QString &kind, const QString &title, const QString &body,
              const QString &roomId = {}, bool system = false);
    void clearIncomingCallAlert();
signals:
    void changed();
    void enabledChanged();
    void systemAlertsChanged();
private:
    QSettings settings_;
    QVariantList entries_;
    bool enabled_ = true;
    bool systemAlerts_ = false;
};
