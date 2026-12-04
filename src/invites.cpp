#include "invites.h"
#include "privatehost.h"

#include "thirdparty/qrcodegen/qrcodegen.hpp"

#include <QBuffer>
#include <QGuiApplication>
#include <QImage>
#include <QRegularExpression>
#include <QUrlQuery>
#include <utility>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif

namespace {
constexpr int kInviteLimit = 1024;
constexpr int kAddressLimit = 512;

QUrl checkedAddress(const QUrl &value) {
    if (!value.isValid() || (value.scheme() != QStringLiteral("https") && !PrivateHost::address(value))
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

bool checkedKey(const QString &value) {
    static const QRegularExpression allowed(QStringLiteral(R"(\A[A-Za-z0-9_-]{32,128}\z)"));
    return allowed.match(value).hasMatch();
}
}

Invites::Invites(QObject *parent) : QObject(parent) {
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

QString Invites::makeInvite(const QUrl &address, const QString &room, const QString &key) const {
    const QUrl server = checkedAddress(address);
    if (server.isEmpty() || !checkedRoom(room) || !checkedKey(key)) {
        return {};
    }
    QUrl url(QStringLiteral("nearline://join"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("server"), server.toString(QUrl::FullyEncoded));
    query.addQueryItem(QStringLiteral("room"), room);
    query.addQueryItem(QStringLiteral("key"), key);
    url.setQuery(query);
    const QString result = url.toString(QUrl::FullyEncoded);
    if (result.size() > kInviteLimit) {
        return {};
    }
    return result;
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

    QString server, key, room;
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
        } else {
            return {};
        }
    }
    const QUrl address = checkedAddress(QUrl(server, QUrl::StrictMode));
    if (seen != 7 || address.isEmpty() || !checkedKey(key) || !checkedRoom(room)) {
        return {};
    }
    return {
        {QStringLiteral("address"), address.toString(QUrl::FullyEncoded)},
        {QStringLiteral("room"), room},
        {QStringLiteral("key"), key}
    };
}

QUrl Invites::qrImage(const QString &invite) const {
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
        return QUrl::fromEncoded("data:image/png;base64," + png.toBase64(), QUrl::StrictMode);
    } catch (const std::exception &) {
        return {};
    }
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
