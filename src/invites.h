#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>

class Invites final : public QObject {
    Q_OBJECT

public:
    explicit Invites(QObject *parent = nullptr);

    Q_INVOKABLE QString makeInvite(const QUrl &address, const QString &room, const QString &key) const;
    Q_INVOKABLE QVariantMap parseInvite(const QString &invite) const;
    Q_INVOKABLE QUrl qrImage(const QString &invite) const;
    Q_INVOKABLE QString takePendingInvite();

signals:
    void pendingInviteAvailable();

private:
#ifdef Q_OS_ANDROID
    void collectAndroidInvite();
    QTimer androidPoll_;
#endif
    QString pendingInvite_;
};
