#include "devicecontrol_windows.h"

#if defined(Q_OS_WIN)
#include <QCoreApplication>
#include <QGuiApplication>
#include <QPixmap>
#include <QScreen>
#include <QThread>

#include <cmath>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wtsapi32.h>

namespace {

bool guiThread()
{
    auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance());
    return app && QThread::currentThread() == app->thread();
}

using LockState = NearlineDeviceSession::WindowsDeviceControl::LockState;
LockState sessionLockState()
{
    // Do not guess from a black frame or missing window. Query the actual
    // session belonging to this process (Windows 10 and newer).
    LPWSTR buffer = nullptr;
    DWORD size = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                     WTSSessionInfoEx, &buffer, &size))
        return LockState::Unknown;
    LockState result = LockState::Unknown;
    if (buffer && size >= sizeof(WTSINFOEXW)) {
        const auto *info = reinterpret_cast<const WTSINFOEXW *>(buffer);
        if (info->Level == 1) {
            const auto &session = info->Data.WTSInfoExLevel1;
            if (session.SessionFlags == WTS_SESSIONSTATE_LOCK)
                result = LockState::Locked;
            else if (session.SessionState == WTSActive &&
                     session.SessionFlags == WTS_SESSIONSTATE_UNLOCK)
                result = LockState::Unlocked;
        }
    }
    WTSFreeMemory(buffer);
    return result;
}

bool onDefaultInputDesktop()
{
    // Sign-in, UAC, disconnected, and otherwise unknown input desktops are
    // never eligible. Request only the read access needed to query the name.
    const HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop)
        return false;
    wchar_t name[64]{};
    DWORD returned = 0;
    const bool queried = GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), &returned) != FALSE;
    CloseDesktop(desktop);
    return queried && returned <= sizeof(name) && lstrcmpiW(name, L"Default") == 0;
}

// A message-only window tied to this backend receives lock and session
// transitions even if a controller is idle. No local UI is shown or changed.
constexpr wchar_t sessionClassName[] = L"Nearline.LocalDeviceSessionGuard";
using SessionBackend = NearlineDeviceSession::WindowsDeviceControl;

LRESULT CALLBACK sessionWindowProc(HWND window, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        const auto *created = reinterpret_cast<const CREATESTRUCTW *>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created->lpCreateParams));
    } else if (msg == WM_WTSSESSION_CHANGE) {
        switch (wParam) {
        case WTS_CONSOLE_CONNECT:
        case WTS_CONSOLE_DISCONNECT:
        case WTS_REMOTE_CONNECT:
        case WTS_REMOTE_DISCONNECT:
        case WTS_SESSION_LOGOFF:
        case WTS_SESSION_LOCK:
        case WTS_SESSION_UNLOCK:
            if (auto *backend = reinterpret_cast<SessionBackend *>(GetWindowLongPtrW(window, GWLP_USERDATA)))
                backend->stop();
            return 0;
        default: break;
        }
    }
    return DefWindowProcW(window, msg, wParam, lParam);
}

HWND registerSessionWindow(SessionBackend *backend)
{
    const HINSTANCE module = GetModuleHandleW(nullptr);
    WNDCLASSEXW klass{};
    klass.cbSize = sizeof(klass);
    klass.hInstance = module;
    klass.lpfnWndProc = sessionWindowProc;
    klass.lpszClassName = sessionClassName;
    if (!RegisterClassExW(&klass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return nullptr;
    const HWND window = CreateWindowExW(0, sessionClassName, L"", 0, 0, 0, 0, 0,
                                         HWND_MESSAGE, nullptr, module, backend);
    if (!window)
        return nullptr;
    if (!WTSRegisterSessionNotification(window, NOTIFY_FOR_THIS_SESSION)) {
        DestroyWindow(window);
        return nullptr;
    }
    return window;
}

bool inputAllowed()
{
    // Never combine a remote event with physically held OS shortcut keys.
    // No OS-wide shortcuts or secure attention sequences are synthesized.
    for (const int key : {VK_SHIFT, VK_CONTROL, VK_MENU, VK_LWIN, VK_RWIN})
        if (GetAsyncKeyState(key) & 0x8000)
            return false;
    return GetForegroundWindow() != nullptr;
}

bool normalized(double v) { return std::isfinite(v) && 0.0 <= v && v <= 1.0; }

INPUT mouse(DWORD flags, DWORD data = 0, LONG x = 0, LONG y = 0)
{
    INPUT event{};
    event.type = INPUT_MOUSE;
    event.mi.dx = x;
    event.mi.dy = y;
    event.mi.mouseData = data;
    event.mi.dwFlags = flags;
    return event;
}

INPUT position(double x, double y)
{
    // Without MOUSEEVENTF_VIRTUALDESK Windows maps the normalized absolute
    // coordinates only to the primary display (the same source we capture).
    return mouse(MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_MOVE, 0,
                 static_cast<LONG>(std::lround(x * 65535.0)),
                 static_cast<LONG>(std::lround(y * 65535.0)));
}

INPUT keyboard(WORD vk, WORD scan, DWORD flags)
{
    INPUT event{};
    event.type = INPUT_KEYBOARD;
    event.ki.wVk = vk;
    event.ki.wScan = scan;
    event.ki.dwFlags = flags;
    return event;
}

bool dispatch(INPUT *events, UINT size)
{
    // The final local checks are immediately before the input; Windows
    // additionally applies UIPI. Never elevate or switch input desktops.
    if (sessionLockState() != LockState::Unlocked || !onDefaultInputDesktop() || !inputAllowed())
        return false;
    const UINT sent = SendInput(size, events, sizeof(INPUT));
    if (sent == size)
        return true;
    // The only incomplete primitives possible are a single bounded input
    // pair. Best-effort release strictly on the original unlocked desktop.
    if (sent > 0) {
        auto release = events[sent];
        const bool keyUp = release.type == INPUT_KEYBOARD && (release.ki.dwFlags & KEYEVENTF_KEYUP);
        const bool mouseUp = release.type == INPUT_MOUSE &&
                (release.mi.dwFlags & (MOUSEEVENTF_LEFTUP | MOUSEEVENTF_RIGHTUP | MOUSEEVENTF_MIDDLEUP));
        if ((keyUp || mouseUp) && sessionLockState() == LockState::Unlocked && onDefaultInputDesktop())
            SendInput(1, &release, sizeof(INPUT));
    }
    return false;
}
} // namespace

namespace NearlineDeviceSession {

bool WindowsDeviceControl::supported() { return true; }
WindowsDeviceControl::LockState WindowsDeviceControl::lockState()
{
    return guiThread() ? sessionLockState() : LockState::Unknown;
}

bool WindowsDeviceControl::checkUnlocked()
{
    if (!guiThread())
        return false;
    if (sessionLockState() == LockState::Unlocked && onDefaultInputDesktop())
        return true;
    stop();
    return false;
}

bool WindowsDeviceControl::start(bool allowView, bool allowControl, bool allowLock, bool allowPointer)
{
    if (!guiThread())
        return false;
    stop();
    if ((!allowView && !allowLock && !allowPointer) || (allowControl && !allowView)
            || (allowPointer && (allowView || allowControl || allowLock)) || !checkUnlocked())
        return false;
    sessionWindow_ = registerSessionWindow(this);
    if (!sessionWindow_ || !checkUnlocked()) {
        stop();
        return false;
    }
    view_ = allowView;
    control_ = allowControl;
    lock_ = allowLock;
    pointer_ = allowPointer;
    return true;
}

void WindowsDeviceControl::stop()
{
    view_ = control_ = lock_ = pointer_ = false;
    if (const auto window = static_cast<HWND>(sessionWindow_)) {
        sessionWindow_ = nullptr;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        WTSUnRegisterSessionNotification(window);
        DestroyWindow(window);
    }
    // Primitives always pair key/button press and release in the same call.
}

QImage WindowsDeviceControl::frame()
{
    if (!view_ || !checkUnlocked())
        return {};
    auto *screen = QGuiApplication::primaryScreen();
    if (!screen)
        return {};
    const auto pixmap = screen->grabWindow(0);
    // Drop a capture if locking or entering a protected desktop raced us.
    if (pixmap.isNull() || !checkUnlocked())
        return {};
    QImage image = pixmap.toImage();
    if (image.width() > 1280 || image.height() > 720)
        image = image.scaled(1280, 720, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

bool WindowsDeviceControl::pointerActive() { return pointer_ && checkUnlocked(); }

bool WindowsDeviceControl::pointerMove(int dx, int dy)
{
    if (dx < -120 || dx > 120 || dy < -120 || dy > 120
            || (!dx && !dy) || !pointerActive()) return false;
    auto event = mouse(MOUSEEVENTF_MOVE, 0, dx, dy);
    return dispatch(&event, 1);
}

bool WindowsDeviceControl::pointerClick(bool right)
{
    if (!pointerActive()) return false;
    INPUT events[]{mouse(right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN),
                   mouse(right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP)};
    return dispatch(events, 2);
}

bool WindowsDeviceControl::pointerScroll(int steps)
{
    if (!steps || steps < -4 || steps > 4 || !pointerActive()) return false;
    auto event = mouse(MOUSEEVENTF_WHEEL, static_cast<DWORD>(steps * WHEEL_DELTA));
    return dispatch(&event, 1);
}

bool WindowsDeviceControl::move(double x, double y)
{
    if (!normalized(x) || !normalized(y) || !control_ || !checkUnlocked())
        return false;
    auto event = position(x, y);
    return dispatch(&event, 1);
}

bool WindowsDeviceControl::click(double x, double y, Button button)
{
    if (!normalized(x) || !normalized(y) || !control_ || !checkUnlocked())
        return false;
    DWORD down = 0, up = 0;
    switch (button) {
    case Button::Left: down = MOUSEEVENTF_LEFTDOWN; up = MOUSEEVENTF_LEFTUP; break;
    case Button::Right: down = MOUSEEVENTF_RIGHTDOWN; up = MOUSEEVENTF_RIGHTUP; break;
    case Button::Middle: down = MOUSEEVENTF_MIDDLEDOWN; up = MOUSEEVENTF_MIDDLEUP; break;
    default: return false;
    }
    INPUT events[]{position(x, y), mouse(down), mouse(up)};
    return dispatch(events, 3);
}

bool WindowsDeviceControl::scroll(double x, double y, int steps)
{
    if (!normalized(x) || !normalized(y) || steps == 0 || steps < -8 || steps > 8 ||
        !control_ || !checkUnlocked())
        return false;
    INPUT events[]{position(x, y), mouse(MOUSEEVENTF_WHEEL, static_cast<DWORD>(steps * WHEEL_DELTA))};
    return dispatch(events, 2);
}

bool WindowsDeviceControl::key(Key value)
{
    if (!control_ || !checkUnlocked())
        return false;
    WORD vk = 0;
    DWORD flags = 0;
    switch (value) {
    case Key::Backspace: vk = VK_BACK; break;
    case Key::Tab: vk = VK_TAB; break;
    case Key::Enter: vk = VK_RETURN; break;
    case Key::Escape: vk = VK_ESCAPE; break;
    case Key::Delete: vk = VK_DELETE; flags = KEYEVENTF_EXTENDEDKEY; break;
    case Key::Left: vk = VK_LEFT; flags = KEYEVENTF_EXTENDEDKEY; break;
    case Key::Right: vk = VK_RIGHT; flags = KEYEVENTF_EXTENDEDKEY; break;
    case Key::Up: vk = VK_UP; flags = KEYEVENTF_EXTENDEDKEY; break;
    case Key::Down: vk = VK_DOWN; flags = KEYEVENTF_EXTENDEDKEY; break;
    case Key::Home: vk = VK_HOME; flags = KEYEVENTF_EXTENDEDKEY; break;
    case Key::End: vk = VK_END; flags = KEYEVENTF_EXTENDEDKEY; break;
    case Key::PageUp: vk = VK_PRIOR; flags = KEYEVENTF_EXTENDEDKEY; break;
    case Key::PageDown: vk = VK_NEXT; flags = KEYEVENTF_EXTENDEDKEY; break;
    default: return false;
    }
    INPUT events[]{keyboard(vk, 0, flags), keyboard(vk, 0, flags | KEYEVENTF_KEYUP)};
    return dispatch(events, 2);
}

bool WindowsDeviceControl::text(const QString &value)
{
    if (value.isEmpty() || value.size() > 128 || !control_ || !checkUnlocked())
        return false;
    std::vector<INPUT> events;
    events.reserve(static_cast<std::size_t>(value.size() * 2));
    for (qsizetype i = 0; i < value.size(); ++i) {
        const QChar ch = value.at(i);
        if ((ch.isHighSurrogate() && (i + 1 == value.size() || !value.at(i + 1).isLowSurrogate())) ||
            (ch.isLowSurrogate() && (i == 0 || !value.at(i - 1).isHighSurrogate())) ||
            ch.category() == QChar::Other_Control || ch.category() == QChar::Separator_Line ||
            ch.category() == QChar::Separator_Paragraph)
            return false;
        events.push_back(keyboard(0, ch.unicode(), KEYEVENTF_UNICODE));
        events.push_back(keyboard(0, ch.unicode(), KEYEVENTF_UNICODE | KEYEVENTF_KEYUP));
    }
    return dispatch(events.data(), static_cast<UINT>(events.size()));
}

bool WindowsDeviceControl::lock()
{
    if (!lock_ || !checkUnlocked())
        return false;
    if (!LockWorkStation())
        return false;
    stop();
    return true;
}

} // namespace NearlineDeviceSession

#else

namespace NearlineDeviceSession {
bool WindowsDeviceControl::supported() { return false; }
WindowsDeviceControl::LockState WindowsDeviceControl::lockState() { return LockState::Unknown; }
bool WindowsDeviceControl::start(bool, bool, bool, bool) { return false; }
bool WindowsDeviceControl::pointerActive() { return false; }
bool WindowsDeviceControl::pointerMove(int, int) { return false; }
bool WindowsDeviceControl::pointerClick(bool) { return false; }
bool WindowsDeviceControl::pointerScroll(int) { return false; }
void WindowsDeviceControl::stop() {}
bool WindowsDeviceControl::checkUnlocked() { return false; }
QImage WindowsDeviceControl::frame() { return {}; }
bool WindowsDeviceControl::move(double, double) { return false; }
bool WindowsDeviceControl::click(double, double, Button) { return false; }
bool WindowsDeviceControl::scroll(double, double, int) { return false; }
bool WindowsDeviceControl::key(Key) { return false; }
bool WindowsDeviceControl::text(const QString &) { return false; }
bool WindowsDeviceControl::lock() { return false; }
} // namespace NearlineDeviceSession

#endif
