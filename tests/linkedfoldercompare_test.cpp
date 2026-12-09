#include "linkedfoldercompare.h"

#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

namespace F = NearlineFolderCompare;

#define REQUIRE(test) do { if (!(test)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test); return 1; } } while (false)

int main()
{
    QTemporaryDir root;
    REQUIRE(root.isValid());
    QDir dir(root.path());
    auto create = [&](const QString &name, const QByteArray &bytes) {
        QFile file(dir.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
    };
    REQUIRE(create("equal", "ab") && create("changed", "xyz") && create("localonly", "x"));
    REQUIRE(create("type", "x") && dir.mkdir("bothdirs"));
    const auto here = F::readLocal(root.path());
    REQUIRE(here.available && !here.partial && here.entries.size() == 5);
    REQUIRE(!F::readLocal(dir.filePath("missing")).available);
    F::Listing peer;
    peer.available = true;
    peer.add("equal", {false, 2});
    peer.add("changed", {false, 2});
    peer.add("type", {true, -1});
    peer.add("bothdirs", {true, -1});
    peer.add("remoteonly", {false, -1});
    const auto rows = F::compare(here, peer);
    REQUIRE(rows.size() == 6);
    auto statuses = [](const QVariantList &result) {
        QMap<QString, QString> map;
        for (const auto &item : result) {
            const auto row = item.toMap();
            map.insert(row.value("name").toString(), row.value("status").toString());
        }
        return map;
    };
    const auto full = statuses(rows);
    REQUIRE(full.value("equal") == "sameSize");
    REQUIRE(full.value("changed") == "differentSize");
    REQUIRE(full.value("type") == "differentType");
    REQUIRE(full.value("bothdirs") == "bothFolders");
    REQUIRE(full.value("localonly") == "onlyLocal");
    REQUIRE(full.value("remoteonly") == "onlyRemote");
    peer.add("equal", {false, 2});
    peer.add("changed", {false, -1});
    peer.add("changed", {false, -1}); // cannot revive a duplicate by listing it again
    REQUIRE(peer.partial && !peer.entries.contains("equal") && !peer.entries.contains("changed"));
    const auto partial = statuses(F::compare(here, peer));
    REQUIRE(partial.value("localonly") == "notListedRemote");
    REQUIRE(partial.value("equal") == "notListedRemote");

    auto unknown = F::fromRows({QVariantMap{{"name", "equal"}, {"directory", false}, {"size", -1}}}, false);
    REQUIRE(statuses(F::compare(here, unknown)).value("equal") == "unknownSize");
    F::Listing unavailable;
    REQUIRE(F::compare(here, unavailable).isEmpty());

    for (int i = 0; i < F::EntryLimit; ++i) REQUIRE(create(QString::number(i), "x"));
    const auto limited = F::readLocal(root.path());
    REQUIRE(limited.available && limited.partial && limited.entries.size() == F::EntryLimit);
    return 0;
}
