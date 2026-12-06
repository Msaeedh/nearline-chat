#include "transportsecurity.h"
#include "invites.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QTemporaryDir>
#include <QTransform>
#include <QVideoFrame>
#include <QVideoSink>
#include <QFile>
#include <QImage>

namespace {
int fail(const char *reason) {
    // Error messages deliberately do not print invite text or keys.
    qCritical("%s", reason);
    return 1;
}
}

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    Invites invites;
    const auto host = QStringLiteral("https://chat.example.invalid:8443");
    const auto room = QStringLiteral("my-room_42");
    const auto key = QString(43, QLatin1Char('a'));  // Test fixture only.
    const auto uri = invites.makeInvite(QUrl(host + QStringLiteral("/v1/sync")), room, key);
    const auto parsed = invites.parseInvite(uri);
    if (parsed.value(QStringLiteral("address")).toString() != host
        || parsed.value(QStringLiteral("room")).toString() != room
        || parsed.value(QStringLiteral("key")).toString() != key
        || !invites.takePendingInvite().isEmpty()) {
        return fail("Invite round trip or clipboard isolation failed.");
    }

    const auto title = QStringLiteral("Study & tea 50% — قرار");
    const auto titledInvite = invites.makeInvite(QUrl(host), room, key, title);
    const auto titled = invites.parseInvite(titledInvite);
    if (titled.value("title").toString() != title || titled.value("room").toString() != room
        || titled.value("key").toString() != key || invites.qrImage(titledInvite).isEmpty()
        || !invites.parseInvite(titledInvite + QStringLiteral("&title=duplicate")).isEmpty()
        || !invites.parseInvite(uri + QStringLiteral("&title=%0Aunsafe")).isEmpty()) {
        return fail("Human-readable invite title altered the room identity or accepted unsafe content.");
    }

    const auto deviceKey = NearlineSecurity::newDeviceInvite();
    const auto privateAddress = QStringLiteral("https://192.168.10.2:54759");
    const auto localInvite = invites.makeInvite(QUrl(privateAddress), room, deviceKey);
    if (deviceKey.isEmpty() || !invites.makeInvite(QUrl(privateAddress), room, key).isEmpty()
        || !invites.makeInvite(QUrl(host), room, deviceKey).isEmpty()) return fail("Device invite pins were not enforced.");
    if (invites.parseInvite(localInvite).value(QStringLiteral("address")).toString() != privateAddress
        || invites.qrImage(localInvite).isEmpty()) return fail("Private device invite failed.");
    const auto fallbackAddress = QStringLiteral("https://192.168.10.2:54765");
    const auto fallbackInvite = invites.makeInvite(QUrl(fallbackAddress), room, deviceKey);
    if (!invites.validDeviceHostAddress(QUrl(fallbackAddress))
        || invites.parseInvite(fallbackInvite).value(QStringLiteral("address")).toString() != fallbackAddress
        || invites.qrImage(fallbackInvite).isEmpty()) return fail("Fallback port device invite failed.");
    for (const auto &invalidAddress : {QStringLiteral("http://192.168.10.2:8080"),
             QStringLiteral("http://192.168.10.2:54758"), QStringLiteral("http://192.168.10.2:54766"),
             QStringLiteral("http://8.8.8.8:54760"),
             QStringLiteral("http://8.8.8.8:54759"), QStringLiteral("http://127.0.0.1:54759"),
             QStringLiteral("http://local-network.invalid:54759")}) {
        if (invites.validDeviceHostAddress(QUrl(invalidAddress))
            || !invites.makeInvite(QUrl(invalidAddress), room, key).isEmpty())
            return fail("An unsafe device host was accepted.");
    }

    const QStringList invalid{
        QStringLiteral("nearline://else?server=") + host + QStringLiteral("&room=x&key=") + key,
        uri + QStringLiteral("&room=other"),
        uri + QStringLiteral("&unexpected=x"),
        uri + QStringLiteral("#fragment"),
        QString(uri).replace(QStringLiteral("https:"), QStringLiteral("http:")),
        QString(uri).replace(QStringLiteral("chat.example.invalid"), QStringLiteral("user@chat.example.invalid")),
        QString(uri).replace(QStringLiteral("chat.example.invalid"), QStringLiteral("@chat.example.invalid")),
        QString(uri).replace(QStringLiteral("chat.example.invalid:8443"), QStringLiteral("chat.example.invalid/other")),
        QString(uri).replace(QStringLiteral("chat.example.invalid:8443"), QStringLiteral("chat.example.invalid%3Fa%3Db")),
        QString(uri).replace(QStringLiteral("chat.example.invalid:8443"), QStringLiteral("chat.example.invalid%23x")),
        QString(uri).replace(QStringLiteral("room=my-room_42"), QStringLiteral("room=bad%2Froom")),
        QString(uri).replace(key, QStringLiteral("short")),
        QString(1100, QLatin1Char('x'))
    };
    for (const auto &bad : invalid) {
        if (!invites.parseInvite(bad).isEmpty() || !invites.qrImage(bad).isEmpty()) {
            return fail("An invalid invite was accepted.");
        }
    }

    const QByteArray imgUrl = invites.qrImage(uri).toEncoded();
    const QByteArray prefix("data:image/png;base64,");
    if (!imgUrl.startsWith(prefix)) {
        return fail("QR did not produce an in-memory PNG.");
    }
    const auto png = QByteArray::fromBase64(imgUrl.mid(prefix.size()));
    const auto img = QImage::fromData(png, "PNG");
    if (img.isNull() || img.width() != img.height() || img.width() < 150
        || img.pixel(0, 0) != qRgb(255, 255, 255)) {
        return fail("QR raster or quiet zone is invalid.");
    }

    if (invites.decodeQrImage(img) != uri
        || invites.decodeQrImage(img.transformed(QTransform().rotate(90))) != uri) {
        return fail("Generated QR did not decode, including after camera rotation.");
    }
    QImage blank(200, 200, QImage::Format_RGB32);
    blank.fill(Qt::white);
    if (!invites.decodeQrImage(blank).isEmpty()) return fail("Blank image decoded as an invite.");

    QTemporaryDir images;
    if (!images.isValid()) return fail("Could not create isolation directory.");
    const auto path = QUrl::fromLocalFile(images.filePath(QStringLiteral("private-invite.png")));
    if (!invites.saveQrImage(uri, path) || invites.decodeQrFile(path) != uri
        || invites.saveQrImage("https://example.invalid", path)
        || !invites.decodeQrFile(QUrl("https://example.invalid/not-a-local-resource.png")).isEmpty()) {
        return fail("Save and import validation failed.");
    }

    QGuiApplication::clipboard()->setText(QStringLiteral("  ") + uri + QStringLiteral("\n"));
    if (invites.clipboardInvite() != uri || !invites.takePendingInvite().isEmpty())
        return fail("Clipboard did not stage only.");
    QGuiApplication::clipboard()->setText(QStringLiteral("https://example.invalid"));
    if (!invites.clipboardInvite().isEmpty()) return fail("Non-invite was read as an invite.");

    QVideoSink sink;
    QString cameraInvite;
    QObject::connect(&invites, &Invites::scannerInviteDecoded,
                     [&cameraInvite](const QString &result) { cameraInvite = result; });
    invites.setScannerVideo(&sink);
    sink.setVideoFrame(QVideoFrame(img));
    if (cameraInvite != uri || !invites.takePendingInvite().isEmpty()) {
        return fail("Camera pipeline did not decode for review.");
    }

    // Write only a synthetic test invite when an optional PNG path is supplied.
    if (argc > 1) {
        QFile out(QString::fromLocal8Bit(argv[1]));
        if (!out.open(QIODevice::WriteOnly) || out.write(png) != png.size()) {
            return fail("Could not save QR test fixture.");
        }
    }
    return 0;
}
