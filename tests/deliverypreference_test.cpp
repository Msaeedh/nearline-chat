#include "notices.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QSettings>
#include <QProcess>
#include <QTemporaryDir>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    QTemporaryDir directory;
    if (!directory.isValid()) return 1;
    app.setOrganizationName(QStringLiteral("NearlineTests"));
    app.setApplicationName(QStringLiteral("DeliveryPreference"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       args.size() > 2 ? args.at(2) : directory.path());
    if (args.size() > 2) {
        Notices reloaded;
        return reloaded.backgroundDelivery() == (args.at(1) == QStringLiteral("on")) ? 0 : 20;
    }
    const auto remains = [&](const QString &expected) {
        return QProcess::execute(app.applicationFilePath(), {expected, directory.path()}) == 0;
    };
    {
        Notices fresh;
        if (!fresh.backgroundDelivery()) return 2;
        fresh.setEnabled(false);
        fresh.setSystemAlerts(false);
        if (!fresh.backgroundDelivery()) return 3;
        fresh.setBackgroundDelivery(false);
        if (fresh.backgroundDelivery()) return 4;
    }
    if (!remains(QStringLiteral("off"))) return 5;
    {
        Notices restarted;
        if (restarted.backgroundDelivery()) return 5;
        restarted.setBackgroundDelivery(true);
        if (!restarted.backgroundDelivery()) return 6;
        restarted.stopBackgroundDeliveryForSession();
        if (!restarted.backgroundDelivery()) return 7;
    }
    if (!remains(QStringLiteral("on"))) return 8;
    {
        QSettings oldProfile;
        oldProfile.remove(QStringLiteral("notices/backgroundDelivery"));
        oldProfile.setValue(QStringLiteral("legacy/profileName"), QStringLiteral("Existing User"));
        oldProfile.sync();
        Notices migrated;
        if (!migrated.backgroundDelivery()) return 9;
    }
    {
        Notices alerts;
        alerts.setEnabled(true);
#ifdef Q_OS_WIN
        bool systemPreview = false;
        QObject::connect(&alerts, &Notices::systemPreviewRequested, &alerts,
                         [&](const QString &, const QString &) { systemPreview = true; });
#endif
        alerts.post(QStringLiteral("message"), QStringLiteral("Message from Saeed"),
                    QStringLiteral("Hello"), {}, true, {}, true);
#ifdef Q_OS_WIN
        if (!systemPreview) return 16;
#endif
        if (!alerts.entries().isEmpty() || alerts.unreadCount() != 0) return 10;
        alerts.post(QStringLiteral("connection"), QStringLiteral("Delivery timed out"), {});
        if (alerts.entries().size() != 1 || alerts.unreadCount() != 1) return 11;
        constexpr int graceMs = 25;
        const auto notify = [&](const QString &peer, bool online) {
            alerts.noteNearbyPresence(peer, QStringLiteral("Saeed"), online, graceMs);
        };
        const auto letGraceExpire = [&] {
            QEventLoop loop;
            QTimer::singleShot(graceMs * 3, &loop, &QEventLoop::quit);
            loop.exec();
        };
        notify(QStringLiteral("a"), true);
        notify(QStringLiteral("a"), true);  // Duplicate observations while online.
        notify(QStringLiteral("a"), false);
        notify(QStringLiteral("a"), true);  // Brief reconnect is not a new arrival.
        letGraceExpire();
        if (alerts.entries().size() != 2) return 12;
        notify(QStringLiteral("b"), true);  // Same name, distinct nearby device.
        if (alerts.entries().size() != 3) return 13;
        notify(QStringLiteral("a"), false);
        notify(QStringLiteral("a"), false);
        letGraceExpire();
        if (alerts.entries().size() != 4) return 14;
        notify(QStringLiteral("a"), true);
        if (alerts.entries().size() != 5) return 15;
    }
    return 0;
}
