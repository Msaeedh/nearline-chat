#pragma once

#include <functional>

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>
#include <QUrl>
#include "presenterstaging.h"

class LocalPairing;
class PeerHub;
class QSslSocket;
namespace NearlinePresenter {
class Host;

class Link final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(bool uploading READ uploading NOTIFY changed)
    Q_PROPERTY(bool uploadCancelable READ uploadCancelable NOTIFY changed)
    Q_PROPERTY(int uploadSize READ uploadSize NOTIFY changed)
    Q_PROPERTY(int uploaded READ uploaded NOTIFY changed)
    Q_PROPERTY(QVariantMap thumbnails READ thumbnails NOTIFY changed)
public:
    Link(LocalPairing *, PeerHub *, Host *, QObject *parent = nullptr);
    ~Link() override;
    bool connected() const { return ready_; }
    void setPhonePermissionCheck(std::function<bool(const QString &)> check) { permissionCheck_ = std::move(check); }
    void checkPhonePermission();
    QVariantMap snapshot() const { return snapshot_.toVariantMap(); }
    QString message() const { return message_; }
    bool uploading() const { return !uploadId_.isEmpty(); }
    bool uploadCancelable() const { return uploading() && !uploadFinishing_; }
    int uploadSize() const { return uploadSize_; }
    int uploaded() const { return uploadAcknowledged_; }
    QVariantMap thumbnails() const { return thumbnails_; }
    Q_INVOKABLE void requestThumbnails(int page);
    Q_INVOKABLE void clearThumbnails();
    Q_INVOKABLE bool uploadPdf(const QUrl &file);
    Q_INVOKABLE void cancelUpload();
    Q_INVOKABLE bool connectPc(const QString &device);
    Q_INVOKABLE void disconnectPc();
    Q_INVOKABLE bool control(const QString &operation, int value = -1);
signals:
    void changed();
private:
    void open();
    void inspect();
    void adopt(QSslSocket *, const QString &, const QByteArray &, bool host);
    void close(const QString &status = {}, bool graceful = false);
    void read();
    void publish();
    void schedulePublish();
    bool send(const QJsonObject &);
    bool receiveThumbnail(const QJsonObject &item);
    bool receiveThumbnailReply(const QJsonObject &item);
    void nextThumbnail();
    bool receiveUpload(const QJsonObject &item);
    bool receiveUploadReply(const QJsonObject &item);
    void pumpUpload();
    void clearUpload(const QString &status = {});
    void clearStaging();
    QByteArray paired(const QString &id, const QString &type) const;
    LocalPairing *pairing_;
    PeerHub *hub_;
    Host *host_;
    QPointer<QSslSocket> socket_;
    QTimer watchdog_;
    QElapsedTimer activity_, lastSend_, connectAge_;
    QString target_, remote_, message_;
    std::function<bool(const QString &)> permissionCheck_;
    QByteArray pin_;
    QJsonObject snapshot_;
    QFile uploadSource_;
    PdfStaging staging_;
    QElapsedTimer uploadAge_, stagingAge_, thumbnailAge_;
    QString uploadId_, stagingId_, stagingRevision_;
    int uploadSize_ = 0, uploadSent_ = 0, uploadAcknowledged_ = 0;
    QVariantMap thumbnails_;
    QString thumbnailBatch_;
    unsigned long long socketGeneration_ = 0;
    int thumbNext_ = -1, thumbLimit_ = -1;
    bool thumbWaiting_ = false;
    bool uploadFinishing_ = false, uploadWaiting_ = false, waitingPdfPreview_ = false;
    bool hosting_ = false, ready_ = false, publishScheduled_ = false;
};
}
