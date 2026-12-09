#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nearline {

// One instance per approved, authenticated LAN session. The user selects a
// private directory under their Windows Desktop, Documents or Downloads;
// supply its absolute UTF-8 path. Never accept a root from the remote peer.
// Serialize calls. Stop on revoke/disconnect and discard all prior listings.
// Reparse points, hard-linked files and protected/elevated access are refused.
// A root writable by untrusted local processes is outside the threat model.
class WindowsLinkedStorage {
public:
    struct Entry { std::string name; bool directory; std::uint64_t size; };
    static constexpr std::size_t ChunkLimit = 1024 * 1024;
    static constexpr std::uint64_t TransferLimit = 8ull * 1024 * 1024 * 1024;
    static constexpr std::size_t ListingLimit = 4096;

    WindowsLinkedStorage();
    ~WindowsLinkedStorage();
    bool start(const std::string &localRoot);
    void stop();
    bool list(const std::string &relativeDirectory, std::vector<Entry> &entries);
    bool read(const std::string &relativeFile, std::uint64_t offset,
              std::size_t limit, std::vector<unsigned char> &chunk);
    bool makeDirectory(const std::string &relativeDirectory);
    bool remove(const std::string &relativePath, bool directory);
    bool beginWrite(const std::string &relativeFile, std::uint64_t size);
    bool append(const unsigned char *data, std::size_t size);
    bool finishWrite();
    void cancelWrite();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace nearline
