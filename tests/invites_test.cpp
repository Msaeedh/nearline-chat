#include "invites.h"

#include <QCoreApplication>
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
    QCoreApplication app(argc, argv);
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

    const auto privateAddress = QStringLiteral("http://192.168.10.2:54759");
    const auto localInvite = invites.makeInvite(QUrl(privateAddress), room, key);
    if (invites.parseInvite(localInvite).value(QStringLiteral("address")).toString() != privateAddress
        || invites.qrImage(localInvite).isEmpty()) return fail("Private device invite failed.");
    for (const auto &invalidAddress : {QStringLiteral("http://192.168.10.2:8080"),
             QStringLiteral("http://8.8.8.8:54759"), QStringLiteral("http://127.0.0.1:54759"),
             QStringLiteral("http://local-network.invalid:54759")}) {
        if (!invites.makeInvite(QUrl(invalidAddress), room, key).isEmpty())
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

    // Write only a synthetic test invite when an optional PNG path is supplied.
    if (argc > 1) {
        QFile out(QString::fromLocal8Bit(argv[1]));
        if (!out.open(QIODevice::WriteOnly) || out.write(png) != png.size()) {
            return fail("Could not save QR test fixture.");
        }
    }
    return 0;
}
