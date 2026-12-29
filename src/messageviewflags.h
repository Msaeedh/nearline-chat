#pragma once

#include <algorithm>
#include <QVariantList>
#include <QVariantMap>

namespace MessageViewFlags {
inline bool hidden(const QVariantMap &row) {
    return row.value("hiddenLocal").toBool() || row.value("messageDeleted").toBool();
}
inline QVariantList visible(const QVariantList &rows) {
    auto result = rows;
    result.removeIf([](const QVariant &entry) { return hidden(entry.toMap()); });
    return result;
}
inline void hide(QVariantMap &row) {
    row["hiddenLocal"] = true;
    row.remove("pinnedLocal");
    row.remove("homeUnread");
}
inline void tombstone(QVariantMap &row) {
    row["messageDeleted"] = true;
    for (const auto *key : {"pinnedLocal", "homeUnread", "text", "replyTo", "_linkedReplyTo", "_linkedReplyTargetKey", "_linkedReplyTargetEvidence", "_linkedReplyKnown", "name", "data",
                           "archivePath", "localCopy", "canCancel", "myReaction", "peerReaction"})
        row.remove(QString::fromLatin1(key));
    // ChatHistory will remove app-managed archive copies, not exported paths.
    row["fileRemoved"] = true;
}
}
