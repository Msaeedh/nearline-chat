#pragma once

#include "messageviewflags.h"

#include <QVariantList>
#include <QVariantMap>

namespace ConversationOverview {
inline QVariantMap summary(const QVariantList &rows) {
    QVariantMap latest;
    int unread = 0;
    for (const auto &entry : rows) {
        const auto row = entry.toMap();
        if (MessageViewFlags::hidden(row)) continue;
        latest = row;
        if (row.value("homeUnread").toBool()) ++unread;
    }
    if (latest.isEmpty()) return {};
    const auto kind = latest.value("kind").toString();
    return {{"lastActivity", latest.value("receivedAt").toLongLong()},
        {"lastKind", kind},
        {"lastText", latest.value("text").toString().left(160)},
        {"unread", unread}};
}
}
