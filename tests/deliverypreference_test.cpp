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
    return 0;
}
