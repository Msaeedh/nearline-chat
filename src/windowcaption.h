#pragma once

#include <QColor>
#include <cmath>

namespace NearlineCaption {

struct Colors { QColor surface, ink, border; bool dark; };

inline QColor mix(const QColor &from, const QColor &to, double amount) {
    return QColor::fromRgbF(from.redF() + (to.redF() - from.redF()) * amount,
        from.greenF() + (to.greenF() - from.greenF()) * amount,
        from.blueF() + (to.blueF() - from.blueF()) * amount);
}

inline double luminance(const QColor &color) {
    const auto linear = [](double s) {
        return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
    };
    return linear(color.redF()) * 0.2126 + linear(color.greenF()) * 0.7152
        + linear(color.blueF()) * 0.0722;
}

inline double contrast(const QColor &a, const QColor &b) {
    const auto left = luminance(a) + 0.05, right = luminance(b) + 0.05;
    return left > right ? left / right : right / left;
}

inline Colors fromTheme(const QColor &sidebar, const QColor &ink, const QColor &accent,
                       const QColor &divider, bool active) {
    const auto surface = mix(sidebar, accent, active ? 0.065 : 0.02);
    const QColor black(Qt::black), white(Qt::white);
    const bool dark = contrast(white, surface) >= contrast(black, surface);
    const auto readable = ink.isValid() && contrast(ink, surface) >= 4.5 ? ink : dark ? white : black;
    return {surface, readable, active ? mix(divider, accent, 0.28) : divider, dark};
}
} // namespace NearlineCaption
