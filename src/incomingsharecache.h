#pragma once

#include <QFileInfo>
#include <QDir>
#include <QRegularExpression>

namespace NearlineIncomingShareCache {
// Java places each item in its own UUID directory. Accept exactly this layout,
// without accepting symlink escapes, traversal, or arbitrary app-cache files.
inline bool contains(const QString &canonicalRoot, const QFileInfo &file) {
    if (canonicalRoot.isEmpty() || !file.isAbsolute() || !file.isFile() || file.isSymLink())
        return false;
    const QFileInfo holder(file.absolutePath());
    static const QRegularExpression uuid(QStringLiteral(
        "\\A[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\\z"));
    return holder.isDir() && !holder.isSymLink() && uuid.match(holder.fileName()).hasMatch()
        && holder.canonicalFilePath() == QDir(canonicalRoot).filePath(holder.fileName())
        && file.canonicalFilePath() == QDir(holder.canonicalFilePath()).filePath(file.fileName());
}
}
