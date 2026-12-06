#pragma once

#include <QVariantList>
#include <QVariantMap>

namespace ConversationOverview {
inline QVariantMap summary(const QVariantList &rows) {
    if (rows.isEmpty()) return {};
    const auto latest = rows.constLast().toMap();
    int unread = 0;
    for (const auto &entry : rows) {
        const auto row = entry.toMap();
        if (row.value("homeUnread").toBool()) ++unread;
    }
    const auto kind = latest.value("kind").toString();
    return {{"lastActivity", latest.value("receivedAt").toLongLong()},
        {"lastKind", kind},
        {"lastText", latest.value("text").toString().left(160)},
        {"unread", unread}};
}
}
