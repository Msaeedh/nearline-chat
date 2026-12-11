#include "linkedstorage.h"

#include <algorithm>
#include <cerrno>
#include <limits>
#include <utility>

#if defined(__linux__) && !defined(__ANDROID__) && __has_include(<linux/openat2.h>)
#include <dirent.h>
#include <fcntl.h>
#include <linux/openat2.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#if defined(SYS_openat2)
#define NEARLINE_LINKED_STORAGE_LINUX 1
#endif
#endif

namespace nearline {

#ifdef NEARLINE_LINKED_STORAGE_LINUX
namespace {
constexpr char stagePrefix[] = ".nearline-staging-";

class Fd {
public:
    explicit Fd(int fd = -1) : fd_(fd) {}
    ~Fd() { reset(); }
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    Fd(Fd &&other) : fd_(other.release()) {}
    Fd &operator=(Fd &&other) { if (this != &other) reset(other.release()); return *this; }
    int get() const { return fd_; }
    int release() { const int fd = fd_; fd_ = -1; return fd; }
    void reset(int fd = -1) { if (fd_ >= 0) ::close(fd_); fd_ = fd; }
    explicit operator bool() const { return fd_ >= 0; }
private:
    int fd_;
};

bool valid(const std::string &path, bool allowRoot)
{
    if (path.empty()) return allowRoot;
    if (path.size() > 2048 || path.front() == '/' || path.back() == '/') return false;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= path.size(); ++i) {
        if (i < path.size() && path[i] != '/') {
            const auto c = static_cast<unsigned char>(path[i]);
            if (c < 32 || c == 127 || c == '\\' || c == ':') return false;
            continue;
        }
        const auto part = path.substr(start, i - start);
        if (part.empty() || part.size() > 255 || part == "." || part == ".."
            || part.rfind(stagePrefix, 0) == 0) return false;
        start = i + 1;
    }
    return true;
}

Fd confined(int root, const std::string &path, int flags)
{
    const open_how how{static_cast<std::uint64_t>(flags | O_CLOEXEC | O_NOFOLLOW), 0,
                       RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_XDEV};
    if (root < 0) return Fd();
    return Fd(static_cast<int>(::syscall(SYS_openat2, root, path.empty() ? "." : path.c_str(),
                                        &how, sizeof(how))));
}

bool owned(const struct stat &info)
{
    return info.st_uid == ::geteuid();
}

bool plainFile(const struct stat &info)
{
    // Refuse multi-linked files, including hard links to files elsewhere.
    return S_ISREG(info.st_mode) && owned(info) && info.st_nlink == 1;
}

Fd parent(int root, const std::string &path, std::string &leaf)
{
    if (!valid(path, false)) return Fd();
    const auto slash = path.find_last_of('/');
    leaf = slash == std::string::npos ? path : path.substr(slash + 1);
    auto fd = confined(root, slash == std::string::npos ? "" : path.substr(0, slash),
                       O_RDONLY | O_DIRECTORY);
    struct stat info{};
    if (!fd || ::fstat(fd.get(), &info) != 0 || !owned(info)
        || (info.st_mode & (S_IWGRP | S_IWOTH)) != 0) return Fd();
    return fd;
}

// Traverse from the local absolute path without following any symlink.
// Mount boundaries are permitted here because the path was chosen locally.
Fd selectRoot(const std::string &path)
{
    if (path.size() < 2 || path.front() != '/' || !valid(path.substr(1), false)) return Fd();
    Fd slash(::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (!slash) return Fd();
    const open_how how{O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW, 0,
                      RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS};
    Fd fd(static_cast<int>(::syscall(SYS_openat2, slash.get(), path.c_str() + 1, &how, sizeof(how))));
    struct stat info{};
    if (!fd || ::fstat(fd.get(), &info) != 0 || !owned(info)
        || (info.st_mode & (S_IWGRP | S_IWOTH)) != 0) return Fd();
    return fd;
}
} // namespace
#endif

struct LinkedStorage::Impl {
#ifdef NEARLINE_LINKED_STORAGE_LINUX
    Fd root;
    Fd directory;
    Fd staging;
    std::string temporaryName;
    std::string targetName;
    std::uint64_t expected = 0;
    std::uint64_t written = 0;
#endif
};

LinkedStorage::LinkedStorage() : d(std::make_unique<Impl>()) {}
LinkedStorage::~LinkedStorage() { stop(); }

bool LinkedStorage::start(const std::string &localRoot)
{
    stop();
#ifdef NEARLINE_LINKED_STORAGE_LINUX
    d->root = selectRoot(localRoot);
    return static_cast<bool>(d->root);
#else
    (void)localRoot;
    return false;
#endif
}

void LinkedStorage::stop()
{
    cancelWrite();
#ifdef NEARLINE_LINKED_STORAGE_LINUX
    d->root.reset();
#endif
}

bool LinkedStorage::list(const std::string &path, std::vector<Entry> &entries)
{
    entries.clear();
#ifdef NEARLINE_LINKED_STORAGE_LINUX
    if (!valid(path, true)) return false;
    auto fd = confined(d->root.get(), path, O_RDONLY | O_DIRECTORY);
    struct stat info{};
    if (!fd || ::fstat(fd.get(), &info) != 0 || !owned(info)) return false;
    DIR *raw = ::fdopendir(fd.get());
    if (!raw) return false;
    fd.release();
    const std::unique_ptr<DIR, int (*)(DIR *)> dir(raw, &::closedir);
    std::vector<Entry> result;
    std::size_t scanned = 0;
    while (true) {
        errno = 0;
        const auto *item = ::readdir(dir.get());
        if (!item) {
            if (errno != 0) return false;
            break;
        }
        if (++scanned > ListingLimit + 2) return false;
        const std::string name(item->d_name);
        if (!valid(name, false)) continue;
        auto child = confined(::dirfd(dir.get()), name, O_PATH);
        struct stat childInfo{};
        if (!child || ::fstat(child.get(), &childInfo) != 0) continue;
        if (S_ISDIR(childInfo.st_mode) && owned(childInfo)) result.push_back({name, true, 0});
        else if (plainFile(childInfo)) result.push_back({name, false, static_cast<std::uint64_t>(childInfo.st_size)});
    }
    std::sort(result.begin(), result.end(), [](const Entry &a, const Entry &b) { return a.name < b.name; });
    entries.swap(result);
    return true;
#else
    (void)path;
    return false;
#endif
}

bool LinkedStorage::read(const std::string &path, std::uint64_t offset, std::size_t limit,
                         std::vector<unsigned char> &chunk)
{
    chunk.clear();
#ifdef NEARLINE_LINKED_STORAGE_LINUX
    if (!valid(path, false) || limit > ChunkLimit || offset > static_cast<std::uint64_t>(std::numeric_limits<off_t>::max())) return false;
    // Inspect an O_PATH fd before opening it for reading: special files must
    // not be opened even to check their type.
    auto pinned = confined(d->root.get(), path, O_PATH);
    struct stat info{};
    if (!pinned || ::fstat(pinned.get(), &info) != 0 || !plainFile(info)
        || info.st_size < 0) return false;
    const auto procPath = "/proc/self/fd/" + std::to_string(pinned.get());
    Fd fd(::open(procPath.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    struct stat opened{};
    if (!fd || ::fstat(fd.get(), &opened) != 0 || !plainFile(opened)
        || opened.st_dev != info.st_dev || opened.st_ino != info.st_ino) return false;
    if (offset >= static_cast<std::uint64_t>(info.st_size)) return true;
    limit = static_cast<std::size_t>(std::min<std::uint64_t>(limit, static_cast<std::uint64_t>(info.st_size) - offset));
    chunk.resize(limit);
    ssize_t count;
    do { count = ::pread(fd.get(), chunk.data(), limit, static_cast<off_t>(offset)); } while (count < 0 && errno == EINTR);
    if (count < 0) { chunk.clear(); return false; }
    chunk.resize(static_cast<std::size_t>(count));
    return true;
#else
    (void)path; (void)offset; (void)limit;
    return false;
#endif
}

bool LinkedStorage::makeDirectory(const std::string &path)
{
#ifdef NEARLINE_LINKED_STORAGE_LINUX
    std::string name;
    auto dir = parent(d->root.get(), path, name);
    return dir && ::mkdirat(dir.get(), name.c_str(), 0700) == 0;
#else
    (void)path;
    return false;
#endif
}

bool LinkedStorage::remove(const std::string &path, bool directory)
{
#ifdef NEARLINE_LINKED_STORAGE_LINUX
    std::string name;
    auto dir = parent(d->root.get(), path, name);
    if (!dir) return false;
    auto child = confined(dir.get(), name, O_PATH);
    struct stat info{};
    if (!child || ::fstat(child.get(), &info) != 0
        || !(directory ? S_ISDIR(info.st_mode) && owned(info) : plainFile(info))) return false;
    // unlinkat never follows a symlink, including if the last entry changes.
    return ::unlinkat(dir.get(), name.c_str(), directory ? AT_REMOVEDIR : 0) == 0;
#else
    (void)path; (void)directory;
    return false;
#endif
}

bool LinkedStorage::beginWrite(const std::string &path, std::uint64_t size)
{
#ifdef NEARLINE_LINKED_STORAGE_LINUX
    if (d->staging || size > static_cast<std::uint64_t>(std::numeric_limits<off_t>::max())) return false;
    std::string name;
    auto dir = parent(d->root.get(), path, name);
    if (!dir) return false;
    struct stat existing{};
    if (::fstatat(dir.get(), name.c_str(), &existing, AT_SYMLINK_NOFOLLOW) == 0 || errno != ENOENT) return false;
    unsigned char entropy[16];
    if (::getrandom(entropy, sizeof(entropy), 0) != sizeof(entropy)) return false;
    std::string temporary(stagePrefix);
    constexpr char hex[] = "0123456789abcdef";
    for (const auto value : entropy) { temporary += hex[value >> 4]; temporary += hex[value & 15]; }
    Fd file(::openat(dir.get(), temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (!file) return false;
    d->directory = std::move(dir);
    d->staging = std::move(file);
    d->temporaryName = std::move(temporary);
    d->targetName = std::move(name);
    d->expected = size;
    d->written = 0;
    return true;
#else
    (void)path; (void)size;
    return false;
#endif
}

bool LinkedStorage::append(const unsigned char *data, std::size_t size)
{
#ifdef NEARLINE_LINKED_STORAGE_LINUX
    if (!d->staging) return false;
    if (size > ChunkLimit || size > d->expected - d->written || (!data && size)) {
        cancelWrite();
        return false;
    }
    while (size) {
        const auto count = ::write(d->staging.get(), data, size);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { cancelWrite(); return false; }
        d->written += static_cast<std::size_t>(count);
        data += count;
        size -= static_cast<std::size_t>(count);
    }
    return true;
#else
    (void)data; (void)size;
    return false;
#endif
}

bool LinkedStorage::finishWrite()
{
#ifdef NEARLINE_LINKED_STORAGE_LINUX
    if (!d->staging) return false;
    // Link the actual pinned staged inode, not a replaceable staging pathname.
    // linkat without AT_SYMLINK_FOLLOW on the destination cannot overwrite it.
    const auto source = "/proc/self/fd/" + std::to_string(d->staging.get());
    const bool success = d->expected == d->written && ::fsync(d->staging.get()) == 0
        && ::linkat(AT_FDCWD, source.c_str(), d->directory.get(), d->targetName.c_str(),
                    AT_SYMLINK_FOLLOW) == 0;
    cancelWrite();
    return success;
#else
    return false;
#endif
}

void LinkedStorage::cancelWrite()
{
#ifdef NEARLINE_LINKED_STORAGE_LINUX
    if (d->directory && d->staging && !d->temporaryName.empty()) {
        struct stat staged{}, named{};
        if (::fstat(d->staging.get(), &staged) == 0
            && ::fstatat(d->directory.get(), d->temporaryName.c_str(), &named, AT_SYMLINK_NOFOLLOW) == 0
            && staged.st_ino == named.st_ino && staged.st_dev == named.st_dev)
            ::unlinkat(d->directory.get(), d->temporaryName.c_str(), 0);
    }
    d->staging.reset();
    d->directory.reset();
    d->temporaryName.clear();
    d->targetName.clear();
    d->expected = d->written = 0;
#endif
}

} // namespace nearline
