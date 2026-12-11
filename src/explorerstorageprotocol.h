#pragma once

#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <utility>

namespace nearline::explorer {
constexpr int MaxDepth = 24;
constexpr int ListingReplyLimit = 40 * 1024;
constexpr int ReadSize = 20 * 1024;
constexpr qint64 MaxOffset = 1ll << 42;
constexpr int MaxPageOffset = 100000;

inline bool validPart(const QString &part) {
    static const QRegularExpression blocked(QStringLiteral(R"([/\\:<>|?*"\x00-\x1f\x7f-\x9f])"));
    return !part.isEmpty() && part.size() <= 180 && part == part.trimmed()
        && !part.endsWith(u'.') && !part.contains(blocked);
}

struct Request {
    enum class Kind { Invalid, Stat, List, Read };
    Kind kind = Kind::Invalid;
    QString path;
    qint64 offset = 0;
    int count = 0;
};

inline Request decode(const QJsonObject &request) {
    Request value;
    const auto action = request.value("action").toString();
    if (action == "explorer-stat") value.kind = Request::Kind::Stat;
    else if (action == "explorer-list") value.kind = Request::Kind::List;
    else if (action == "explorer-read") value.kind = Request::Kind::Read;
    else return {};
    if (!request.value("path").isString()) return {};
    value.path = request.value("path").toString();
    if (value.path.size() > 4096) return {};
    if (!value.path.isEmpty()) {
        auto parts = value.path.split(u'/');
        if (parts.size() > MaxDepth) return {};
        for (const auto &part : std::as_const(parts)) if (!validPart(part)) return {};
    }
    const auto expected = value.kind == Request::Kind::Stat ? 2 : value.kind == Request::Kind::List ? 3 : 4;
    if (request.size() != expected) return {};
    if (value.kind != Request::Kind::Stat) {
        value.offset = request.value("offset").toInteger(-1);
        if (value.offset < 0 || value.offset > (value.kind == Request::Kind::Read ? MaxOffset : MaxPageOffset))
            return {};
    }
    if (value.kind == Request::Kind::Read) {
        const auto count = request.value("count").toInteger(-1);
        if (value.path.isEmpty() || count < 1 || count > ReadSize) return {};
        value.count = int(count);
    }
    return value;
}
}
