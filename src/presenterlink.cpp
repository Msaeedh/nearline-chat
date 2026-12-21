#include "presenterlink.h"
#include "localpairing.h"
#include "peerhub.h"
#include "presenterhost.h"
#include "transportsecurity.h"

#include <QJsonDocument>
#include <QBuffer>
#include <QFileInfo>
#include <QUuid>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif
#include <QImageReader>
#include <QSslSocket>

namespace NearlinePresenter {
namespace {
constexpr int frameLimit = 384 * 1024;
constexpr int deadlineMs = 18000;
constexpr int heartbeatMs = 4500;
constexpr int reconnectMs = 2800;
constexpr int uploadDeadlineMs = 20000;
bool validUploadId(const QString &id) {
    return id.size() == 36 && !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
}
QString pdfSourcePath(const QUrl &url) {
    if (url.isLocalFile()) return url.toLocalFile();
#ifdef Q_OS_ANDROID
    if (url.scheme() == QStringLiteral("content")) return url.toString(QUrl::FullyEncoded);
#endif
    return {};
}
QString pdfSourceTitle(const QUrl &url, const QString &path) {
#ifdef Q_OS_ANDROID
    if (url.scheme() == QStringLiteral("content")) {
        const auto uri = QJniObject::fromString(path);
        const auto name = QJniObject::callStaticObjectMethod("com/saeed/nearlinechat/NearlineActivity", "documentName",
            "(Ljava/lang/String;)Ljava/lang/String;", uri.object<jstring>()).toString();
        return name.isEmpty() ? QStringLiteral("Presentation.pdf") : name;
    }
#else
    Q_UNUSED(url)
#endif
    return QFileInfo(path).fileName();
}
QJsonObject frame(const Host *h) {
    return {{"op","state"}, {"rev", QString::number(h->revision())}, {"live", h->live()}, {"paused", h->paused()},
        {"busy", h->busy()}, {"canStage", h->canStage()}, {"deck", h->deckId()}, {"pages", h->pageCount()}, {"page", h->page()}, {"title", h->title().left(160)},
        {"preview", h->preview().toString()}, {"message", h->status().left(240)}};
}
bool validPreview(const QString &url, int width = 640, int height = 480) {
    if (url.isEmpty()) return true;
    const auto prefix = QStringLiteral("data:image/jpeg;base64,");
    if (url.size() >= 350 * 1024 || !url.startsWith(prefix)) return false;
    auto decoded = QByteArray::fromBase64(url.mid(prefix.size()).toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    QBuffer buffer(&decoded);
    if (!buffer.open(QIODevice::ReadOnly)) return false;
    QImageReader reader(&buffer, "JPEG");
    const auto size = reader.size();
    return size.isValid() && size.width() <= width && size.height() <= height;
}
bool validState(const QJsonObject &value) {
    bool revision = false;
    value.value("rev").toString().toULongLong(&revision);
    const int pages = value.value("pages").toInt(-1);
    const int page = value.value("page").toInt(-2);
    const auto preview = value.value("preview").toString();
    return revision && value.value("live").isBool() && value.value("paused").isBool() && value.value("busy").isBool()
        && ! (value.value("live").toBool() && value.value("paused").toBool())
        && pages >= 0 && pages <= 512 && (pages ? page >= 0 && page < pages : page == -1)
        && (value.value("deck").toString().isEmpty() || validUploadId(value.value("deck").toString()))
        && value.value("title").toString().size() <= 160 && value.value("message").toString().size() <= 240
        && validPreview(preview);
}
}

Link::Link(LocalPairing *pairing, PeerHub *hub, Host *host, QObject *parent)
    : QObject(parent), pairing_(pairing), hub_(hub), host_(host) {
    connect(hub_, &PeerHub::presenterSocketReceived, this, [this](const QString &id, QSslSocket *socket, const QJsonObject &hello) {
        if (hello.size() != 2 || hello.value("version").toInt() != 1) return;
        const auto fingerprint = paired(id, QStringLiteral("phone"));
        if (fingerprint.size() != 32 || fingerprint != NearlineSecurity::fingerprint(socket->peerCertificate())) return;

        // An authenticated paired phone can learn why it is waiting, but it
        // cannot join without saved access and a ready audience display.
        const auto reason = !host_->available() ? QStringLiteral("unavailable")
            : (!permissionCheck_ || !permissionCheck_(id)) ? QStringLiteral("phone-permission-required")
            : !host_->ready() ? QStringLiteral("display-not-ready") : QString{};
        if (!reason.isEmpty()) {
            socket->setParent(this);
            auto response = QJsonDocument(QJsonObject{{"op", "waiting"}, {"reason", reason}}).toJson(QJsonDocument::Compact);
            response += '\n';
            if (socket->write(response) == response.size()) socket->disconnectFromHost();
            else { socket->abort(); socket->deleteLater(); }
            QTimer::singleShot(1000, socket, [socket] { socket->abort(); socket->deleteLater(); });
            return;
        }
        // The same authorized phone can reconnect after a network change
        // without waiting for half-open TCP on its previous route to time out.
        if (socket_) {
            if (!hosting_ || remote_ != id || pin_ != fingerprint) return;
            close();
        }
        adopt(socket, id, fingerprint, true);
        socket->setProperty("nearlineDedicatedToolSocket", true);
        publish();
    });
    connect(host_, &Host::changed, this, [this] {
        if (hosting_ && !host_->opened()) close();
        else if (hosting_) schedulePublish();
    });
    connect(pairing_, &LocalPairing::changed, this, [this] {
        if (hosting_ && paired(remote_, QStringLiteral("phone")) != pin_) close();
        if (!target_.isEmpty() && paired(target_, QStringLiteral("pc")).isEmpty()) disconnectPc();
    });
    connect(hub_, &PeerHub::activeChanged, this, [this] {
        if (!hub_->active()) close();
    });
    watchdog_.setInterval(500);
    connect(&watchdog_, &QTimer::timeout, this, &Link::inspect);
    watchdog_.start();
}

Link::~Link() { close(); }

QByteArray Link::paired(const QString &id, const QString &type) const {
    for (const auto &entry : pairing_->devices()) {
        const auto value = entry.toMap();
        const auto pin = value.value("fingerprint").toByteArray();
        if (!id.isEmpty() && value.value("device_id").toString() == id && value.value("device_type").toString() == type
            && pairing_->verifiedPeer(pin) == id) return pin;
    }
    return {};
}

void Link::checkPhonePermission() {
    if (!hosting_ || (permissionCheck_ && permissionCheck_(remote_))) return;
    const bool notified = send({{"op", "waiting"}, {"reason", "phone-permission-required"}});
    close({}, notified);
}
bool Link::connectPc(const QString &device) {
#if defined(Q_OS_ANDROID) || defined(NEARLINE_PRESENTER_LINK_FIXTURE)
    if (paired(device, QStringLiteral("pc")).size() != 32) return false;
    disconnectPc();
    target_ = device;
    message_ = tr("Connecting to the paired PC’s Presentation tool…");
    open();
    return true;
#else
    Q_UNUSED(device)
    return false;
#endif
}
void Link::disconnectPc() {
    target_.clear();
    if (!hosting_) close();
    message_.clear();
    emit changed();
}
void Link::open() {
    if (socket_ || target_.isEmpty() || !hub_->active()) return;
    connectAge_.restart();
    const auto fingerprint = paired(target_, QStringLiteral("pc"));
    if (fingerprint.size() != 32) return;
    PeerHub::NearbySessionFailure failure;
    auto *socket = hub_->openDeviceSessionSocket(target_, fingerprint,
                            {{"service","presenter-pdf"}, {"version",1}}, failure);
    if (!socket) {
        if (failure == PeerHub::NearbySessionFailure::NotSupported)
            message_ = tr("Update Nearline on both devices, then try Presentation again.");
        else if (failure == PeerHub::NearbySessionFailure::NotReady)
            message_ = tr("Keep Nearline open on the paired PC, then retry Presentation.");
        else
            message_ = tr("The paired PC is not reachable. Keep both devices on the same local network.");
        emit changed();
        return;
    }
    adopt(socket, target_, fingerprint, false);
    emit changed();
}
void Link::adopt(QSslSocket *socket, const QString &remote, const QByteArray &pin, bool host) {
    ++socketGeneration_;
    socket_ = socket;
    hosting_ = ready_ = host;
    remote_ = remote;
    pin_ = pin;
    socket->setParent(this);
    socket->setReadBufferSize(frameLimit + 1);
    connect(socket, &QSslSocket::readyRead, this, &Link::read);
    connect(socket, &QSslSocket::disconnected, this, [this, socket] {
        // A small status response may already be buffered when the PC closes.
        if (socket_ == socket && socket->bytesAvailable()) read();
        if (socket_ == socket) close();
    });
    connect(socket, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError error) {
        if (error != QAbstractSocket::RemoteHostClosedError) close();
    });
    activity_.restart();
    lastSend_.restart();
}
void Link::close(const QString &status, bool graceful) {
    if (!socket_) return;
    auto *socket = socket_.data();
    socket_.clear();
    if (!hosting_ && !target_.isEmpty()) {
        if (!status.isEmpty()) message_ = status;
        else if (ready_) message_ = tr("Connection lost. Reconnecting without changing the slide…");
        else if (message_.isEmpty() || message_ == tr("Connecting to the paired PC’s Presentation tool…"))
            message_ = tr("On the PC, open Presentation and cover the audience display.");
    }
    hosting_ = ready_ = false;
    pin_.clear();
    remote_.clear();
    snapshot_ = {};
    waitingPdfPreview_ = false;
    if (uploading()) clearUpload(target_.isEmpty() ? QString{} : tr("Upload interrupted. Reconnect and choose the file again."));
    clearStaging();
    clearThumbnails();
    disconnect(socket, nullptr, this, nullptr);
    if (graceful && socket->state() != QAbstractSocket::UnconnectedState) {
        connect(socket, &QSslSocket::disconnected, socket, &QObject::deleteLater);
        socket->disconnectFromHost();
        QTimer::singleShot(1000, socket, [socket] { socket->abort(); socket->deleteLater(); });
    } else {
        socket->abort();
        socket->deleteLater();
    }
    emit changed();
}
void Link::inspect() {
    if (!socket_) {
        if (!target_.isEmpty() && (!connectAge_.isValid() || connectAge_.elapsed() >= reconnectMs)) open();
        return;
    }
    if (activity_.elapsed() > deadlineMs || (hosting_ && !host_->ready())
        || paired(remote_, hosting_ ? QStringLiteral("phone") : QStringLiteral("pc")) != pin_) {
        close();
        return;
    }
    if (uploading() && uploadAge_.elapsed() >= uploadDeadlineMs) {
        const auto id = uploadId_;
        if (!send({{"op","pdf-cancel"}, {"id",id}})) { close(); return; }
        clearUpload(tr("The presentation upload timed out. Choose the file again to retry."));
    }
    if (!stagingId_.isEmpty() && stagingAge_.elapsed() >= uploadDeadlineMs) {
        const auto id = stagingId_;
        clearStaging();
        if (!send({{"op","pdf-rejected"}, {"id",id}})) { close(); return; }
    }
    if (thumbWaiting_ && thumbnailAge_.elapsed() >= uploadDeadlineMs) clearThumbnails();
    if (ready_ && socket_->isEncrypted() && lastSend_.elapsed() > heartbeatMs)
        if (!send({{"op","ping"}})) close();
}
bool Link::send(const QJsonObject &object) {
    if (!socket_ || !socket_->isEncrypted() || socket_->bytesToWrite() > frameLimit) return false;
    auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (bytes.size() >= frameLimit) return false;
    bytes += '\n';
    lastSend_.restart();
    return socket_->write(bytes) == bytes.size();
}
void Link::schedulePublish() {
    if (publishScheduled_) return;
    publishScheduled_ = true;
    QTimer::singleShot(0, this, [this] {
        publishScheduled_ = false;
        publish();
    });
}
void Link::publish() {
    if (hosting_ && (!host_->ready() || !send(frame(host_)))) close();
}
void Link::read() {
    while (socket_) {
        if (!socket_->isEncrypted() || paired(remote_, hosting_ ? QStringLiteral("phone") : QStringLiteral("pc")) != pin_) {
            close(); return;
        }
        if (!socket_->canReadLine()) {
            if (socket_->bytesAvailable() >= frameLimit) close();
            return;
        }
        const auto line = socket_->readLine(frameLimit + 1);
        const auto doc = QJsonDocument::fromJson(line);
        if (!line.endsWith('\n') || !doc.isObject()) { close(); return; }
        activity_.restart();
        const auto item = doc.object();
        const auto op = item.value("op").toString();
        if (item.size() == 1 && (op == "ping" || op == "pong")) {
            if (op == "ping" && !send({{"op","pong"}})) close();
            continue;
        }
        if (!hosting_) {
            if (item.size() == 2 && op == "waiting"
                    && socket_->property("nearlineTlsVerified").toBool()) {
                const auto reason = item.value("reason").toString();
                if (reason == "phone-permission-required")
                    close(tr("On the PC, open Device Tools, edit access for this phone, and allow Presentation control."));
                else if (reason == "phone-not-enabled")
                    close(tr("On the PC, open Presentation and enable this phone."));
                else if (reason == "display-not-ready")
                    close(tr("On the PC, choose a separate extended display and select Cover audience display."));
                else if (reason == "unavailable")
                    close(tr("This PC does not support Nearline’s Windows presentation."));
                else close();
                return;
            }
            if (op == "thumb-reply") {
                if (!ready_ || !receiveThumbnailReply(item)) { close(); return; }
                continue;
            }
            if (op.startsWith("pdf-")) {
                if (!ready_ || !receiveUploadReply(item)) { close(); return; }
                continue;
            }
            if (op != "state" || !validState(item) || !socket_->property("nearlineTlsVerified").toBool()) {
                close(); return;
            }
            if (snapshot_.value("deck") != item.value("deck")) clearThumbnails();
            snapshot_ = item;
            if (!ready_ || (waitingPdfPreview_ && !item.value("busy").toBool())) {
                message_.clear();
                waitingPdfPreview_ = false;
            }
            ready_ = true;
            emit changed();
            continue;
        }
        if (!host_->ready()) { close(); return; }
        if (!permissionCheck_ || !permissionCheck_(remote_)) { checkPhonePermission(); return; }
        if (op == "thumb-request") {
            if (!receiveThumbnail(item)) { close(); return; }
            continue;
        }
        if (op.startsWith("pdf-")) {
            if (!receiveUpload(item)) { close(); return; }
            continue;
        }
        if (item.size() != 3) { close(); return; }
        if (!stagingId_.isEmpty()) continue;
        if (item.value("rev").toString() != QString::number(host_->revision())) { publish(); continue; }
        const int value = item.value("value").toInt(-1);
        if (op == "preview") host_->previewPage(value);
        else if (op == "start") host_->start();
        else if (op == "jump" && host_->live()) host_->jump(value);
        else if (op == "pause") host_->pause(value);
        else if (op == "resume") host_->resume();
        else if (op == "end") host_->endCovered(value);
        else { close(); return; }
        schedulePublish();
    }
}
bool Link::control(const QString &operation, int value) {
    if (!ready_ || hosting_ || !socket_ || uploading() || !validState(snapshot_)) return false;
    if (operation != "preview" && operation != "start" && operation != "jump" && operation != "pause"
        && operation != "resume" && operation != "end") return false;
    if (!send({{"op", operation}, {"rev", snapshot_.value("rev")}, {"value", value}})) {
        close(); return false;
    }
    return true;
}
bool Link::uploadPdf(const QUrl &url) {
    if (!ready_ || hosting_ || !socket_ || uploading() || !snapshot_.value("canStage").toBool()) return false;
    const auto path = pdfSourcePath(url);
    const auto title = PdfStaging::normalizedTitle(pdfSourceTitle(url, path));
    uploadSource_.setFileName(path);
    if (path.isEmpty() || title.isEmpty() || !uploadSource_.open(QIODevice::ReadOnly)) {
        clearUpload(tr("Choose a readable PDF, photo, video, or audio file on this phone."));
        return false;
    }
    const auto size = uploadSource_.size();
    if (size > PdfStaging::MaxBytes || (size > 0 && size < 5)) {
        clearUpload(tr("Choose a presentation file up to 80 MiB."));
        return false;
    }
    uploadSize_ = size > 0 ? int(size) : 0;
    uploadId_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
    uploadAge_.restart();
    uploadWaiting_ = true;
    waitingPdfPreview_ = false;
    message_.clear();
    if (!send({{"op","pdf-begin"}, {"id", uploadId_}, {"title", title}, {"size", uploadSize_},
               {"rev", snapshot_.value("rev")}})) {
        close();
        return false;
    }
    emit changed();
    return true;
}

void Link::clearUpload(const QString &status) {
    uploadSource_.close();
    uploadSource_.setFileName({});
    uploadId_.clear();
    uploadSize_ = uploadSent_ = uploadAcknowledged_ = 0;
    uploadFinishing_ = uploadWaiting_ = false;
    message_ = status;
    emit changed();
}

void Link::clearStaging() {
    staging_.cancel();
    stagingId_.clear();
    stagingRevision_.clear();
}

void Link::cancelUpload() {
    if (!uploadCancelable()) return;
    if (!send({{"op","pdf-cancel"}, {"id", uploadId_}})) { close(); return; }
    clearUpload(tr("Presentation upload canceled."));
}

void Link::pumpUpload() {
    if (!uploading() || uploadWaiting_ || !socket_) return;
    const auto remaining = (uploadSize_ ? uploadSize_ : PdfStaging::MaxBytes) - uploadSent_;
    const auto chunk = uploadSource_.read(qMin(remaining + 1, PdfStaging::ChunkBytes));
    if (chunk.isEmpty() && uploadSource_.error() == QFileDevice::NoError && uploadSource_.atEnd()
        && uploadSent_ >= 5 && (!uploadSize_ || uploadSent_ == uploadSize_)) {
        uploadFinishing_ = uploadWaiting_ = true;
        if (!send({{"op","pdf-finish"}, {"id", uploadId_}, {"size",uploadSent_}})) close();
        else emit changed();
        return;
    }
    if (chunk.isEmpty() || chunk.size() > remaining) {
        if (!send({{"op","pdf-cancel"}, {"id", uploadId_}})) { close(); return; }
        clearUpload(tr("The file could not be read completely or exceeds 80 MiB."));
        return;
    }
    const auto offset = uploadSent_;
    uploadSent_ += int(chunk.size());
    uploadWaiting_ = true;
    if (!send({{"op","pdf-chunk"}, {"id", uploadId_}, {"offset",offset},
               {"data", QString::fromLatin1(chunk.toBase64())}})) close();
}

bool Link::receiveUploadReply(const QJsonObject &item) {
    const auto id = item.value("id").toString();
    if (!validUploadId(id)) return false;
    if (id != uploadId_) return true;  // A queued reply for a canceled selection.
    const auto op = item.value("op").toString();
    if (op == "pdf-rejected" && item.size() == 2) {
        clearUpload(tr("The PC could not accept this file. Update both devices and check the file type. Keep the audience display covered and try again."));
        return true;
    }
    if (!uploadWaiting_) return false;
    if (op == "pdf-ack" && !uploadFinishing_ && item.size() == 3 && item.value("offset").toInt(-1) == uploadSent_) {
        uploadAcknowledged_ = uploadSent_;
        uploadWaiting_ = false;
        uploadAge_.restart();
        emit changed();
        QTimer::singleShot(0, this, &Link::pumpUpload);
        return true;
    }
    if (op == "pdf-accepted" && uploadFinishing_ && item.size() == 2) {
        waitingPdfPreview_ = true;
        clearUpload(tr("File transferred. The PC is preparing a private preview."));
        return true;
    }
    return false;
}

bool Link::receiveUpload(const QJsonObject &item) {
    const auto id = item.value("id").toString();
    const auto op = item.value("op").toString();
    if (!validUploadId(id)) return false;
    const auto reject = [this, &id] {
        if (id == stagingId_) clearStaging();
        return send({{"op","pdf-rejected"}, {"id",id}});
    };
    if (op == "pdf-cancel" && item.size() == 2) {
        if (id == stagingId_) clearStaging();
        return true;
    }
    if (op == "pdf-begin" && item.size() == 5) {
        if (!stagingId_.isEmpty() || !host_->canStage()
            || item.value("rev").toString() != QString::number(host_->revision())
            || !staging_.begin(item.value("title").toString(), item.value("size").toInt(-1))) return reject();
        stagingId_ = id;
        stagingRevision_ = item.value("rev").toString();
        stagingAge_.restart();
        return send({{"op","pdf-ack"}, {"id",id}, {"offset",0}});
    }
    if (id != stagingId_ || !host_->canStage() || stagingRevision_ != QString::number(host_->revision())) return reject();
    if (op == "pdf-chunk" && item.size() == 4) {
        const auto data = item.value("data").toString();
        if (data.size() > 4 * ((PdfStaging::ChunkBytes + 2) / 3)
            || !staging_.append(item.value("offset").toInt(-1),
                                QByteArray::fromBase64(data.toLatin1(), QByteArray::AbortOnBase64DecodingErrors))) return reject();
        stagingAge_.restart();
        return send({{"op","pdf-ack"}, {"id",id}, {"offset",staging_.received()}});
    }
    if (op == "pdf-finish" && item.size() == 3) {
        auto deck = staging_.finish(item.value("size").toInt(-1));
        clearStaging();
        if (!deck || !host_->stageTransferred(std::move(deck))) return reject();
        return send({{"op","pdf-accepted"}, {"id",id}});
    }
    return false;
}

void Link::requestThumbnails(int first) {
    if (!ready_ || hosting_ || !socket_ || uploading() || !validState(snapshot_)
        || !validUploadId(snapshot_.value("deck").toString())) return;
    const int count = snapshot_.value("pages").toInt();
    if (first < 0 || first >= count) return;
    clearThumbnails();
    thumbnailBatch_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
    thumbNext_ = first;
    thumbLimit_ = qMin(first + 9, count);
    nextThumbnail();
}

void Link::clearThumbnails() {
    if (thumbnails_.isEmpty() && thumbnailBatch_.isEmpty()) return;
    thumbnails_.clear();
    thumbnailBatch_.clear();
    thumbNext_ = thumbLimit_ = -1;
    thumbWaiting_ = false;
    emit changed();
}

void Link::nextThumbnail() {
    if (thumbWaiting_ || thumbNext_ < 0 || thumbNext_ >= thumbLimit_ || !ready_) return;
    if (!send({{"op","thumb-request"}, {"id",thumbnailBatch_}, {"deck",snapshot_.value("deck")}, {"page",thumbNext_}})) {
        close(); return;
    }
    thumbnailAge_.restart();
    thumbWaiting_ = true;
}

bool Link::receiveThumbnailReply(const QJsonObject &item) {
    const auto id = item.value("id").toString();
    if (item.size() != 4 || !validUploadId(id)) return false;
    if (id != thumbnailBatch_) return true;
    const auto image = item.value("image").toString();
    if (!thumbWaiting_ || item.value("page").toInt(-1) != thumbNext_
        || image.size() > 34 * 1024 || !validPreview(image, 192, 144)) return false;
    if (!image.isEmpty()) thumbnails_.insert(QString::number(thumbNext_), image);
    ++thumbNext_;
    thumbWaiting_ = false;
    emit changed();
    QTimer::singleShot(0, this, &Link::nextThumbnail);
    return true;
}

bool Link::receiveThumbnail(const QJsonObject &item) {
    const auto id = item.value("id").toString();
    const auto deck = item.value("deck").toString();
    const int page = item.value("page").toInt(-1);
    if (item.size() != 4 || !validUploadId(id) || !validUploadId(deck) || page < 0 || page >= 512) return false;
    const auto handle = socketGeneration_;
    const auto safeThis = QPointer<Link>(this);
    const auto reply = [safeThis, handle, id, page](const QUrl &preview) {
        if (!safeThis || !safeThis->hosting_ || handle != safeThis->socketGeneration_) return;
        if (!safeThis->host_->ready()
            || !safeThis->send({{"op","thumb-reply"}, {"id",id}, {"page",page}, {"image",preview.toString()}}))
            safeThis->close();
    };
    if (!stagingId_.isEmpty() || !host_->requestThumbnail(deck, page, reply)) reply({});
    return true;
}

}
