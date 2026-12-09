#include "../src/devicecontrol_windows.h"
#include <QCoreApplication>
#include <limits>

using NearlineDeviceSession::WindowsDeviceControl;

int main(int argc, char **argv)
{
    // Do not call native injection or lock on a live desktop. This process
    // deliberately has no GUI or eligible controlled session.
    const QCoreApplication app(argc, argv);
    WindowsDeviceControl backend;
    if (backend.start(true, true, true) ||
        WindowsDeviceControl::lockState() != WindowsDeviceControl::LockState::Unknown ||
        !WindowsDeviceControl::extendedDisplays().isEmpty() ||
        backend.startExtendedDisplay(QString()) ||
        backend.startExtendedDisplay(QStringLiteral("not an approved native display")) ||
        backend.start(false, false, false, true) || backend.pointerActive() ||
        backend.pointerMove(1, 1) || backend.pointerClick(false) || backend.pointerScroll(1) ||
        !backend.frame().isNull() || backend.lock() ||
        backend.move(0.5, 0.5) || backend.move(std::numeric_limits<double>::quiet_NaN(), 0.5) ||
        backend.click(0.5, 0.5, WindowsDeviceControl::Button::Left) ||
        backend.scroll(0.5, 0.5, 1) || backend.key(WindowsDeviceControl::Key::Enter) ||
        backend.text(QStringLiteral("not approved")))
        return 1;
    backend.stop();
    return backend.lock() || !backend.frame().isNull() ? 2 : 0;
}
