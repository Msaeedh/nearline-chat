#include "linkedclipboard.h"
#include "localpairing.h"
#include "peerhub.h"
#include "transportsecurity.h"
#include "trusteddeviceaccess.h"

#include <QBuffer>
#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QImageReader>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <QPointer>
#include <QMimeData>
#include <QSslSocket>
#include <QStringDecoder>
#include <QUrl>
#include <memory>
#include <utility>

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#endif

namespace {
constexpr int maxImage = 4 * 1024 * 1024;
constexpr int maxText = 64 * 1024;
constexpr int maxPeers = 16;
constexpr int maxInbound = 2;
constexpr int transferTimeout = 10000;
constexpr int relayTimeout = 24000;
constexpr int replyLimit = 8192;
constexpr int copyTimeout = 120000;
constexpr auto service = "linked-clipboard-v1";
#ifdef Q_OS_ANDROID
constexpr auto androidClipboard = "com/saeed/nearlinechat/NearlineClipboard";
constexpr auto activity = "com/saeed/nearlinechat/NearlineActivity";

QByteArray fromJava(const QJniObject &array) {
    if (!array.isValid()) return {};
    QJniEnvironment env;
    const auto value = array.object<jbyteArray>();
    const int size = env->GetArrayLength(value);
    if (size <= 0 || size > maxImage) return {};
    QByteArray bytes(size, Qt::Uninitialized);
    env->GetByteArrayRegion(value, 0, size, reinterpret_cast<jbyte *>(bytes.data()));
    if (env.checkAndClearExceptions()) return {};
    return bytes;
}
#endif

bool foreground() {
#ifdef Q_OS_ANDROID
    return qGuiApp->applicationState() == Qt::ApplicationActive
        && QJniObject::callStaticMethod<jboolean>(activity, "clipboardWindowFocused", "()Z");
#else
    return true;
#endif
}

bool validSize(const QString &kind, qsizetype size) {
    return size > 0 && ((kind == "text" && size <= maxText) || (kind == "image" && size <= maxImage));
}

QImage checkedImage(const QByteArray &bytes, bool pngOnly) {
    if (bytes.isEmpty() || bytes.size() > maxImage) return {};
    QBuffer buffer;
    buffer.setData(bytes);
    if (!buffer.open(QIODevice::ReadOnly)) return {};
    QImageReader reader(&buffer);
    if (pngOnly && reader.format() != "png") return {};
    const auto size = reader.size();
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0 ||
            qint64(size.width()) * size.height() > 12 * 1024 * 1024) return {};
    reader.setAutoTransform(!pngOnly);
    return reader.read();
}

QByteArray encodeImage(const QImage &image) {
    if (image.isNull() || qint64(image.width()) * image.height() > 12 * 1024 * 1024) return {};
    QByteArray png;
    QBuffer out(&png);
    if (!out.open(QIODevice::WriteOnly) || !image.save(&out, "PNG") || png.size() > maxImage) return {};
    return png;
}
}

LinkedClipboard::LinkedClipboard(LocalPairing *pairing, PeerHub *hub, std::function<bool()> enabled,
        std::function<int(const QString &)> permissions, std::function<bool()> canUseSystemClipboard,
        bool accountOwnerHost, std::function<QString()> accountOwner, QObject *parent)
    : QObject(parent), pairing_(pairing), hub_(hub), syncEnabled_(std::move(enabled)),
      canUseSystemClipboard_(std::move(canUseSystemClipboard)), permissions_(std::move(permissions)),
      accountOwnerHost_(accountOwnerHost), accountOwner_(std::move(accountOwner)) {
    expiry_.setSingleShot(true);
    connect(&expiry_, &QTimer::timeout, this, &LinkedClipboard::dismiss);
    connect(hub_, &PeerHub::linkedClipboardSocketReceived, this, &LinkedClipboard::receive);
    connect(pairing_, &LocalPairing::changed, this, &LinkedClipboard::syncPolicy);
    connect(hub_, &PeerHub::activeChanged, this, &LinkedClipboard::syncPolicy);
    syncPolicy();
}

void LinkedClipboard::showStatus(const QString &message) {
    status_ = message;
    emit changed();
}

bool LinkedClipboard::allowed(const QString &id, const QByteArray &pin) const {
    return !id.isEmpty() && !pin.isEmpty() && hub_->active() && syncEnabled_()
        && (accountOwnerHost_ || accountOwner_() == id)
        && pairing_->verifiedPeer(pin) == id
        && NearlineDeviceAccess::allowed(permissions_(id), NearlineDeviceSession::Policy::Clipboard);
}

void LinkedClipboard::syncPolicy() {
    const bool enabled = syncEnabled_();
#ifdef Q_OS_ANDROID
    if (enabled != enabled_)
        QJniObject::callStaticMethod<void>(androidClipboard, "setEnabled", "(Z)V", jboolean(enabled));
#endif
    enabled_ = enabled;
    if (pending() && !allowed(pendingFrom_, pendingPin_)) dismiss();
    if (!enabled_ || !hub_->active())
        for (auto *socket : active_.values()) socket->abort();
}

bool LinkedClipboard::sendClipboard() {
    if (!syncEnabled_() || !foreground() || !canUseSystemClipboard_() || sending()) return false;
#ifdef Q_OS_ANDROID
    if (QJniObject::callStaticMethod<jboolean>(androidClipboard, "sensitive", "()Z"))
        return showStatus(tr("Sensitive or previously received clipboard content won’t be sent.")), false;
    const auto uri = QJniObject::callStaticObjectMethod(activity, "clipboardImageUri", "()Ljava/lang/String;");
    const auto value = uri.toString();
    if (!value.isEmpty() && value != "unreadable") {
        const auto bytes = QJniObject::callStaticObjectMethod(activity, "readClipboardImage", "(Ljava/lang/String;)[B",
            uri.object<jstring>());
        return sendImage(fromJava(bytes));
    }
#endif
    const auto *mime = QGuiApplication::clipboard()->mimeData();
    if (mime && mime->hasFormat("application/x-nearline-received-clipboard"))
        return showStatus(tr("This clipboard entry was already received from a linked device.")), false;
    if (mime && mime->hasImage()) {
        const auto image = qvariant_cast<QImage>(mime->imageData());
        const auto payload = encodeImage(image);
        if (!payload.isEmpty()) return send("image", payload);
        return showStatus(tr("This image is unreadable or larger than the 4 MiB clipboard limit.")), false;
    }
    if (mime && mime->hasText() && !mime->hasUrls() && !mime->text().isEmpty())
        return send("text", mime->text().toUtf8());
    return showStatus(tr("Copy plain text or one image first.")), false;
}

bool LinkedClipboard::sendImage(const QByteArray &input) {
    const auto png = encodeImage(checkedImage(input, false));
    if (png.isEmpty()) return showStatus(tr("This image is unreadable or larger than the 4 MiB clipboard limit.")), false;
    return send("image", png);
}

bool LinkedClipboard::sendShared(const QList<QUrl> &files, const QString &text) {
    if (!syncEnabled_() || !foreground() || !canUseSystemClipboard_() || sending()) return false;
    if (files.isEmpty() && !text.isEmpty()) return send("text", text.toUtf8());
    if (files.size() != 1 || !files.constFirst().isLocalFile())
        return showStatus(tr("Share one image or plain text to the clipboard.")), false;
    QFile file(files.constFirst().toLocalFile());
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxImage)
        return showStatus(tr("This image is unreadable or larger than the 4 MiB clipboard limit.")), false;
    return sendImage(file.read(maxImage + 1));
}

QString LinkedClipboard::peerType(const QString &id) const {
    for (const auto &item : pairing_->devices()) {
        const auto row = item.toMap();
        if (row.value("device_id").toString() == id) return row.value("device_type").toString();
    }
    return {};
}

QString LinkedClipboard::resultText(const QString &code) const {
    if (code == "C") return tr("Ready to paste");
    if (code == "P") return tr("Ready to copy on device");
    if (code == "D") return tr("Clipboard not allowed");
    if (code == "N") return tr("Not reachable");
    if (code == "T") return tr("Timed out");
    return tr("Could not send");
}

bool LinkedClipboard::send(const QString &kind, const QByteArray &payload) {
    if (sending() || !syncEnabled_() || !foreground() || !canUseSystemClipboard_()) return false;
    if (!validSize(kind, payload.size()))
        return showStatus(tr("Clipboard limits are 64 KiB for text and 4 MiB for images.")), false;
    deliveries_.clear();
    int attempted = 0;
    for (const auto &entry : pairing_->devices()) {
        if (attempted >= maxPeers) break;
        const auto device = entry.toMap();
        const auto id = device.value("device_id").toString();
        const auto pin = device.value("fingerprint").toByteArray();
        if (!allowed(id, pin)) continue;
        ++attempted;
        const auto name = device.value("device_label", device.value("device_name")).toString();
        const auto row = int(deliveries_.size());
        deliveries_.append(QVariantMap{{"name", name}, {"status", tr("Sending")}});
        ++outstanding_;
        sendOne(id, pin, kind, payload, !accountOwnerHost_, [] { return true; },
            [this, row, name](const QString &result, const QVariantList &others) {
                --outstanding_;
                deliveries_[row] = QVariantMap{{"name", name}, {"status", resultText(result)}};
                for (const auto &item : others) {
                    const auto entry = item.toMap();
                    deliveries_.append(QVariantMap{{"name", entry.value("name")},
                                                   {"status", resultText(entry.value("code").toString())}});
                }
                showStatus(sending() ? tr("Sending clipboard…") : tr("Clipboard delivery finished."));
            });
    }
    showStatus(!attempted ? tr("No paired device has clipboard access.") : sending() ? tr("Sending clipboard…")
                                         : tr("No eligible device was reachable."));
    return sending();
}

void LinkedClipboard::sendOne(const QString &id, const QByteArray &pin, const QString &kind,
        const QByteArray &payload, bool relay, std::function<bool()> sourceStillAllowed, Delivery complete) {
    if (!allowed(id, pin) || !sourceStillAllowed()) { complete("D", {}); return; }
    PeerHub::NearbySessionFailure failure;
    QJsonObject hello{{"service", service}, {"kind", kind}, {"size", int(payload.size())}};
    if (relay) hello["relay"] = true;
    auto *socket = hub_->openDeviceSessionSocket(id, pin, hello, failure);
    if (!socket) { complete("N", {}); return; }

    active_.insert(socket);
    socket->setReadBufferSize(replyLimit + 1);
    auto completed = std::make_shared<bool>(false);
    auto sent = std::make_shared<bool>(false);
    const auto finish = [this, socket, completed, complete](const QString &result, const QVariantList &others = {}) {
        if (std::exchange(*completed, true)) return;
        active_.remove(socket);
        socket->abort();
        socket->deleteLater();
        complete(result, others);
    };
    connect(socket, &QSslSocket::readyRead, this, [this, socket, id, pin, payload, sent, relay, sourceStillAllowed, finish] {
        if (!allowed(id, pin) || !sourceStillAllowed()
                || !socket->property("nearlineTlsVerified").toBool()) return finish("D");
        // The shared Nearby listener requires a standalone preface; send raw bytes
        // only after the authorized receiver explicitly replies that it is ready.
        if (!*sent && socket->peek(1) == "R") {
            socket->read(1);
            if (socket->write(payload) != payload.size()) return finish("F");
            *sent = true;
        }
        if (!socket->canReadLine()) {
            if (socket->bytesAvailable() > replyLimit) finish("F");
            return;
        }
        const auto line = socket->readLine(replyLimit + 1);
        if (!line.endsWith('\n') || line.size() > replyLimit) return finish("F");
        const auto object = QJsonDocument::fromJson(line).object();
        const auto code = object.value("code").toString();
        if (code == "D") return finish("D");
        if (!*sent || (code != "C" && code != "P")) return finish("F");
        QVariantList rows;
        if (relay) for (const auto &item : object.value("members").toArray()) {
            if (rows.size() >= maxPeers) break;
            const auto entry = item.toObject();
            const auto name = entry.value("name").toString();
            const auto result = entry.value("code").toString();
            if (!name.isEmpty() && name.size() <= 150)
                rows.append(QVariantMap{{"name", name}, {"code", result}});
        }
        finish(code, rows);
    });
    connect(socket, &QSslSocket::disconnected, this, [finish] { finish("F"); });
    connect(socket, &QSslSocket::errorOccurred, this, [finish](QAbstractSocket::SocketError e) {
        if (e != QAbstractSocket::RemoteHostClosedError) finish("F");
    });
    QTimer::singleShot(relay ? relayTimeout : transferTimeout, socket, [finish] { finish("T"); });
}

void LinkedClipboard::relayToMembers(const QString &sender, const QByteArray &pin, const QString &kind,
        const QByteArray &bytes, std::function<void(const QVariantList &)> complete) {
    // Only the sender's explicitly selected owner PC can be asked to forward.
    // Forwarded transfers never carry the forwarding flag. No device rebroadcasts
    // a clipboard after receiving it, and nothing is retried or persisted.
    if (!accountOwnerHost_ || !allowed(sender, pin) || peerType(sender) != "phone") {
        complete({});
        return;
    }
    struct Batch { QVariantList rows; int remaining = 0; };
    auto batch = std::make_shared<Batch>();
    QVariantList targets;
    for (const auto &item : pairing_->devices()) {
        if (targets.size() >= maxPeers) break;
        const auto row = item.toMap();
        if (row.value("device_id").toString() != sender && row.value("device_type") == "phone") {
            // Include denied/offline peers in the origin's result without sending data.
            targets.append(row);
            batch->rows.append(QVariantMap{{"name", row.value("device_label", row.value("device_name"))},
                                           {"code", QStringLiteral("D")}});
        }
    }
    batch->remaining = int(targets.size());
    if (!batch->remaining) { complete({}); return; }
    for (int i = 0; i < targets.size(); ++i) {
        const auto target = targets.at(i).toMap();
        sendOne(target.value("device_id").toString(), target.value("fingerprint").toByteArray(), kind, bytes,
            false, [this, sender, pin] { return allowed(sender, pin); },
            [batch, i, complete](const QString &result, const QVariantList &) {
                auto row = batch->rows[i].toMap();
                row["code"] = result;
                batch->rows[i] = row;
                if (!--batch->remaining) complete(batch->rows);
            });
    }
}

void LinkedClipboard::receive(const QString &sender, QSslSocket *socket, const QJsonObject &hello) {
    const auto pin = NearlineSecurity::fingerprint(socket->peerCertificate());
    const auto kind = hello.value("kind").toString();
    const int size = hello.value("size").toInt(-1);
    const bool relay = hello.value("relay").toBool();
    socket->setParent(this);
    socket->setReadBufferSize(maxImage + 1);
    const auto reply = [socket = QPointer<QSslSocket>(socket)](const QString &code, const QVariantList &members = {}) {
        if (!socket || socket->state() != QAbstractSocket::ConnectedState) return;
        const auto payload = QJsonDocument(QJsonObject{{"code", code}, {"members", QJsonArray::fromVariantList(members)}})
            .toJson(QJsonDocument::Compact) + '\n';
        if (payload.size() <= replyLimit && socket->write(payload) == payload.size()) socket->disconnectFromHost();
        else socket->abort();
        if (socket->state() == QAbstractSocket::UnconnectedState) socket->deleteLater();
    };
    if (inbound_ >= maxInbound || !allowed(sender, pin) || !validSize(kind, size) ||
            hello.size() != (relay ? 4 : 3) ||
            (relay && (!accountOwnerHost_ || peerType(sender) != "phone"))) {
        reply("D");
        return;
    }
    ++inbound_;
    socket->setProperty("nearlineDedicatedToolSocket", true);
    connect(socket, &QObject::destroyed, this, [this] { --inbound_; });
    auto bytes = std::make_shared<QByteArray>();
    auto done = std::make_shared<bool>(false);
    auto read = [this, sender, pin, socket, size, kind, bytes, done, relay, reply] {
        if (*done) return;
        bytes->append(socket->read(size + 1 - bytes->size()));
        if (bytes->size() < size) return;
        *done = true;
        if (bytes->size() != size || !allowed(sender, pin) || !import(sender, pin, kind, *bytes)) {
            bytes->clear();
            reply("D");
            return;
        }
        const auto code = pending() ? QStringLiteral("P") : QStringLiteral("C");
        if (relay) relayToMembers(sender, pin, kind, *bytes, [this, sender, pin, code, reply](const QVariantList &rows) {
            if (allowed(sender, pin)) reply(code, rows);
            else reply("D");
        });
        else reply(code);
        bytes->clear();
    };
    connect(socket, &QSslSocket::readyRead, this, read);
    if (socket->write("R", 1) != 1) { socket->abort(); socket->deleteLater(); return; }
    QTimer::singleShot(relay ? relayTimeout - 1000 : transferTimeout, socket, [socket] { socket->abort(); socket->deleteLater(); });
    read();
}

bool LinkedClipboard::import(const QString &sender, const QByteArray &pin, const QString &kind, const QByteArray &bytes) {
    if (kind == "text") {
        QStringDecoder decoder(QStringDecoder::Utf8);
        if (const QString text = decoder(bytes); text.isEmpty() || decoder.hasError()) return false;
    } else if (checkedImage(bytes, true).isNull()) return false;
    pending_ = bytes;
    pendingKind_ = kind;
    pendingFrom_ = sender;
    pendingPin_ = pin;
    expiry_.start(copyTimeout);
    if (copyReceived()) return true;
#ifdef Q_OS_ANDROID
    QJniObject::callStaticMethod<void>(androidClipboard, "notifyReceived", "()V");
#endif
    showStatus(tr("Clipboard received. Open Nearline and choose Copy to clipboard."));
    return true;
}

bool LinkedClipboard::copyReceived() {
    if (!pending() || !foreground() || !canUseSystemClipboard_() || !allowed(pendingFrom_, pendingPin_)) return false;
    auto *clipboard = QGuiApplication::clipboard();
    if (!clipboard) return false;
#ifndef Q_OS_ANDROID
    auto data = std::make_unique<QMimeData>();
    data->setData("application/x-nearline-received-clipboard", "1");
#endif
    if (pendingKind_ == "image") {
#ifdef Q_OS_ANDROID
        QJniEnvironment env;
        const auto data = env->NewByteArray(pending_.size());
        if (!data || env.checkAndClearExceptions()) return false;
        env->SetByteArrayRegion(data, 0, pending_.size(), reinterpret_cast<const jbyte *>(pending_.constData()));
        const auto copied = !env.checkAndClearExceptions() &&
            QJniObject::callStaticMethod<jboolean>(androidClipboard, "copyImage", "([B)Z", data);
        env->DeleteLocalRef(data);
        if (!copied) return false;
#else
        const auto image = checkedImage(pending_, true);
        if (image.isNull()) return false;
        data->setImageData(image);
#endif
    } else {
#ifdef Q_OS_ANDROID
        const auto text = QJniObject::fromString(QString::fromUtf8(pending_));
        if (!QJniObject::callStaticMethod<jboolean>(androidClipboard, "copyText", "(Ljava/lang/String;)Z", text.object<jstring>()))
            return false;
#else
        data->setText(QString::fromUtf8(pending_));
#endif
    }
#ifndef Q_OS_ANDROID
    clipboard->setMimeData(data.release());
#endif
    dismiss();
    showStatus(tr("The received clipboard is ready to paste."));
    return true;
}

void LinkedClipboard::dismiss() {
    expiry_.stop();
    pending_.clear();
    pendingKind_.clear();
    pendingFrom_.clear();
    pendingPin_.clear();
#ifdef Q_OS_ANDROID
    QJniObject::callStaticMethod<void>(androidClipboard, "clearReceivedNotice", "()V");
#endif
    emit changed();
}

int LinkedClipboard::takeShortcut() {
#ifdef Q_OS_ANDROID
    if (foreground() && enabled_) return QJniObject::callStaticMethod<jint>(androidClipboard, "takeAction", "()I");
#endif
    return 0;
}
