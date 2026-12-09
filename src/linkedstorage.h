#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace nearline {

// One instance per explicitly granted authenticated session. Caller owns
// consent/revocation, selects a dedicated private local OS-granted root (never
// a remote argument), and must serialize all calls. Only Linux with openat2
// and procfs is currently supported. The root must not be modifiable by
// untrusted local processes; concurrently moving directories outside the
// root, or private folders beneath it, is outside this helper's threat model.
// Call stop() on permission withdrawal, disconnect, or end of the session.
// A successful listing is fresh; the caller must discard previous listings
// and previews upon revoke. Actual downloaded copies are not auto-deleted.
class LinkedStorage {
public:
    struct Entry {
        std::string name;
        bool directory;
        std::uint64_t size;
    };
    static constexpr std::size_t ChunkLimit = 1024 * 1024;
    static constexpr std::uint64_t TransferLimit = 8ull * 1024 * 1024 * 1024;
    static constexpr std::size_t ListingLimit = 4096;

    LinkedStorage();
    ~LinkedStorage();
    bool start(const std::string &localRoot);
    void stop();
    // Empty relativeDirectory lists the selected root itself. Paths are byte
    // strings relative to that root, using forward slash separators.
    bool list(const std::string &relativeDirectory, std::vector<Entry> &entries);
    // Successful reads are at most limit bytes. An empty chunk means EOF
    // (or limit was zero). No read/file metadata is cached.
    bool read(const std::string &relativeFile, std::uint64_t offset,
              std::size_t limit, std::vector<unsigned char> &chunk);
    bool makeDirectory(const std::string &relativeDirectory);
    // Removal targets owned files or empty directories only; never recursive.
    bool remove(const std::string &relativePath, bool directory);
    // One staged transfer per session, exact declared length, create only.
    // Send consecutive chunks and call finishWrite() once. A failed transfer
    // is canceled; storage full, permissions, and conflicts report false.
    bool beginWrite(const std::string &relativeFile, std::uint64_t size);
    bool append(const unsigned char *data, std::size_t size);
    bool finishWrite();
    void cancelWrite();

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace nearline
