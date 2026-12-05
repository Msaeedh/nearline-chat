#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>

class Invites final : public QObject {
    Q_OBJECT

public:
    explicit Invites(QObject *parent = nullptr);
    ~Invites() override;

    Q_INVOKABLE QString makeInvite(const QUrl &address, const QString &room, const QString &key) const;
    Q_INVOKABLE QString makeInvite(const QUrl &address, const QString &room, const QString &key,
                                    const QString &title) const;
    Q_INVOKABLE QVariantMap parseInvite(const QString &invite) const;
    Q_INVOKABLE bool validDeviceHostAddress(const QUrl &address) const;
    Q_INVOKABLE QUrl qrImage(const QString &invite) const;
    Q_INVOKABLE QString takePendingInvite();
    Q_INVOKABLE QString clipboardInvite() const;
    Q_INVOKABLE QString decodeQrFile(const QUrl &file) const;
    Q_INVOKABLE bool saveQrImage(const QString &invite, const QUrl &file) const;
    Q_INVOKABLE bool shareQrImage(const QString &invite) const;
    Q_INVOKABLE void requestScannerCamera();
    Q_INVOKABLE void setScannerVideo(QObject *videoSink);
    QString decodeQrImage(const QImage &image) const;

signals:
    void pendingInviteAvailable();
    void scannerCameraPermission(bool granted);
    void scannerInviteDecoded(const QString &invite);

private:
#ifdef Q_OS_IOS
    Q_INVOKABLE void stageIosInvite(const QUrl &url);
#endif
#ifdef Q_OS_ANDROID
    void collectAndroidInvite();
    QTimer androidPoll_;
#endif
    QByteArray renderQrPng(const QString &invite) const;
    QMetaObject::Connection scannerConnection_;
    QElapsedTimer scannerInterval_;
    QString pendingInvite_;
};
