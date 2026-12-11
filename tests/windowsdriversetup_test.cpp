#include "windowsdriversetup.h"
#include <QCoreApplication>
#include <QTemporaryFile>
#include <QUrl>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    WindowsDriverSetup setup;
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    if (!setup.available()) return 1;
    setup.installVbCable(QUrl(QStringLiteral("https://example.invalid/driver.zip")));
    if (setup.busy() || !setup.status().contains(QStringLiteral("official"))) return 2;
    QTemporaryFile fake;
    if (!fake.open() || fake.write("not a reviewed archive") != 22 || !fake.flush()) return 3;
    setup.installVbCable(QUrl::fromLocalFile(fake.fileName()));
    if (setup.busy() || !setup.status().contains(QStringLiteral("Nothing was run"))) return 4;
#else
    if (setup.available()) return 1;
    setup.installVbCable(QUrl::fromLocalFile(QStringLiteral("unused.zip")));
    if (setup.busy() || !setup.status().isEmpty()) return 2;
#endif
    return 0;
}
