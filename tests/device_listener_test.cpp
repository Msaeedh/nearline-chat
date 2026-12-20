#include "devicecompanion.h"
#include "localpairing.h"
#include "peerhub.h"
#include "transportsecurity.h"

#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUuid>

#include <memory>

int main(int argc, char **argv)
{
    QTemporaryDir temporaryHome;
    if (!temporaryHome.isValid()) qFatal("Could not allocate a temporary home");
    qputenv("HOME", temporaryHome.path().toUtf8());
    qputenv("XDG_CONFIG_HOME", temporaryHome.path().toUtf8());
    qputenv("XDG_DATA_HOME", temporaryHome.path().toUtf8());
    QGuiApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    app.setOrganizationName(QStringLiteral("NearlineTest"));
    app.setApplicationName(QStringLiteral("device-listener-") + QUuid::createUuid().toString(QUuid::Id128));
    const auto testDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (testDir.isEmpty() || !QDir().mkpath(testDir))
        qFatal("Could not create isolated app data");
    struct TestDataCleanup {
        QDir dir;
        ~TestDataCleanup() { dir.removeRecursively(); }
    } cleanup{QDir(testDir)};

    LocalPairing pairing;
    PeerHub::DiscoveryOptions options;
    options.bindPort = 0;
    options.loopbackTargets = {0};
    options.savePreferences = options.saveHistory = false;
    PeerHub hub(options);
    auto companion = std::make_unique<DeviceCompanion>(&pairing, &hub);
    QCoreApplication::processEvents();
    if (companion->listening()) qFatal("Devices must not be listening without a saved pairing");

    const auto pin = NearlineSecurity::deviceFingerprint();
    if (pin.size() != 32) qFatal("Could not initialize the synthetic device identity");
    auto peerPin = pin;
    peerPin[0] = char(quint8(peerPin[0]) ^ 1);
    {
        QFile records(cleanup.dir.filePath("local-paired-devices-v1.json"));
        const auto bytes = QJsonDocument(QJsonObject{
            {"self", "fixture-self"}, {"pin", QString::fromLatin1(pin.toHex())},
            {"devices", QJsonArray{QJsonObject{{"id", "fixture-peer"}, {"name", "Fixture"}, {"type", "pc"},
                {"pin", QString::fromLatin1(peerPin.toHex())}, {"suffix", "3484"}}}}
        }).toJson();
        if (!records.open(QIODevice::WriteOnly) || records.write(bytes) != bytes.size())
            qFatal("Could not write synthetic pairing");
    }
    // Deliberately do not dispatch the event loop after each change. The
    // listener must react to the signals, not wait for an idle polling tick.
    pairing.setSelf("fixture-self", "Local", "phone");
    if (!companion->listening()) qFatal("Pairing should start listening immediately");
    hub.setActive(false);
    if (companion->listening()) qFatal("Disabling Nearby should stop listening immediately");
    hub.setActive(true);
    if (!companion->listening()) qFatal("Re-enabling Nearby should resume listening immediately");

    // A restart with an existing pair also needs to advertise readiness.
    companion.reset();
    companion = std::make_unique<DeviceCompanion>(&pairing, &hub);
    QCoreApplication::processEvents();
    if (!companion->listening()) qFatal("Existing pair should start listening at initialization");

    if (!pairing.unpair("fixture-peer") || companion->listening())
        qFatal("Removing the last pair should stop listening immediately");
    return 0;
}
