#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nearline {

// One instance per approved, authenticated LAN session. The host chooses only
// roots returned by localVolumes(); callers pass a drive letter, never a path.
// All access uses the normal unelevated process token and rejects reparse
// points, hard-linked files, protected items, and network/alias volumes.
class WindowsLinkedStorage {
public:
    struct Entry { std::string name; bool directory; std::uint64_t size; };
    static constexpr std::size_t ChunkLimit = 1024 * 1024;
    static constexpr std::size_t ListingLimit = 4096;

    WindowsLinkedStorage();
    ~WindowsLinkedStorage();
    static std::vector<char> localVolumes();
    enum class BrowseError { None, Unavailable, Denied, Identity, Enumeration };
    bool startVolume(char letter);
    BrowseError browseError() const;
    void stop();
    bool list(const std::string &relativeDirectory, std::vector<Entry> &entries, bool *truncated = nullptr);
    bool read(const std::string &relativeFile, std::uint64_t offset,
              std::size_t limit, std::vector<unsigned char> &chunk);
    bool makeDirectory(const std::string &relativeDirectory);
    bool remove(const std::string &relativePath, bool directory);
    enum class RenameResult { Failed, Renamed, Exists };
    RenameResult renameInFolder(const std::string &relativePath,
                                 const std::string &newRelativePath, bool directory);
    bool beginWrite(const std::string &relativeFile, std::uint64_t size);
    bool append(const unsigned char *data, std::size_t size);
    bool finishWrite();
    void cancelWrite();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace nearline
