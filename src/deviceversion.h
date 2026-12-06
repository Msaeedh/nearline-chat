#pragma once

#include <QJsonValue>
#include <QRegularExpression>

namespace DeviceVersion {
inline QString validated(const QJsonValue &value) {
    const auto version = value.toString();
    if (version.size() > 41) return {};
    static const QRegularExpression allowed(QStringLiteral(R"(\A[0-9]{1,5}\.[0-9]{1,5}\.[0-9]{1,5}(?:[-+][A-Za-z0-9.-]{1,23})?\z)"));
    return allowed.match(version).hasMatch() ? version : QString{};
}
}
