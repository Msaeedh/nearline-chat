#pragma once

#include <QHostAddress>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QRegularExpression>
#include <QUdpSocket>
#include "privatehost.h"

namespace NearlineWake {
struct Endpoint {
    QHostAddress host;
    int prefix = 0;
    QByteArray mac;

    bool valid() const {
        return PrivateHost::allowed(host) && !PrivateHost::vpn(host)
            && prefix >= 8 && prefix <= 30 && mac.size() == 6 && (quint8(mac[0]) & 1) == 0
            && mac != QByteArray(6, '\0');
    }
    static Endpoint fromJson(const QJsonObject &obj) {
        const auto text = obj.value("mac").toString();
        static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{12}$"));
        return {QHostAddress(obj.value("host").toString()), obj.value("prefix").toInt(),
                hex.match(text).hasMatch() ? QByteArray::fromHex(text.toLatin1()) : QByteArray{}};
    }
    QJsonObject toJson() const {
        return {{"host", host.toString()}, {"prefix", prefix}, {"mac", QString::fromLatin1(mac.toHex())}};
    }
};

inline bool eligible(const QNetworkInterface &iface) {
    const auto flags = iface.flags();
    return flags.testFlag(QNetworkInterface::IsUp) && flags.testFlag(QNetworkInterface::IsRunning)
        && flags.testFlag(QNetworkInterface::CanBroadcast) && !flags.testFlag(QNetworkInterface::IsLoopBack)
        && !flags.testFlag(QNetworkInterface::IsPointToPoint);
}

inline Endpoint offer(const QHostAddress &local) {
    // Use only the adapter carrying the authenticated TCP connection, never
    // broadcast adapter details into Nearby presence.
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        if (!eligible(iface) || iface.type() != QNetworkInterface::Ethernet) continue;
        auto hex = iface.hardwareAddress().remove(':').remove('-').toLower();
        for (const auto &entry : iface.addressEntries()) {
            if (entry.ip() != local) continue;
            const auto result = Endpoint::fromJson({{"host", local.toString()},
                {"prefix", entry.prefixLength()}, {"mac", hex}});
            if (result.valid()) return result;
        }
    }
    return {};
}

inline bool send(const Endpoint &target) {
    if (!target.valid()) return false;
    QByteArray packet(6, char(0xff));
    for (int i = 0; i < 16; ++i) packet.append(target.mac);
    for (const auto &iface : QNetworkInterface::allInterfaces()) {
        if (!eligible(iface) || (iface.type() != QNetworkInterface::Ethernet
            && iface.type() != QNetworkInterface::Wifi)) continue;
        for (const auto &entry : iface.addressEntries()) {
            if (entry.prefixLength() != target.prefix || !PrivateHost::allowed(entry.ip())
                || PrivateHost::vpn(entry.ip()) || entry.ip() == target.host
                || !target.host.isInSubnet(entry.ip(), target.prefix)) continue;
            const auto broadcast = entry.broadcast();
            if (broadcast.isNull() || broadcast == QHostAddress::Broadcast || broadcast == target.host
                || !PrivateHost::allowed(broadcast) || PrivateHost::vpn(broadcast)) continue;
            QUdpSocket socket;
            if (socket.bind(entry.ip(), 0)
                && socket.writeDatagram(packet, broadcast, 9) == packet.size()) return true;
        }
    }
    return false;
}
}
