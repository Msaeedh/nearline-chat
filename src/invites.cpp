#include "invites.h"
#include "privatehost.h"
#include "transportsecurity.h"

#include "thirdparty/qrcodegen/qrcodegen.hpp"
#include "thirdparty/quirc/quirc.h"

#include <QBuffer>
#include <QClipboard>
#include <QCoreApplication>
#include <QFile>
#include <QDesktopServices>
#include <QImageReader>
#include <QPermissions>
#include <QSaveFile>
#include <QVideoFrame>
#include <QVideoSink>
#include <cstring>
#include <memory>
#include <QGuiApplication>
#include <QImage>
#include <QRegularExpression>
#include <QUrlQuery>
#include <utility>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#include <QJniEnvironment>
#endif

#ifdef Q_OS_IOS
bool shareInvitePngOnIos(const QByteArray &png);
#endif

namespace {
constexpr int kInviteLimit = 1024;
constexpr int kAddressLimit = 512;

QUrl checkedAddress(const QUrl &value) {
    if (!value.isValid() || value.scheme() != QStringLiteral("https")
        || value.host().isEmpty() || value.authority(QUrl::FullyEncoded).contains(QLatin1Char('@'))
        || value.hasQuery() || value.hasFragment() || value.toEncoded().size() > kAddressLimit
        || value.port(-1) == 0) {
        return {};
    }
    const auto path = value.path(QUrl::FullyEncoded);
    if (!path.isEmpty() && path != QStringLiteral("/") && path != QStringLiteral("/v1/sync")) {
        return {};
    }
    QUrl address(value);
    address.setPath(QString());
    return address;
}

bool checkedRoom(const QString &value) {
    static const QRegularExpression allowed(QStringLiteral(R"(\A[A-Za-z0-9_-]{1,64}\z)"));
    return allowed.match(value).hasMatch();
}

bool checkedTitle(const QString &value) {
    if (value.size() > 64 || value != value.trimmed()) return false;
    for (qsizetype i = 0; i < value.size(); ++i) {
        const auto ch = value.at(i);
        if (ch.isHighSurrogate()) {
            if (++i >= value.size() || !value.at(i).isLowSurrogate()) return false;
            continue;
        }
        const auto category = ch.category();
        if (ch.isLowSurrogate() || category == QChar::Other_Control || category == QChar::Separator_Line
            || category == QChar::Separator_Paragraph
            || (category == QChar::Other_Format && ch.unicode() != 0x200c && ch.unicode() != 0x200d)) return false;
    }
    return true;
}

bool checkedKey(const QString &value) {
    static const QRegularExpression allowed(QStringLiteral(R"(\A[A-Za-z0-9_-]{32,128}\z)"));
    return allowed.match(value).hasMatch();
}
}

Invites::Invites(QObject *parent) : QObject(parent) {
#ifdef Q_OS_IOS
    QDesktopServices::setUrlHandler(QStringLiteral("nearline"), this, "stageIosInvite");
#endif
#ifdef Q_OS_ANDROID
    // Java owns the incoming Intent. Check only while foregrounded; a warm link
    // may arrive without an application-state transition.
    androidPoll_.setInterval(750);
    connect(&androidPoll_, &QTimer::timeout, this, &Invites::collectAndroidInvite);
    const auto checkAppState = [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) {
            collectAndroidInvite();
            androidPoll_.start();
        } else {
            androidPoll_.stop();
        }
    };
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, checkAppState);
    QTimer::singleShot(0, this, [checkAppState] { checkAppState(qGuiApp->applicationState()); });
#endif
}

Invites::~Invites() {
#ifdef Q_OS_IOS
    QDesktopServices::unsetUrlHandler(QStringLiteral("nearline"));
#endif
}

#ifdef Q_OS_IOS
void Invites::stageIosInvite(const QUrl &url) {
    const auto text = url.toString(QUrl::FullyEncoded);
    if (!parseInvite(text).isEmpty()) {
        pendingInvite_ = text;
        emit pendingInviteAvailable();
    }
}
#endif

QString Invites::makeInvite(const QUrl &address, const QString &room, const QString &key) const {
    return makeInvite(address, room, key, {});
}

QString Invites::makeInvite(const QUrl &address, const QString &room, const QString &key,
                             const QString &title) const {
    const QUrl server = checkedAddress(address);
    if (server.isEmpty() || !checkedRoom(room) || !checkedKey(key)
        || (PrivateHost::address(server) != !NearlineSecurity::inviteFingerprint(key).isEmpty())) {
        return {};
    }
    QUrl url(QStringLiteral("nearline://join"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("server"), server.toString(QUrl::FullyEncoded));
    query.addQueryItem(QStringLiteral("room"), room);
    query.addQueryItem(QStringLiteral("key"), key);
    if (!title.isEmpty() && title != room && checkedTitle(title)) {
        auto titled = query;
        titled.addQueryItem(QStringLiteral("title"), QString::fromLatin1(QUrl::toPercentEncoding(title)));
        url.setQuery(titled);
        const auto result = url.toString(QUrl::FullyEncoded);
        if (result.size() <= kInviteLimit) return result;
    }
    // A very long encoding must not make the underlying invitation unusable.
    url.setQuery(query);
    const QString result = url.toString(QUrl::FullyEncoded);
    if (result.size() > kInviteLimit) {
        return {};
    }
    return result;
}

bool Invites::validDeviceHostAddress(const QUrl &address) const {
    return PrivateHost::address(checkedAddress(address));
}

QVariantMap Invites::parseInvite(const QString &invite) const {
    if (invite.size() > kInviteLimit) {
        return {};
    }
    const QUrl url(invite.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || url.scheme() != QStringLiteral("nearline")
        || url.authority(QUrl::FullyEncoded) != QStringLiteral("join")
        || !url.path().isEmpty() || url.hasFragment() || !url.hasQuery()) {
        return {};
    }

    QString server, key, room, title;
    int seen = 0;
    for (const auto &entry : QUrlQuery(url).queryItems(QUrl::FullyDecoded)) {
        if (entry.first == QStringLiteral("server") && !(seen & 1)) {
            seen |= 1;
            server = entry.second;
        } else if (entry.first == QStringLiteral("room") && !(seen & 2)) {
            seen |= 2;
            room = entry.second;
        } else if (entry.first == QStringLiteral("key") && !(seen & 4)) {
            seen |= 4;
            key = entry.second;
        } else if (entry.first == QStringLiteral("title") && !(seen & 8)) {
            seen |= 8;
            title = entry.second;
        } else {
            return {};
        }
    }
    const QUrl address = checkedAddress(QUrl(server, QUrl::StrictMode));
    if ((seen & 7) != 7 || address.isEmpty() || !checkedKey(key) || !checkedRoom(room)
        || (PrivateHost::address(address) != !NearlineSecurity::inviteFingerprint(key).isEmpty())
        || ((seen & 8) && (title.isEmpty() || !checkedTitle(title)))) {
        return {};
    }
    QVariantMap fields{{QStringLiteral("address"), address.toString(QUrl::FullyEncoded)},
                       {QStringLiteral("room"), room}, {QStringLiteral("key"), key}};
    if (!title.isEmpty()) fields.insert(QStringLiteral("title"), title);
    return fields;
}

QUrl Invites::qrImage(const QString &invite) const {
    const auto png = renderQrPng(invite);
    return png.isEmpty() ? QUrl{} : QUrl::fromEncoded("data:image/png;base64," + png.toBase64(), QUrl::StrictMode);
}

QByteArray Invites::renderQrPng(const QString &invite) const {
    const auto fields = parseInvite(invite);
    if (fields.isEmpty()) {
        return {};
    }
    const auto bytes = makeInvite(QUrl(fields.value(QStringLiteral("address")).toString()),
        fields.value(QStringLiteral("room")).toString(),
        fields.value(QStringLiteral("key")).toString()).toLatin1();
    if (bytes.isEmpty()) {
        return {};
    }
    try {
        const auto qr = qrcodegen::QrCode::encodeText(bytes.constData(), qrcodegen::QrCode::Ecc::MEDIUM);
        constexpr int quiet = 4;
        constexpr int scale = 6;
        const int dimension = (qr.getSize() + 2 * quiet) * scale;
        QImage raster(dimension, dimension, QImage::Format_RGB32);
        if (raster.isNull()) {
            return {};
        }
        raster.fill(Qt::white);
        for (int y = 0; y < qr.getSize(); ++y) {
            for (int x = 0; x < qr.getSize(); ++x) {
                if (!qr.getModule(x, y)) {
                    continue;
                }
                for (int sy = 0; sy < scale; ++sy) {
                    auto *row = reinterpret_cast<QRgb *>(raster.scanLine((y + quiet) * scale + sy));
                    for (int sx = 0; sx < scale; ++sx) {
                        row[(x + quiet) * scale + sx] = qRgb(0, 0, 0);
                    }
                }
            }
        }
        QByteArray png;
        QBuffer output(&png);
        if (!output.open(QIODevice::WriteOnly) || !raster.save(&output, "PNG")) {
            return {};
        }
        return png;
    } catch (const std::exception &) {
        return {};
    }
}

QString Invites::clipboardInvite() const {
    // Read only in response to an explicit Paste action; never watch the clipboard.
    if (!qobject_cast<QGuiApplication *>(QCoreApplication::instance())) return {};
    const auto text = QGuiApplication::clipboard()->text().trimmed();
    return parseInvite(text).isEmpty() ? QString{} : text;
}

QString Invites::decodeQrImage(const QImage &image) const {
    if (image.isNull() || image.width() < 21 || image.height() < 21) return {};
    constexpr int maxSide = 1280;
    const auto fit = image.width() > maxSide || image.height() > maxSide
        ? image.scaled(maxSide, maxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation) : image;
    const auto grayscale = fit.convertToFormat(QImage::Format_Grayscale8);
    if (grayscale.isNull() || grayscale.width() < 21 || grayscale.height() < 21) return {};

    const std::unique_ptr<quirc, decltype(&quirc_destroy)> decoder(quirc_new(), quirc_destroy);
    if (!decoder || quirc_resize(decoder.get(), grayscale.width(), grayscale.height()) != 0) return {};
    auto *pixels = quirc_begin(decoder.get(), nullptr, nullptr);
    for (int y = 0; y < grayscale.height(); ++y)
        std::memcpy(pixels + static_cast<size_t>(y) * grayscale.width(),
                    grayscale.constScanLine(y), grayscale.width());
    quirc_end(decoder.get());
    for (int i = 0; i < qMin(quirc_count(decoder.get()), 8); ++i) {
        quirc_code code{};
        quirc_data data{};
        quirc_extract(decoder.get(), i, &code);
        auto result = quirc_decode(&code, &data);
        if (result == QUIRC_ERROR_DATA_ECC) {
            quirc_flip(&code);
            result = quirc_decode(&code, &data);
        }
        if (result != QUIRC_SUCCESS || data.payload_len < 1 || data.payload_len > kInviteLimit) continue;
        const auto candidate = QString::fromUtf8(reinterpret_cast<const char *>(data.payload), data.payload_len);
        if (!parseInvite(candidate).isEmpty()) return candidate.trimmed();
    }
    return {};
}

QString Invites::decodeQrFile(const QUrl &file) const {
    if (!file.isLocalFile() && file.scheme() != QStringLiteral("content")) return {};
    QFile input(file.isLocalFile() ? file.toLocalFile() : file.toString());
    constexpr qint64 maxFile = 20 * 1024 * 1024;
    if (!input.open(QIODevice::ReadOnly) || input.size() > maxFile) return {};
    // Put even a content provider with no reliable length behind an explicit limit.
    auto bytes = input.read(maxFile + 1);
    if (bytes.isEmpty() || bytes.size() > maxFile) return {};
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::ReadOnly)) return {};
    QImageReader reader(&buffer);
    const auto format = reader.format().toLower();
    if (format != "png" && format != "jpeg" && format != "jpg") return {};
    reader.setAutoTransform(true);
    const auto size = reader.size();
    if (!size.isValid() || qint64(size.width()) * size.height() > 48'000'000) return {};
    if (size.width() > 1280 || size.height() > 1280)
        reader.setScaledSize(size.scaled(1280, 1280, Qt::KeepAspectRatio));
    return decodeQrImage(reader.read());
}

bool Invites::saveQrImage(const QString &invite, const QUrl &file) const {
    if (!file.isLocalFile()) return false;
    const auto png = renderQrPng(invite);
    if (png.isEmpty()) return false;
    QSaveFile output(file.toLocalFile());
    return output.open(QIODevice::WriteOnly) && output.write(png) == png.size() && output.commit();
}

bool Invites::shareQrImage(const QString &invite) const {
#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    const auto png = renderQrPng(invite);
    if (png.isEmpty()) return false;
#ifdef Q_OS_ANDROID
    const auto activity = QNativeInterface::QAndroidApplication::context();
    if (!activity.isValid()) return false;
    QJniEnvironment env;
    const auto raw = env->NewByteArray(png.size());
    if (!raw) {
        env.checkAndClearExceptions();
        return false;
    }
    const auto array = QJniObject::fromLocalRef(raw);
    env->SetByteArrayRegion(array.object<jbyteArray>(), 0, png.size(),
                            reinterpret_cast<const jbyte *>(png.constData()));
    if (env.checkAndClearExceptions()) return false;
    return QJniObject::callStaticMethod<jboolean>("com/saeed/nearlinechat/NearlineInviteShare",
        "share", "(Landroid/content/Context;[B)Z", activity.object<jobject>(), array.object<jbyteArray>());
#else
    return shareInvitePngOnIos(png);
#endif
#else
    Q_UNUSED(invite);
    return false;
#endif
}

void Invites::requestScannerCamera() {
    const QCameraPermission camera;
    const auto status = qApp->checkPermission(camera);
    if (status != Qt::PermissionStatus::Undetermined) {
        emit scannerCameraPermission(status == Qt::PermissionStatus::Granted);
        return;
    }
    qApp->requestPermission(camera, this, [this](const QPermission &result) {
        emit scannerCameraPermission(result.status() == Qt::PermissionStatus::Granted);
    });
}

void Invites::setScannerVideo(QObject *videoSink) {
    disconnect(scannerConnection_);
    scannerConnection_ = {};
    scannerInterval_.invalidate();
    auto *sink = qobject_cast<QVideoSink *>(videoSink);
    if (!sink) return;
    scannerConnection_ = connect(sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &frame) {
        if (scannerInterval_.isValid() && scannerInterval_.elapsed() < 300) return;
        scannerInterval_.start();
        if (!frame.isValid() || frame.width() > 4096 || frame.height() > 4096) return;
        const auto invite = decodeQrImage(frame.toImage());
        if (!invite.isEmpty()) {
            setScannerVideo(nullptr);
            emit scannerInviteDecoded(invite);
        }
    });
}

QString Invites::takePendingInvite() {
    return std::exchange(pendingInvite_, {});
}

#ifdef Q_OS_ANDROID
void Invites::collectAndroidInvite() {
    const auto text = QJniObject::callStaticObjectMethod("com/saeed/nearlinechat/NearlineActivity",
        "takePendingInvite", "()Ljava/lang/String;").toString();
    if (!text.isEmpty() && !parseInvite(text).isEmpty()) {
        pendingInvite_ = text;
        emit pendingInviteAvailable();
    }
}
#endif
