#pragma once
#include <QObject>
#include <QString>
#include <QUrl>

class QTemporaryDir;

class WindowsDriverSetup final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
public:
    using QObject::QObject;
    bool available() const;
    bool busy() const { return busy_; }
    QString status() const { return status_; }
    Q_INVOKABLE void installVbCable(const QUrl &archive);
signals:
    void changed();
private:
    void setState(bool busy, const QString &status);
    bool busy_ = false;
    QString status_;
};
