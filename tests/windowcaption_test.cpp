#include "windowcaption.h"
#include <cstdio>

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "Caption palette line %d\n", __LINE__); return 1; } } while (false)

int main() {
    using namespace NearlineCaption;
    const QColor light("#fbfaf5"), dark("#18221e"), green("#a8e7c1");
    const auto day = fromTheme(light, QColor("#1d2b24"), QColor("#206443"), QColor("#d7dcd3"), true);
    const auto night = fromTheme(dark, QColor("#f0f3e9"), green, QColor("#36453d"), true);
    const auto inactive = fromTheme(dark, QColor("#f0f3e9"), green, QColor("#36453d"), false);
    CHECK(!day.dark && night.dark && night.surface != inactive.surface);
    CHECK(night.border != inactive.border && inactive.border == QColor("#36453d"));
    for (const auto &theme : {day, night, inactive}) CHECK(contrast(theme.surface, theme.ink) >= 4.5);
    for (const auto &value : {light, dark, QColor("#777777"), QColor("#000000")}) {
        const auto fallback = fromTheme(value, value, value, value, true);
        CHECK(contrast(fallback.surface, fallback.ink) >= 4.5);
    }
    return 0;
}
