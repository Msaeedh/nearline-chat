#include "notices.h"

#include <QCoreApplication>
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
        if (!fresh.backgroundDelivery() || !fresh.directMessageAlerts() || !fresh.roomMentionAlerts()) return 2;
        fresh.setDirectMessageAlerts(false);
        if (fresh.directMessageAlerts() || !fresh.roomMentionAlerts()) return 21;
        fresh.setEnabled(false);
        fresh.setSystemAlerts(false);
        if (!fresh.backgroundDelivery()) return 3;
        fresh.setBackgroundDelivery(false);
        if (fresh.backgroundDelivery()) return 4;
    }
    if (!remains(QStringLiteral("off"))) return 5;
    {
        Notices restarted;
        if (restarted.backgroundDelivery() || restarted.directMessageAlerts() || !restarted.roomMentionAlerts()) return 5;
        restarted.setRoomMentionAlerts(false);
        restarted.setDirectMessageAlerts(true);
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
        if (!migrated.backgroundDelivery() || !migrated.directMessageAlerts() || migrated.roomMentionAlerts()) return 9;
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
#ifdef Q_OS_WIN
        bool systemActivity = false;
        QObject::connect(&alerts, &Notices::systemNotificationRequested, &alerts,
                         [&](const QString &) { systemActivity = true; });
#endif
        alerts.post(QStringLiteral("nearby"), QStringLiteral("Saeed is nearby"), QStringLiteral("Nearby"));
        alerts.post(QStringLiteral("nearby"), QStringLiteral("Saeed is no longer nearby"), QStringLiteral("Nearby"));
        alerts.post(QStringLiteral("nearby"), QStringLiteral("Saeed is nearby"), QStringLiteral("Nearby"));
        if (alerts.entries().size() != 1 || alerts.unreadCount() != 1) return 12;
#ifdef Q_OS_WIN
        if (systemActivity) return 13;  // Discovery has never been a system alert.
        alerts.post(QStringLiteral("nearby"), QStringLiteral("Explicit system request"), {}, {}, true);
        if (!systemActivity || alerts.entries().size() != 1 || alerts.unreadCount() != 1) return 14;
#endif
        alerts.post(QStringLiteral("file"), QStringLiteral("Nearby file needs approval"), {});
        if (alerts.entries().size() != 2 || alerts.unreadCount() != 2) return 15;
        if (alerts.entries().last().toMap().value(QStringLiteral("title")).toString()
                != QStringLiteral("Delivery timed out")) return 17;
    }
    return 0;
}
