#include "../src/trusteddeviceaccess.h"

#include <QCoreApplication>
#include <QTemporaryDir>

#define CHECK(condition) do { if (!(condition)) { qCritical("Trusted access test failed at line %d", __LINE__); return 1; } } while (false)

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    CHECK(directory.isValid());
    QSettings settings(directory.filePath("policy.ini"), QSettings::IniFormat);
    using namespace NearlineDeviceAccess;
    const QByteArray owner(32, 'o'), phone(32, 'p'), replacement(32, 'r');
    const auto recorded = key(owner, phone, "phone");
    const auto reusedId = key(owner, replacement, "phone");
    CHECK(!recorded.isEmpty() && recorded != reusedId && recorded != key(owner, phone, "different"));
    const auto firstPair = key(owner, phone, "phone", QByteArray(32, 'a'));
    const auto newPair = key(owner, phone, "phone", QByteArray(32, 'b'));
    CHECK(!firstPair.isEmpty() && firstPair != recorded && newPair != firstPair);
    CHECK(key(owner, phone, "phone", QByteArray(2, 'c')).isEmpty());
    CHECK(key(owner, owner, "phone").isEmpty() && key(owner, QByteArray(), "phone").isEmpty());
    CHECK(configured(settings, recorded) == -1 && !allowed(-1, Policy::Storage));
    settings.setValue(recorded, 0);
    CHECK(configured(settings, recorded) == 0 && !allowed(0, Policy::Storage));
    settings.setValue(recorded, Policy::Screen | Policy::Control | Policy::Storage);
    const int saved = configured(settings, recorded);
    CHECK(!keepsStorageOnDarkDisplay(-1) && !keepsStorageOnDarkDisplay(saved));
    CHECK(!keepsStorageOnDarkDisplay(KeepStorageOnDarkDisplay));
    CHECK(keepsStorageOnDarkDisplay(Policy::Storage | KeepStorageOnDarkDisplay));
    CHECK(!allowed(Policy::Storage | KeepStorageOnDarkDisplay, KeepStorageOnDarkDisplay));
    CHECK(!allowed(Policy::Storage | KeepStorageOnDarkDisplay, Policy::Storage | KeepStorageOnDarkDisplay));
    CHECK(allowed(Policy::Storage | KeepStorageOnDarkDisplay, Policy::Storage));
    CHECK(allowed(saved, Policy::Storage) && allowed(saved, Policy::Screen));
    CHECK(allowed(saved, Policy::Screen | Policy::Control | Policy::Clipboard));
    CHECK(!allowed(saved, Policy::Clipboard));
    CHECK(allowed(Policy::Clipboard, Policy::Clipboard));
    CHECK(!allowed(Policy::Clipboard, Policy::Pointer | Policy::Clipboard));
    CHECK(allowed(Policy::Pointer, Policy::Pointer | Policy::Clipboard));
    CHECK(!allowed(Policy::Clipboard, Policy::Screen | Policy::Clipboard));
    CHECK(!allowed(saved, Policy::Lock) && !allowed(saved, Policy::WakeSetup));
    CHECK(!allowed(configured(settings, reusedId), Policy::Storage));
    CHECK(!allowed(-1, Policy::Shutdown) && !allowed(0, Policy::Shutdown));
    CHECK(!allowed(639, Policy::Shutdown)); // Legacy desktop defaults must not opt in.
    CHECK(!allowsPresentation(-1) && !allowsPresentation(639));
    settings.setValue(recorded, ControlPresentation);
    CHECK(allowsPresentation(configured(settings, recorded)));
    CHECK(!allowsPresentation(configured(settings, reusedId)));
    CHECK(!allowed(ControlPresentation, ControlPresentation)); // Not a device-session capability.
    settings.setValue(recorded, Policy::Shutdown);
    CHECK(allowed(configured(settings, recorded), Policy::Shutdown));
    CHECK(!allowed(configured(settings, reusedId), Policy::Shutdown));
    settings.setValue(recorded, QStringLiteral("missing"));
    CHECK(configured(settings, recorded) == -1);
    settings.setValue(recorded, Policy::WakeSetup);
    CHECK(configured(settings, recorded) == -1);
    settings.remove(recorded);
    CHECK(!allowed(configured(settings, recorded), Policy::Screen));
    return 0;
}
