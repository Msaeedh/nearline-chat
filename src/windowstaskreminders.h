#pragma once

#include <QObject>
#include <QString>
#include <functional>
#include <vector>

class WindowsTaskReminders final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool enabled READ enabled NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
public:
    explicit WindowsTaskReminders(bool realProfile, QObject *parent = nullptr);
    bool available() const;
    bool enabled() const;
    QString status() const { return status_; }
    Q_INVOKABLE void setEnabled(bool value);
    void stopForQuit(std::function<void(bool)> completed);
    static int notifyIfDue();
signals:
    void changed();
private:
    bool realProfile_;
    bool cleanupRunning_ = false;
    std::vector<std::function<void(bool)>> cleanupCallbacks_;
    QString status_;
};
