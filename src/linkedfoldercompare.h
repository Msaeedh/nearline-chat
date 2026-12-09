#pragma once

#include <QDirIterator>
#include <QFileInfo>
#include <QMap>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>

namespace NearlineFolderCompare {

inline constexpr int EntryLimit = 120;

struct Entry {
    bool directory = false;
    qint64 size = -1;
};

struct Listing {
    QMap<QString, Entry> entries;
    QSet<QString> ambiguous;
    bool partial = false;
    bool available = false;

    void add(const QString &name, Entry entry)
    {
        if (name.isEmpty() || name.size() > 256 || name == "." || name == ".."
            || name.contains(u'/') || name.contains(u'\\') || name.contains(u'\0')) {
            partial = true;
            return;
        }
        if (ambiguous.contains(name)) return;
        if (entries.remove(name)) {
            ambiguous.insert(name);
            partial = true;
            return;
        }
        if (entries.size() >= EntryLimit) {
            partial = true;
            return;
        }
        entries.insert(name, entry);
    }
};

inline Listing fromRows(const QVariantList &rows, bool partial)
{
    Listing result;
    result.available = true;
    result.partial = partial;
    if (rows.size() > EntryLimit) { result.available = false; return result; }
    for (const auto &item : rows) {
        const auto row = item.toMap();
        if (row.value("name").metaType() != QMetaType::fromType<QString>()
            || row.value("directory").metaType() != QMetaType::fromType<bool>()) {
            result.partial = true;
            continue;
        }
        bool known = false;
        const auto size = row.value("size").toLongLong(&known);
        result.add(row.value("name").toString(),
                   {row.value("directory").toBool(), known && size >= 0 ? size : -1});
    }
    return result;
}

inline Listing readLocal(const QString &path)
{
    Listing result;
    const QFileInfo root(path);
    if (path.isEmpty() || !root.isDir() || !root.isReadable() || root.isSymLink() || root.isJunction())
        return result;
    result.available = true;
    QDirIterator entries(path, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    int scanned = 0;
    while (entries.hasNext()) {
        entries.next();
        if (++scanned > EntryLimit) { result.partial = true; break; }
        const QFileInfo info = entries.fileInfo();
        if (info.isSymLink() || info.isJunction() || (!info.isFile() && !info.isDir())) {
            result.partial = true;
            continue;
        }
        result.add(info.fileName(), {info.isDir(), info.isFile() ? info.size() : -1});
    }
    return result;
}

inline QVariantList compare(const Listing &local, const Listing &remote)
{
    QVariantList result;
    if (!local.available || !remote.available) return result;
    QMap<QString, bool> names;
    for (const auto &name : local.entries.keys()) names.insert(name, true);
    for (const auto &name : remote.entries.keys()) names.insert(name, true);
    for (const auto &name : names.keys()) {
        const auto left = local.entries.constFind(name);
        const auto right = remote.entries.constFind(name);
        const auto hasLeft = left != local.entries.cend();
        const auto hasRight = right != remote.entries.cend();
        QString status;
        if (!hasRight) status = remote.partial ? "notListedRemote" : "onlyLocal";
        else if (!hasLeft) status = local.partial ? "notListedLocal" : "onlyRemote";
        else if (left->directory != right->directory) status = "differentType";
        else if (left->directory) status = "bothFolders";
        else if (left->size < 0 || right->size < 0) status = "unknownSize";
        else if (left->size != right->size) status = "differentSize";
        else status = "sameSize";
        result.append(QVariantMap{{"name", name}, {"status", status},
            {"localBytes", hasLeft && !left->directory ? left->size : -1},
            {"remoteBytes", hasRight && !right->directory ? right->size : -1}});
    }
    return result;
}

} // namespace NearlineFolderCompare
