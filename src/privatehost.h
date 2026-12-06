#pragma once

#include <QHostAddress>
#include <QUrl>

namespace PrivateHost {
inline constexpr quint16 port = 54759;
inline constexpr quint16 lastPort = 54765;
inline constexpr bool allowedPort(int value) { return value >= port && value <= lastPort; }

// Numeric IPv4 only; locally hosted rooms never use DNS or public routes.
inline bool vpn(const QHostAddress &address) {
    bool ipv4 = false;
    const auto ip = address.toIPv4Address(&ipv4);
    return ipv4 && (ip & 0xffc00000u) == 0x64400000u;
}
inline bool allowed(const QHostAddress &address) {
    bool ipv4 = false;
    const auto ip = address.toIPv4Address(&ipv4);
    return ipv4 && ((ip & 0xff000000u) == 0x0a000000u
        || (ip & 0xfff00000u) == 0xac100000u || (ip & 0xffff0000u) == 0xc0a80000u
        || vpn(address));
}
inline bool localEndpoint(const QUrl &url, bool allowTestLoopback = false) {
    const QHostAddress host(url.host());
    return allowedPort(url.port()) && !url.authority(QUrl::FullyEncoded).contains(QLatin1Char('@'))
        && (allowed(host) || (allowTestLoopback && host.isLoopback()));
}
inline bool address(const QUrl &url, bool allowTestLoopback = false) {
    return url.scheme() == QStringLiteral("https") && localEndpoint(url, allowTestLoopback);
}
inline bool legacyAddress(const QUrl &url) {
    return url.scheme() == QStringLiteral("http") && localEndpoint(url);
}
}
