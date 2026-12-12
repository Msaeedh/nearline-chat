#pragma once

#include <QCryptographicHash>
#include <QSettings>
#include "../release-dev/device_session_policy.h"

namespace NearlineDeviceAccess {

using Policy = NearlineDeviceSession::Policy;
constexpr quint32 Permissions = Policy::All & ~quint32(Policy::WakeSetup);

inline QString key(const QByteArray &self, const QByteArray &peer, const QString &id)
{
    if (self.size() != 32 || peer.size() != 32 || self == peer || id.isEmpty()) return {};
    return QStringLiteral("trustedDeviceAccess/v1/") + QString::fromLatin1(
        QCryptographicHash::hash(self + peer + id.toUtf8(), QCryptographicHash::Sha256).toHex());
}

inline int configured(QSettings &settings, const QString &key)
{
    if (key.isEmpty() || !settings.contains(key)) return -1;
    bool ok = false;
    const auto value = settings.value(key).toUInt(&ok);
    return ok && !(value & ~Permissions) ? int(value) : -1;
}

inline bool allowed(int configured, quint32 requested)
{
    // Clipboard is an optional dependency of screen control. Disabling it
    // must not prevent a separately authorized screen + input session.
    const auto required = requested == Policy::Clipboard ? requested
        : requested & ~quint32(Policy::Clipboard);
    return configured >= 0 && !(requested & ~Permissions) && Policy::validCapabilities(requested)
        && (quint32(configured) & required) == required;
}

} // namespace NearlineDeviceAccess
