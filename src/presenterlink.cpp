#include "presenterlink.h"
#include "localpairing.h"
#include "peerhub.h"
#include "presenterhost.h"
#include "transportsecurity.h"

#include <QJsonDocument>
#include <QBuffer>
#include <QImageReader>
#include <QSslSocket>

namespace NearlinePresenter {
namespace {
constexpr int frameLimit = 384 * 1024;
constexpr int deadlineMs = 18000;
constexpr int heartbeatMs = 4500;
constexpr int reconnectMs = 2800;
QJsonObject frame(const Host *h) {
    return {{"op","state"}, {"rev", QString::number(h->revision())}, {"live", h->live()}, {"paused", h->paused()},
        {"busy", h->busy()}, {"pages", h->pageCount()}, {"page", h->page()}, {"title", h->title().left(160)},
        {"preview", h->preview().toString()}, {"message", h->status().left(240)}};
}
bool validPreview(const QString &url) {
    if (url.isEmpty()) return true;
    const auto prefix = QStringLiteral("data:image/jpeg;base64,");
    if (url.size() >= 350 * 1024 || !url.startsWith(prefix)) return false;
    auto decoded = QByteArray::fromBase64(url.mid(prefix.size()).toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    QBuffer buffer(&decoded);
    if (!buffer.open(QIODevice::ReadOnly)) return false;
    QImageReader reader(&buffer, "JPEG");
    const auto size = reader.size();
    return size.isValid() && size.width() <= 640 && size.height() <= 480;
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
        && value.value("title").toString().size() <= 160 && value.value("message").toString().size() <= 240
        && validPreview(preview);
}
}

Link::Link(LocalPairing *pairing, PeerHub *hub, Host *host, QObject *parent)
    : QObject(parent), pairing_(pairing), hub_(hub), host_(host) {
    connect(hub_, &PeerHub::presenterSocketReceived, this, [this](const QString &id, QSslSocket *socket, const QJsonObject &hello) {
        if (socket_ || !host_->available() || !host_->ready() || id != armed_ || hello.size() != 2
             || hello.value("version").toInt() != 1) return;
        const auto fingerprint = paired(id, QStringLiteral("phone"));
        if (fingerprint.size() != 32 || fingerprint != NearlineSecurity::fingerprint(socket->peerCertificate())) return;
        adopt(socket, id, fingerprint, true);
        publish();
    });
    connect(host_, &Host::changed, this, [this] {
        if (!host_->opened()) disarm();
        else if (hosting_) schedulePublish();
    });
    connect(pairing_, &LocalPairing::changed, this, [this] {
        if (!armed_.isEmpty() && paired(armed_, QStringLiteral("phone")).isEmpty()) disarm();
        if (!target_.isEmpty() && paired(target_, QStringLiteral("pc")).isEmpty()) disconnectPc();
    });
    connect(hub_, &PeerHub::activeChanged, this, [this] {
        if (!hub_->active()) {
            close();
            if (!armed_.isEmpty()) disarm();
        }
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

bool Link::arm(const QString &device) {
    if (!host_->available() || !host_->ready() || paired(device, QStringLiteral("phone")).size() != 32)
        return false;
    disarm();
    armed_ = device;
    emit changed();
    return true;
}
void Link::disarm() {
    if (armed_.isEmpty()) return;
    if (hosting_) close();
    armed_.clear();
    emit changed();
}
bool Link::connectPc(const QString &device) {
#ifdef Q_OS_ANDROID
    if (paired(device, QStringLiteral("pc")).size() != 32) return false;
    disconnectPc();
    target_ = device;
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
    message_ = tr("Waiting for the PC to enable this phone’s presentation remote.");
    if (!socket) { emit changed(); return; }
    adopt(socket, target_, fingerprint, false);
    emit changed();
}
void Link::adopt(QSslSocket *socket, const QString &remote, const QByteArray &pin, bool host) {
    socket_ = socket;
    hosting_ = ready_ = host;
    remote_ = remote;
    pin_ = pin;
    socket->setParent(this);
    socket->setReadBufferSize(frameLimit + 1);
    connect(socket, &QSslSocket::readyRead, this, &Link::read);
    connect(socket, &QSslSocket::disconnected, this, &Link::close);
    connect(socket, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) { close(); });
    activity_.restart();
    lastSend_.restart();
}
void Link::close() {
    if (!socket_) return;
    auto *socket = socket_.data();
    socket_.clear();
    if (!hosting_ && !target_.isEmpty()) message_ = tr("Connection lost. Reconnecting without changing the slide…");
    hosting_ = ready_ = false;
    pin_.clear();
    remote_.clear();
    snapshot_ = {};
    disconnect(socket, nullptr, this, nullptr);
    socket->abort();
    socket->deleteLater();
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
            if (op != "state" || !validState(item) || !socket_->property("nearlineTlsVerified").toBool()) {
                close(); return;
            }
            snapshot_ = item;
            ready_ = true;
            message_.clear();
            emit changed();
            continue;
        }
        if (!host_->ready() || remote_ != armed_ || item.size() != 3) { close(); return; }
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
    if (!ready_ || hosting_ || !socket_ || !validState(snapshot_)) return false;
    if (operation != "preview" && operation != "start" && operation != "jump" && operation != "pause"
        && operation != "resume" && operation != "end") return false;
    if (!send({{"op", operation}, {"rev", snapshot_.value("rev")}, {"value", value}})) {
        close(); return false;
    }
    return true;
}
}
