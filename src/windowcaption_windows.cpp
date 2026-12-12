#include "windowcaption_windows.h"
#include "windowcaption.h"

#include <QEvent>
#include <QGuiApplication>
#include <QQmlProperty>
#include <QStyleHints>
#include <QTimer>
#include <QVariant>
#include <QWindow>

#include <qt_windows.h>
#include <dwmapi.h>

namespace {
// Documented Windows 11 attributes. Explicit numbers also compile against
// older Windows SDKs; unsupported runtimes keep their system caption.
constexpr auto immersiveDark = static_cast<DWMWINDOWATTRIBUTE>(20);
constexpr auto borderAttribute = static_cast<DWMWINDOWATTRIBUTE>(34);
constexpr auto captionAttribute = static_cast<DWMWINDOWATTRIBUTE>(35);
constexpr auto textAttribute = static_cast<DWMWINDOWATTRIBUTE>(36);
constexpr COLORREF systemDefault = 0xffffffffu;
COLORREF colorRef(const QColor &color) {
    return RGB(color.red(), color.green(), color.blue());
}
}

NearlineWindowsCaption::NearlineWindowsCaption(QWindow *window) : QObject(window), window_(window) {
    for (const auto *name : {"sidebar", "ink", "accent", "divider"})
        QQmlProperty(window, QString::fromLatin1(name)).connectNotifySignal(this, SLOT(scheduleRefresh()));
    connect(window, &QWindow::activeChanged, this, &NearlineWindowsCaption::scheduleRefresh);
    connect(window, &QWindow::visibleChanged, this, &NearlineWindowsCaption::scheduleRefresh);
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, &NearlineWindowsCaption::scheduleRefresh);
    qGuiApp->installEventFilter(this);
    scheduleRefresh();
}

bool NearlineWindowsCaption::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::ThemeChange
        || (watched == window_.data() && (event->type() == QEvent::PlatformSurface || event->type() == QEvent::WinIdChange)))
        scheduleRefresh();
    return false;
}

void NearlineWindowsCaption::scheduleRefresh() {
    if (queued_) return;
    queued_ = true;
    QTimer::singleShot(0, this, [this] {
        queued_ = false;
        refresh();
    });
}

void NearlineWindowsCaption::refresh() {
    if (!window_ || !window_->handle() || !window_->isVisible()) return;
    const auto handle = reinterpret_cast<HWND>(window_->winId());
    if (!handle) return;
    const auto setColor = [&](DWMWINDOWATTRIBUTE attribute, COLORREF value) {
        return DwmSetWindowAttribute(handle, attribute, &value, sizeof(value));
    };
    const auto reset = [&] {
        setColor(captionAttribute, systemDefault);
        setColor(textAttribute, systemDefault);
        setColor(borderAttribute, systemDefault);
    };
    HIGHCONTRASTW highContrast{};
    highContrast.cbSize = sizeof(highContrast);
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(highContrast), &highContrast, 0)
        || (highContrast.dwFlags & HCF_HIGHCONTRASTON)) {
        reset();
        const BOOL allowSystemDark = TRUE;
        DwmSetWindowAttribute(handle, immersiveDark, &allowSystemDark, sizeof(allowSystemDark));
        return;
    }
    const auto sidebar = window_->property("sidebar").value<QColor>();
    const auto ink = window_->property("ink").value<QColor>();
    const auto accent = window_->property("accent").value<QColor>();
    const auto divider = window_->property("divider").value<QColor>();
    if (!sidebar.isValid() || !accent.isValid() || !divider.isValid()) { reset(); return; }
    const auto colors = NearlineCaption::fromTheme(sidebar, ink, accent, divider, window_->isActive());
    if (FAILED(setColor(captionAttribute, colorRef(colors.surface)))
        || FAILED(setColor(textAttribute, colorRef(colors.ink)))) {
        reset();
        return;
    }
    const BOOL useDark = colors.dark ? TRUE : FALSE;
    DwmSetWindowAttribute(handle, immersiveDark, &useDark, sizeof(useDark));
    setColor(borderAttribute, colorRef(colors.border));
}
