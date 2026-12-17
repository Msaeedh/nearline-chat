#include "devicecontrol_windows.h"

#if defined(Q_OS_WIN)
#include <QCoreApplication>
#include <QGuiApplication>
#include <QPixmap>
#include <QScreen>
#include <QThread>
#include <QVariantMap>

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

struct DisplayTarget {
    QString token;
    QString label;
    HMONITOR monitor = nullptr;
    QRect geometry;
};

struct MonitorInfo {
    HMONITOR monitor = nullptr;
    QString deviceName;
    QRect geometry;
    bool primary = false;
};

BOOL CALLBACK listMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM listPointer)
{
    auto &list = *reinterpret_cast<QList<MonitorInfo> *>(listPointer);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, reinterpret_cast<MONITORINFO *>(&info))) return FALSE;
    const auto &r = info.rcMonitor;
    list.append(MonitorInfo{monitor, QString::fromWCharArray(info.szDevice),
                            QRect(int(r.left), int(r.top), int(r.right - r.left), int(r.bottom - r.top)),
                            (info.dwFlags & MONITORINFOF_PRIMARY) != 0});
    return TRUE;
}

bool sameAdapter(const LUID &a, const LUID &b)
{
    return a.HighPart == b.HighPart && a.LowPart == b.LowPart;
}

QList<DisplayTarget> distinctExtendedDisplays()
{
    if (!guiThread()) return {};
    QList<MonitorInfo> monitors;
    if (!EnumDisplayMonitors(nullptr, nullptr, listMonitor, reinterpret_cast<LPARAM>(&monitors))) return {};
    QRect primaryGeometry;
    for (const auto &monitor : monitors) {
        if (!monitor.primary) continue;
        if (!primaryGeometry.isEmpty()) return {};
        primaryGeometry = monitor.geometry;
    }
    if (primaryGeometry.isEmpty()) return {};

    constexpr UINT32 maxPaths = 128;
    constexpr UINT32 maxModes = 1024;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    bool complete = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        UINT32 pathCount = 0, modeCount = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS
            || !pathCount || pathCount > maxPaths || !modeCount || modeCount > maxModes) return {};
        paths.resize(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        const auto status = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(),
                                                &modeCount, modes.data(), nullptr);
        if (status == ERROR_INSUFFICIENT_BUFFER) continue;
        if (status != ERROR_SUCCESS) return {};
        paths.resize(pathCount);
        complete = true;
        break;
    }
    if (!complete) return {};

    QList<DisplayTarget> result;
    for (const auto &path : paths) {
        const auto &source = path.sourceInfo;
        const auto &target = path.targetInfo;
        if (!(path.flags & DISPLAYCONFIG_PATH_ACTIVE) || !target.targetAvailable) continue;
        // A cloned desktop source drives more than one active target.
        int sourceUses = 0, targetUses = 0;
        for (const auto &other : paths) {
            if (!(other.flags & DISPLAYCONFIG_PATH_ACTIVE)) continue;
            if (source.id == other.sourceInfo.id && sameAdapter(source.adapterId, other.sourceInfo.adapterId))
                ++sourceUses;
            if (target.id == other.targetInfo.id && sameAdapter(target.adapterId, other.targetInfo.adapterId))
                ++targetUses;
        }
        if (sourceUses != 1 || targetUses != 1) continue;

        DISPLAYCONFIG_SOURCE_DEVICE_NAME sourceName{};
        sourceName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        sourceName.header.size = sizeof(sourceName);
        sourceName.header.adapterId = source.adapterId;
        sourceName.header.id = source.id;
        if (DisplayConfigGetDeviceInfo(&sourceName.header) != ERROR_SUCCESS) continue;
        const auto displayName = QString::fromWCharArray(sourceName.viewGdiDeviceName);
        if (displayName.isEmpty()) continue;

        const MonitorInfo *match = nullptr;
        bool ambiguous = false;
        for (const auto &monitor : monitors) {
            if (monitor.deviceName.compare(displayName, Qt::CaseInsensitive) != 0) continue;
            if (match) { ambiguous = true; break; }
            match = &monitor;
        }
        if (!match || ambiguous || match->primary || match->geometry.isEmpty()
            || primaryGeometry.intersects(match->geometry)) continue;
        bool overlapsAnother = false;
        for (const auto &other : monitors)
            overlapsAnother |= other.monitor != match->monitor && other.geometry.intersects(match->geometry);
        if (overlapsAnother) continue;

        DISPLAYCONFIG_TARGET_DEVICE_NAME targetName{};
        targetName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        targetName.header.size = sizeof(targetName);
        targetName.header.adapterId = target.adapterId;
        targetName.header.id = target.id;
        const auto named = DisplayConfigGetDeviceInfo(&targetName.header) == ERROR_SUCCESS;
        const auto friendlyName = named ? QString::fromWCharArray(targetName.monitorFriendlyDeviceName) : QString();
        const auto monitorPath = named ? QString::fromWCharArray(targetName.monitorDevicePath) : QString();
        const QString token = QStringLiteral("%1:%2:%3/%4:%5:%6/%7/%8")
                                  .arg(source.adapterId.HighPart).arg(source.adapterId.LowPart).arg(source.id)
                                  .arg(target.adapterId.HighPart).arg(target.adapterId.LowPart).arg(target.id)
                                  .arg(displayName).arg(monitorPath);
        const auto &g = match->geometry;
        auto label = QStringLiteral("%1 • %2 × %3 (%4, %5)").arg(displayName).arg(g.width()).arg(g.height()).arg(g.x()).arg(g.y());
        if (!friendlyName.isEmpty()) label.prepend(friendlyName + QStringLiteral(" • "));
        result.append(DisplayTarget{token, label, match->monitor, match->geometry});
    }
    return result;
}

QImage readExtendedFrame(const QRect &source)
{
    // Null-window DC spans the virtual desktop. Capture only the checked
    // native rectangle; do not let the driver pick an implicit primary target.
    QSize output = source.size();
    if (output.width() > 1280 || output.height() > 720) output.scale(1280, 720, Qt::KeepAspectRatio);
    if (output.isEmpty()) return {};
    const auto desktop = GetDC(nullptr);
    if (!desktop) return {};
    const auto bitmapDc = CreateCompatibleDC(desktop);
    BITMAPINFO dib{};
    dib.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    dib.bmiHeader.biWidth = output.width();
    dib.bmiHeader.biHeight = -output.height(); // top-down DIB
    dib.bmiHeader.biPlanes = 1;
    dib.bmiHeader.biBitCount = 32;
    dib.bmiHeader.biCompression = BI_RGB;
    void *pixels = nullptr;
    const auto bitmap = bitmapDc ? CreateDIBSection(bitmapDc, &dib, DIB_RGB_COLORS, &pixels, nullptr, 0) : nullptr;
    const auto previous = bitmap ? SelectObject(bitmapDc, bitmap) : nullptr;
    QImage frame;
    if (previous && previous != HGDI_ERROR && pixels) {
        SetStretchBltMode(bitmapDc, COLORONCOLOR);
        if (StretchBlt(bitmapDc, 0, 0, output.width(), output.height(), desktop,
                       source.x(), source.y(), source.width(), source.height(), SRCCOPY | CAPTUREBLT)) {
            GdiFlush();
            frame = QImage(static_cast<const uchar *>(pixels), output.width(), output.height(),
                           output.width() * 4, QImage::Format_RGB32).copy();
        }
        SelectObject(bitmapDc, previous);
    }
    if (bitmap) DeleteObject(bitmap);
    if (bitmapDc) DeleteDC(bitmapDc);
    ReleaseDC(nullptr, desktop);
    return frame;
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
    // A partial chord can leave more than one modifier pressed. Only
    // release keys/buttons whose matching DOWN was actually sent by us.
    for (UINT tail = sent; tail < size && sent > 0; ++tail) {
        auto release = events[tail];
        for (UINT prior = 0; prior < sent; ++prior) {
            const auto &down = events[prior];
            const bool keyPair = release.type == INPUT_KEYBOARD && down.type == INPUT_KEYBOARD
                && (release.ki.dwFlags & KEYEVENTF_KEYUP) && !(down.ki.dwFlags & KEYEVENTF_KEYUP)
                && release.ki.wVk == down.ki.wVk && release.ki.wScan == down.ki.wScan;
            const bool mousePair = release.type == INPUT_MOUSE && down.type == INPUT_MOUSE &&
                (((release.mi.dwFlags & MOUSEEVENTF_LEFTUP) && (down.mi.dwFlags & MOUSEEVENTF_LEFTDOWN))
                 || ((release.mi.dwFlags & MOUSEEVENTF_RIGHTUP) && (down.mi.dwFlags & MOUSEEVENTF_RIGHTDOWN))
                 || ((release.mi.dwFlags & MOUSEEVENTF_MIDDLEUP) && (down.mi.dwFlags & MOUSEEVENTF_MIDDLEDOWN)));
            if (!keyPair && !mousePair) continue;
            if (sessionLockState() == LockState::Unlocked && onDefaultInputDesktop())
                SendInput(1, &release, sizeof(INPUT));
            break;
        }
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

bool WindowsDeviceControl::submitGracefulShutdown()
{
    if (!guiThread()) return false;
    // Enable only a privilege already held by the current Windows user, on a
    // temporary thread token. No remote machine name, shell, or UAC helper.
    if (!ImpersonateSelf(SecurityImpersonation)) return false;
    HANDLE token = nullptr;
    bool accepted = false;
    if (OpenThreadToken(GetCurrentThread(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, TRUE, &token)) {
        TOKEN_PRIVILEGES privileges{};
        privileges.PrivilegeCount = 1;
        privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        if (LookupPrivilegeValueW(nullptr, L"SeShutdownPrivilege", &privileges.Privileges[0].Luid)) {
            SetLastError(ERROR_SUCCESS);
            if (AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr)
                    && GetLastError() == ERROR_SUCCESS) {
                accepted = InitiateSystemShutdownExW(nullptr, nullptr, 0,
                    FALSE, FALSE, // Never force close apps and never reboot.
                    SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_MINOR_OTHER | SHTDN_REASON_FLAG_PLANNED);
            }
        }
        CloseHandle(token);
    }
    // A failure here is not safe to ignore: the GUI thread must never keep
    // the enabled privilege for future calls.
    if (!RevertToSelf()) qFatal("Windows failed to revert Nearline's shutdown token");
    return accepted;
}

QVariantList WindowsDeviceControl::extendedDisplays()
{
    QVariantList list;
    for (const auto &target : distinctExtendedDisplays())
        list.append(QVariantMap{{QStringLiteral("label"), target.label}, {QStringLiteral("token"), target.token}});
    return list;
}

bool WindowsDeviceControl::startExtendedDisplay(const QString &displayToken)
{
    if (displayToken.isEmpty() || !start(true, false, false)) return false;
    for (const auto &target : distinctExtendedDisplays()) {
        if (target.token != displayToken) continue;
        extendedToken_ = target.token;
        extendedMonitor_ = reinterpret_cast<quintptr>(target.monitor);
        extendedGeometry_ = target.geometry;
        return true;
    }
    stop();
    return false;
}

void WindowsDeviceControl::stop()
{
    if (leftHeld_) {
        // Release only on the ordinary unlocked desktop, never through an
        // operating-system consent or lock screen.
        leftHeld_ = false;
        if (guiThread() && sessionLockState() == LockState::Unlocked && onDefaultInputDesktop()) {
            auto up = mouse(MOUSEEVENTF_LEFTUP);
            (void)dispatch(&up, 1);
        }
    }
    desktopShownByPad_ = false;
    view_ = control_ = lock_ = pointer_ = false;
    extendedToken_.clear();
    extendedMonitor_ = 0;
    extendedGeometry_ = {};
    if (const auto window = static_cast<HWND>(sessionWindow_)) {
        sessionWindow_ = nullptr;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        WTSUnRegisterSessionNotification(window);
        DestroyWindow(window);
    }
}

QImage WindowsDeviceControl::frame()
{
    if (!view_ || !checkUnlocked())
        return {};
    if (!extendedToken_.isEmpty()) {
        const auto allowed = [this] {
            for (const auto &target : distinctExtendedDisplays()) {
                if (target.token == extendedToken_ && reinterpret_cast<quintptr>(target.monitor) == extendedMonitor_
                    && target.geometry == extendedGeometry_) return true;
            }
            return false;
        };
        if (!allowed()) return {};
        const auto image = readExtendedFrame(extendedGeometry_);
        // Do not deliver a capture across a desktop-lock or topology race.
        return !image.isNull() && checkUnlocked() && allowed() ? image : QImage();
    }
    auto *screen = QGuiApplication::primaryScreen();
    if (!screen) return {};
    const auto pixmap = screen->grabWindow(0);
    if (pixmap.isNull() || !checkUnlocked()) return {};
    QImage image = pixmap.toImage();
    const QSize limit = image.width() >= image.height() ? QSize(1920, 1080) : QSize(1080, 1920);
    if (image.width() > limit.width() || image.height() > limit.height())
        image = image.scaled(limit, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

bool WindowsDeviceControl::pointerActive() { return (pointer_ || control_) && checkUnlocked(); }

bool WindowsDeviceControl::pointerMove(int dx, int dy)
{
    if (dx < -120 || dx > 120 || dy < -120 || dy > 120
            || (!dx && !dy) || !pointerActive()) return false;
    auto event = mouse(MOUSEEVENTF_MOVE, 0, dx, dy);
    return dispatch(&event, 1);
}

bool WindowsDeviceControl::pointerClick(bool right)
{
    if (!pointerActive() || leftHeld_) return false;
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

bool WindowsDeviceControl::pointerButton(bool down)
{
    if (!pointerActive()) return false;
    if (leftHeld_ == down) return true;
    auto event = mouse(down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP);
    if (!dispatch(&event, 1)) return false;
    leftHeld_ = down;
    return true;
}

bool WindowsDeviceControl::pointerGesture(int action)
{
    if (action < 0 || action > 3 || !pointerActive() || leftHeld_) return false;
    if (action < 2) {
        const bool show = action == 0;
        if (desktopShownByPad_ == show) return true;
        INPUT events[]{keyboard(VK_LWIN, 0, 0), keyboard('D', 0, 0),
                       keyboard('D', 0, KEYEVENTF_KEYUP), keyboard(VK_LWIN, 0, KEYEVENTF_KEYUP)};
        if (!dispatch(events, 4)) return false;
        desktopShownByPad_ = show;
        return true;
    }
    const WORD direction = action == 2 ? VK_LEFT : VK_RIGHT;
    INPUT events[]{keyboard(VK_LWIN, 0, 0), keyboard(VK_LCONTROL, 0, 0),
                   keyboard(direction, 0, KEYEVENTF_EXTENDEDKEY),
                   keyboard(direction, 0, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP),
                   keyboard(VK_LCONTROL, 0, KEYEVENTF_KEYUP), keyboard(VK_LWIN, 0, KEYEVENTF_KEYUP)};
    return dispatch(events, 6);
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

bool WindowsDeviceControl::pointerEditingKey(Key value)
{
    if ((value != Key::Backspace && value != Key::Enter) || !pointerActive())
        return false;
    const WORD vk = value == Key::Backspace ? VK_BACK : VK_RETURN;
    INPUT events[]{keyboard(vk, 0, 0), keyboard(vk, 0, KEYEVENTF_KEYUP)};
    return dispatch(events, 2);
}

bool WindowsDeviceControl::text(const QString &value)
{
    if (value.isEmpty() || value.size() > 128 || !pointerActive())
        return false;
    std::vector<INPUT> events;
    events.reserve(static_cast<std::size_t>(value.size() * 2));
    for (qsizetype i = 0; i < value.size(); ++i) {
        const QChar ch = value.at(i);
        if (ch == u'\n') {
            events.push_back(keyboard(VK_RETURN, 0, 0));
            events.push_back(keyboard(VK_RETURN, 0, KEYEVENTF_KEYUP));
            continue;
        }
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
bool WindowsDeviceControl::pointerButton(bool) { return false; }
bool WindowsDeviceControl::pointerGesture(int) { return false; }
void WindowsDeviceControl::stop() {}
bool WindowsDeviceControl::checkUnlocked() { return false; }
QVariantList WindowsDeviceControl::extendedDisplays() { return {}; }
bool WindowsDeviceControl::submitGracefulShutdown() { return false; }
bool WindowsDeviceControl::startExtendedDisplay(const QString &) { return false; }
QImage WindowsDeviceControl::frame() { return {}; }
bool WindowsDeviceControl::move(double, double) { return false; }
bool WindowsDeviceControl::click(double, double, Button) { return false; }
bool WindowsDeviceControl::scroll(double, double, int) { return false; }
bool WindowsDeviceControl::key(Key) { return false; }
bool WindowsDeviceControl::pointerEditingKey(Key) { return false; }
bool WindowsDeviceControl::text(const QString &) { return false; }
bool WindowsDeviceControl::lock() { return false; }
} // namespace NearlineDeviceSession

#endif
