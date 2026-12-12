#include "linkedstorage_windows.h"
#include "linkedstoragehost.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QTemporaryDir>
#include <algorithm>
#include <array>
#include <iterator>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#define CHECK(x) do { if (!(x)) { qCritical("Windows storage line %d: %s", __LINE__, #x); return 1; } } while (false)

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    using nearline::WindowsLinkedStorage;
    QTemporaryDir fixture;
    CHECK(fixture.isValid());
    CHECK(QDir(fixture.path()).mkdir("inner"));
    QFile sample(QDir(fixture.path()).filePath("inner/readme.txt"));
    CHECK(sample.open(QIODevice::WriteOnly) && sample.write("hello") == 5);
    sample.close();

    // Test only the owned temporary folder on a normal local Windows drive.
    // CI machines running elevated must not cause Nearline to share their drives.
    const auto drives = WindowsLinkedStorage::localVolumes();
    if (drives.empty()) {
        qInfo("Skipped: no supported drive under a normal Windows user token.");
        return 77;
    }
    const auto nativePath = QDir::toNativeSeparators(fixture.path()).toStdWString();
    wchar_t expanded[32768]{};
    const auto length = GetLongPathNameW(nativePath.c_str(), expanded, DWORD(std::size(expanded)));
    CHECK(length > 3 && length < std::size(expanded));
    const auto absolute = QString::fromWCharArray(expanded, qsizetype(length));
    const auto drive = absolute.at(0).toUpper().toLatin1();
    if (std::find(drives.begin(), drives.end(), drive) == drives.end()) {
        qInfo("Skipped: the temporary directory is not on an eligible local drive.");
        return 77;
    }
    const auto leaf = QDir::fromNativeSeparators(absolute.mid(3)).toUtf8().toStdString();

    LinkedStorageHost host;
    CHECK(!host.command({{"action", "list"}}).value("ok").toBool());
    CHECK(host.begin());
    const auto root = host.command({{"action", "list"}});
    CHECK(root.value("ok").toBool() && root.value("volumes").toBool() && !root.value("back").toBool());
    CHECK(!root.value("rows").toArray().isEmpty());
    CHECK(!host.command({{"action", "enter"}, {"name", ".."}}).value("ok").toBool());
    CHECK(!host.command({{"action", "mkdir"}, {"name", "NeverCreatesAtVolumeList"}}).value("ok").toBool());
    const auto volumeName = QStringLiteral("Drive ") + QChar::fromLatin1(drive);
    const auto driveContents = host.command({{"action", "enter"}, {"name", volumeName}});
    if (!driveContents.value("ok").toBool()) {
        qCritical("Drive-list entry failed: %s", qPrintable(driveContents.value("error").toString()));
        return 2;
    }
    CHECK(driveContents.value("rows").isArray() && driveContents.value("back").toBool()
        && !driveContents.value("volumes").toBool());
    CHECK(host.command({{"action", "list"}}).value("ok").toBool());
    CHECK(host.command({{"action", "back"}}).value("volumes").toBool());
    CHECK(host.command({{"action", "enter"}, {"name", volumeName}}).value("ok").toBool());
    host.stop();
    CHECK(!host.command({{"action", "list"}}).value("ok").toBool());

    WindowsLinkedStorage storage;
    CHECK(!storage.startVolume('!'));
    CHECK(storage.browseError() == WindowsLinkedStorage::BrowseError::Unavailable);
    CHECK(storage.startVolume(drive));
    std::vector<WindowsLinkedStorage::Entry> rows;
    CHECK(storage.list(leaf, rows));
    CHECK(rows.size() == 1 && rows.front().name == "inner" && rows.front().directory);
    std::vector<unsigned char> data;
    CHECK(!storage.list(leaf + "/..", rows));
    CHECK(!storage.list("System Volume Information", rows));
    CHECK(!storage.list("//ignored", rows));
    CHECK(!storage.read(leaf + "/inner/readme.txt:stream", 0, 5, data));
    CHECK(storage.read(leaf + "/inner/readme.txt", 0, 5, data));
    CHECK(std::string(data.begin(), data.end()) == "hello");
    CHECK(storage.makeDirectory(leaf + "/empty"));
    const std::array<unsigned char, 5> payload{'w', 'o', 'r', 'l', 'd'};
    CHECK(storage.beginWrite(leaf + "/inner/new.txt", payload.size()));
    CHECK(storage.append(payload.data(), payload.size()));
    CHECK(storage.finishWrite());
    CHECK(storage.read(leaf + "/inner/new.txt", 0, payload.size(), data));
    CHECK(std::string(data.begin(), data.end()) == "world");
    CHECK(storage.beginWrite(leaf + "/inner/readme.txt", payload.size()));
    CHECK(storage.append(payload.data(), payload.size()));
    CHECK(!storage.finishWrite());
    CHECK(storage.read(leaf + "/inner/readme.txt", 0, payload.size(), data));
    CHECK(std::string(data.begin(), data.end()) == "hello");
    using Rename = WindowsLinkedStorage::RenameResult;
    CHECK(storage.renameInFolder(leaf + "/inner/new.txt", leaf + "/inner/readme.txt", false) == Rename::Exists);
    CHECK(storage.read(leaf + "/inner/readme.txt", 0, payload.size(), data));
    CHECK(std::string(data.begin(), data.end()) == "hello");
    CHECK(storage.renameInFolder(leaf + "/inner/new.txt", leaf + "/empty/cross.txt", false) == Rename::Failed);
    CHECK(storage.renameInFolder(leaf + "/inner/new.txt", leaf + "/inner/renamed.txt", false) == Rename::Renamed);
    CHECK(storage.read(leaf + "/inner/renamed.txt", 0, payload.size(), data));
    CHECK(std::string(data.begin(), data.end()) == "world");
    CHECK(storage.renameInFolder(leaf + "/empty", leaf + "/renamed-folder", true) == Rename::Renamed);
    CHECK(storage.makeDirectory(leaf + "/empty"));
    CHECK(storage.remove(leaf + "/inner/renamed.txt", false));
    CHECK(storage.remove(leaf + "/renamed-folder", true));
    CHECK(storage.remove(leaf + "/empty", true));
    CHECK(!storage.remove(leaf + "/inner", true)); // no recursive delete
    CHECK(storage.beginWrite(leaf + "/inner/partial.txt", payload.size()));
    CHECK(storage.append(payload.data(), 1));
    storage.stop();
    CHECK(!QFileInfo::exists(QDir(fixture.path()).filePath("inner/partial.txt")));
    CHECK(!storage.list(leaf, rows));

    // Exercise both directions beyond the old 64 MiB cap with bounded chunks.
    CHECK(storage.startVolume(drive));
    const auto bigPath = leaf + "/inner/large.bin";
    constexpr std::uint64_t mib = 1024 * 1024;
    constexpr std::uint64_t total = 101 * mib + 3;
    const std::vector<unsigned char> block(WindowsLinkedStorage::ChunkLimit, 0x5a);
    CHECK(storage.beginWrite(bigPath, total));
    for (std::uint64_t offset = 0; offset < total;) {
        const auto bytes = std::size_t(std::min<std::uint64_t>(block.size(), total - offset));
        CHECK(storage.append(block.data(), bytes));
        offset += bytes;
    }
    CHECK(storage.finishWrite());
    for (std::uint64_t offset = 0; offset < total;) {
        const auto bytes = std::size_t(std::min<std::uint64_t>(block.size(), total - offset));
        CHECK(storage.read(bigPath, offset, bytes, data));
        CHECK(data.size() == bytes && std::equal(data.begin(), data.end(), block.begin()));
        offset += bytes;
    }
    CHECK(storage.read(bigPath, total, 1, data) && data.empty());
    CHECK(storage.remove(bigPath, false));
    // Declaring a size does not preallocate it; verify the old 8 GiB rejection is gone.
    CHECK(storage.beginWrite(leaf + "/inner/large-pending.bin", 9 * 1024 * mib));
    CHECK(storage.append(block.data(), block.size()));
    storage.stop();
    CHECK(!QFileInfo::exists(QDir(fixture.path()).filePath("inner/large-pending.bin")));
    return 0;
}
