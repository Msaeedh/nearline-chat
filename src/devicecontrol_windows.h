#pragma once

#include <QImage>
#include <QRect>
#include <QVariantList>
#include <QString>

namespace NearlineDeviceSession {

// Local Windows backend only. This class has no network or authentication
// layer; call start() only after verified linking, LAN authentication, and
// independent, explicit approval on the controlled device for this session.
// All methods other than supported() run on the GUI thread.
class WindowsDeviceControl final {
public:
    enum class LockState { Unknown, Locked, Unlocked };
    enum class Button { Left, Right, Middle };
    enum class Key { Backspace, Tab, Enter, Escape, Delete, Left, Right,
                     Up, Down, Home, End, PageUp, PageDown };

    WindowsDeviceControl() = default;
    ~WindowsDeviceControl() { stop(); }
    WindowsDeviceControl(const WindowsDeviceControl &) = delete;
    WindowsDeviceControl &operator=(const WindowsDeviceControl &) = delete;

    [[nodiscard]] static bool supported();
    [[nodiscard]] static LockState lockState();
    // OS receipt only. Never force-close apps or restart the PC.
    [[nodiscard]] static bool submitGracefulShutdown();

    // Capabilities stay disabled until a successful start. Control requires
    // view. Lock may be independently approved without exposing the screen.
    [[nodiscard]] bool start(bool allowView, bool allowControl, bool allowLock, bool allowPointer = false);
    [[nodiscard]] static QVariantList extendedDisplays();
    [[nodiscard]] bool startExtendedDisplay(const QString &displayToken);
    [[nodiscard]] bool pointerActive();
    [[nodiscard]] bool pointerMove(int dx, int dy);
    [[nodiscard]] bool pointerClick(bool right);
    [[nodiscard]] bool pointerScroll(int steps);
    [[nodiscard]] bool pointerButton(bool down);
    [[nodiscard]] bool pointerGesture(int action);
    void stop();

    // Capture the approved extended display or the ordinary session’s primary display.
    // Returns a null image when unavailable or when the session is not approved.
    [[nodiscard]] QImage frame();

    // Coordinates are normalized to the primary display: finite values [0,1].
    // The touchpad may hold the left button until release or session teardown.
    [[nodiscard]] bool move(double x, double y);
    [[nodiscard]] bool click(double x, double y, Button button);
    [[nodiscard]] bool scroll(double x, double y, int steps);
    [[nodiscard]] bool key(Key value);
    // Only these two editing keys are accepted in a pointer-only session.
    [[nodiscard]] bool pointerEditingKey(Key value);
    [[nodiscard]] bool text(const QString &value);

    // Reports whether Windows accepted the local lock request, not whether
    // Windows has finished locking. Send confirmation only after lockState()
    // reports Locked. The approved backend session is ended on acceptance.
    [[nodiscard]] bool lock();

private:
    [[nodiscard]] bool checkUnlocked();
    bool view_ = false;
    bool control_ = false;
    bool lock_ = false;
    bool pointer_ = false;
    bool leftHeld_ = false;
    bool desktopShownByPad_ = false;
#if defined(Q_OS_WIN)
    void *sessionWindow_ = nullptr;
    QString extendedToken_;
    quintptr extendedMonitor_ = 0;
    QRect extendedGeometry_;
#endif
};

} // namespace NearlineDeviceSession
