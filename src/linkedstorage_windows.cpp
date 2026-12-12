#include "linkedstorage_windows.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <windows.h>
#include <winternl.h>
#include <objbase.h>
#include <climits>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <new>
#include <utility>

namespace nearline {
namespace {
constexpr wchar_t stagePrefix[] = L".nearline-staging-";
constexpr DWORD directoryOpen = 0x00000001;
constexpr DWORD syncOpen = 0x00000020;
constexpr DWORD fileOpen = 0x00000040;
constexpr DWORD noReparseOpen = 0x00200000;
constexpr DWORD openExisting = 1;
constexpr DWORD createNew = 2;
constexpr ULONG nameCaseInsensitive = 0x40;

class Handle {
public:
    Handle() = default;
    explicit Handle(HANDLE value) : value_(value == INVALID_HANDLE_VALUE ? nullptr : value) {}
    ~Handle() { reset(); }
    Handle(const Handle &) = delete;
    Handle &operator=(const Handle &) = delete;
    Handle(Handle &&other) noexcept : value_(std::exchange(other.value_, nullptr)) {}
    Handle &operator=(Handle &&other) noexcept
    {
        if (this != &other) { reset(); value_ = std::exchange(other.value_, nullptr); }
        return *this;
    }
    void reset() { if (value_) CloseHandle(std::exchange(value_, nullptr)); }
    HANDLE get() const { return value_; }
    explicit operator bool() const { return value_ != nullptr; }
private:
    HANDLE value_ = nullptr;
};

using NtCreate = NTSTATUS (NTAPI *)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES,
                                   PIO_STATUS_BLOCK, PLARGE_INTEGER, ULONG, ULONG,
                                   ULONG, ULONG, PVOID, ULONG);
using NtSet = NTSTATUS (NTAPI *)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS);

struct Native {
    HMODULE module = GetModuleHandleW(L"ntdll.dll");
    NtCreate create = module ? reinterpret_cast<NtCreate>(GetProcAddress(module, "NtCreateFile")) : nullptr;
    NtSet set = module ? reinterpret_cast<NtSet>(GetProcAddress(module, "NtSetInformationFile")) : nullptr;
};
const Native &native() { static const Native api; return api; }

std::wstring wide(const std::string &input)
{
    if (input.empty() || input.size() > 8192) return {};
    const auto length = static_cast<int>(input.size());
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), length, nullptr, 0);
    if (!count) return {};
    std::wstring out(count, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input.data(), length, out.data(), count)) return {};
    return out;
}

std::string utf8(const std::wstring &name)
{
    const auto length = static_cast<int>(name.size());
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name.data(), length, nullptr, 0, nullptr, nullptr);
    if (!count) return {};
    std::string out(count, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name.data(), length, out.data(), count, nullptr, nullptr)) return {};
    return out;
}

bool same(const std::wstring &x, const std::wstring &y)
{
    return CompareStringOrdinal(x.data(), static_cast<int>(x.size()),
                                y.data(), static_cast<int>(y.size()), TRUE) == CSTR_EQUAL;
}

bool component(const std::wstring &part)
{
    if (part.empty() || part.size() > 255 || part.back() == L' ' || part.back() == L'.')
        return false;
    for (wchar_t c : part)
        if (c < 32 || c == 127 || std::wcschr(L"<>:\"/\\|?*", c))
            return false;
    if (same(part.substr(0, std::size(stagePrefix) - 1), stagePrefix)) return false;
    auto stem = part.substr(0, part.find(L'.'));
    while (!stem.empty() && stem.back() == L' ') stem.pop_back();
    if (same(stem, L"CON") || same(stem, L"PRN") || same(stem, L"AUX") ||
        same(stem, L"NUL") || same(stem, L"CONIN$") || same(stem, L"CONOUT$"))
        return false;
    return !(stem.size() == 4 &&
             (same(stem.substr(0, 3), L"COM") || same(stem.substr(0, 3), L"LPT")) &&
             std::wcschr(L"0123456789\u00b9\u00b2\u00b3", stem[3]));
}

bool split(const std::wstring &path, wchar_t separator, std::vector<std::wstring> &parts)
{
    if (path.empty()) return true;
    if (path.size() > 2048) return false;
    for (std::size_t pos = 0;;) {
        const auto end = path.find(separator, pos);
        auto part = path.substr(pos, end == std::wstring::npos ? end : end - pos);
        if (!component(part) || parts.size() >= 32) return false;
        parts.push_back(std::move(part));
        if (end == std::wstring::npos) return true;
        pos = end + 1;
    }
}

Handle child(HANDLE parent, const std::wstring &name, ACCESS_MASK access, bool directory,
             DWORD disposition = openExisting,
             DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE)
{
    if (!parent || !native().create) return {};
    UNICODE_STRING localName{};
    localName.Length = static_cast<USHORT>(name.size() * sizeof(wchar_t));
    localName.MaximumLength = localName.Length;
    localName.Buffer = const_cast<PWSTR>(name.data());
    OBJECT_ATTRIBUTES attributes{};
    attributes.Length = sizeof(attributes);
    attributes.RootDirectory = parent;
    attributes.ObjectName = &localName;
    attributes.Attributes = nameCaseInsensitive;
    IO_STATUS_BLOCK status{};
    HANDLE opened = nullptr;
    if (native().create(&opened, access | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &attributes,
                        &status, nullptr, FILE_ATTRIBUTE_NORMAL, share, disposition,
                        syncOpen | noReparseOpen | (directory ? directoryOpen : fileOpen),
                        nullptr, 0) < 0)
        return {};
    Handle out(opened);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(opened, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_SYSTEM |
                                  FILE_ATTRIBUTE_DEVICE | FILE_ATTRIBUTE_OFFLINE)) ||
        !!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory ||
        (!directory && (GetFileType(opened) != FILE_TYPE_DISK || info.nNumberOfLinks != 1)))
        return {};
    return out;
}

HANDLE descend(HANDLE parent, const std::vector<std::wstring> &parts, std::size_t count,
               std::vector<Handle> &chain, ACCESS_MASK finalAccess = FILE_LIST_DIRECTORY | FILE_TRAVERSE)
{
    for (std::size_t i = 0; i < count; ++i) {
        auto opened = child(parent, parts[i], i + 1 == count ? finalAccess : FILE_TRAVERSE, true);
        if (!opened) return nullptr;
        parent = opened.get();
        chain.push_back(std::move(opened));
    }
    return parent;
}

bool unelevated()
{
    HANDLE token = nullptr;
    TOKEN_ELEVATION elevation{};
    DWORD returned = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    const Handle guard(token);
    return GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &returned)
        && !elevation.TokenIsElevated;
}

bool localVolume(wchar_t letter)
{
    if (letter < L'A' || letter > L'Z') return false;
    const wchar_t drive[] = {letter, L':', 0};
    const wchar_t root[] = {letter, L':', L'\\', 0};
    const auto type = GetDriveTypeW(root);
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) return false;
    // Refuse subst aliases and redirectors. A real drive maps directly to
    // a local disk volume rather than a path or a network device.
    wchar_t target[1024]{};
    if (!QueryDosDeviceW(drive, target, static_cast<DWORD>(std::size(target)))
        || std::wstring(target).rfind(L"\\Device\\HarddiskVolume", 0) != 0)
        return false;
    wchar_t fs[16]{};
    DWORD savedMode = 0;
    const bool resetMode = SetThreadErrorMode(SEM_FAILCRITICALERRORS, &savedMode);
    const auto available = GetVolumeInformationW(root, nullptr, 0, nullptr, nullptr, nullptr,
        fs, static_cast<DWORD>(std::size(fs)));
    if (resetMode) SetThreadErrorMode(savedMode, nullptr);
    return available && (same(fs, L"NTFS") || same(fs, L"exFAT") || same(fs, L"FAT32") || same(fs, L"ReFS"));
}

std::wstring volumeRoot(wchar_t letter)
{
    const wchar_t mount[] = {letter, L':', L'\\', 0};
    wchar_t result[64]{};
    if (!GetVolumeNameForVolumeMountPointW(mount, result, static_cast<DWORD>(std::size(result))))
        return {};
    std::wstring path(result);
    // Mount Manager returns a Volume GUID root with a final separator. Opening
    // it without the separator would open a raw volume instead of a directory.
    if (path.rfind(L"\\\\?\\Volume{", 0) != 0 || path.size() < 5
        || path.find(L"}\\") != path.size() - 2)
        return {};
    return path;
}

using BrowseError = WindowsLinkedStorage::BrowseError;

BrowseError failedOpen(DWORD error)
{
    switch (error) {
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_PRIVILEGE_NOT_HELD:
        return BrowseError::Denied;
    case ERROR_PATH_NOT_FOUND:
    case ERROR_FILE_NOT_FOUND:
    case ERROR_NOT_READY:
    case ERROR_DEVICE_NOT_CONNECTED:
    case ERROR_INVALID_DRIVE:
        return BrowseError::Unavailable;
    default:
        return BrowseError::Enumeration;
    }
}

bool restrictedRootEntry(const std::wstring &name)
{
    // Do not expose protected system directories even if a particular
    // machine permits metadata queries under the normal user token.
    for (const auto *part : {L"Windows", L"Program Files", L"Program Files (x86)",
                             L"ProgramData", L"System Volume Information", L"$Recycle.Bin", L"Recovery"})
        if (same(name, part)) return true;
    return false;
}

bool storagePath(const std::string &path, std::vector<std::wstring> &parts)
{
    if (path.empty()) return true;
    const auto converted = wide(path);
    return !converted.empty() && split(converted, L'/', parts)
        && !parts.empty() && !restrictedRootEntry(parts.front());
}

bool markDelete(HANDLE file)
{
    FILE_DISPOSITION_INFO info{TRUE};
    return SetFileInformationByHandle(file, FileDispositionInfo, &info, sizeof(info));
}

struct Rename {
    BOOLEAN replaceIfExists;
    HANDLE root;
    ULONG nameBytes;
    WCHAR name[1];
};
NTSTATUS renameNoReplace(HANDLE file, HANDLE parent, const std::wstring &name)
{
    alignas(Rename) unsigned char buffer[sizeof(Rename) + 255 * sizeof(wchar_t)]{};
    auto *info = new (buffer) Rename{};
    info->root = parent;
    info->nameBytes = static_cast<ULONG>(name.size() * sizeof(wchar_t));
    std::memcpy(buffer + offsetof(Rename, name), name.data(), info->nameBytes);
    IO_STATUS_BLOCK status{};
    constexpr auto fileRename = static_cast<FILE_INFORMATION_CLASS>(10);
    return native().set(file, &status, info,
        static_cast<ULONG>(offsetof(Rename, name) + info->nameBytes), fileRename);
}
} // namespace

struct WindowsLinkedStorage::Impl {
    std::vector<Handle> rootChain;
    BrowseError browseError = BrowseError::None;
    std::vector<Handle> stageChain;
    Handle stage;
    std::wstring targetName;
    std::uint64_t expected = 0;
    std::uint64_t written = 0;
    HANDLE root() const { return rootChain.empty() ? nullptr : rootChain.back().get(); }
};

WindowsLinkedStorage::WindowsLinkedStorage() : d(std::make_unique<Impl>()) {}
WindowsLinkedStorage::~WindowsLinkedStorage() { stop(); }

std::vector<char> WindowsLinkedStorage::localVolumes()
{
    if (!unelevated() || !native().create || !native().set) return {};
    std::vector<char> result;
    const auto mask = GetLogicalDrives();
    for (char letter = 'A'; letter <= 'Z'; ++letter)
        if ((mask & (DWORD(1) << (letter - 'A'))) && localVolume(wchar_t(letter)))
            result.push_back(letter);
    return result;
}

WindowsLinkedStorage::BrowseError WindowsLinkedStorage::browseError() const
{
    return d->browseError;
}

bool WindowsLinkedStorage::startVolume(char letter)
{
    stop();
    d->browseError = BrowseError::Unavailable;
    if (!native().create || !native().set || !localVolume(wchar_t(letter))) return false;
    if (!unelevated()) { d->browseError = BrowseError::Denied; return false; }
    // Resolve the letter before opening, then open the exact Mount Manager
    // target. Do not compare the spelling returned by GetFinalPathNameByHandle:
    // aliases and root path formatting can differ for the same volume.
    const auto path = volumeRoot(wchar_t(letter));
    if (path.empty()) { d->browseError = BrowseError::Identity; return false; }
    Handle root(CreateFileW(path.c_str(), FILE_LIST_DIRECTORY | FILE_TRAVERSE | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!root) { d->browseError = failedOpen(GetLastError()); return false; }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(root.get(), &info)) {
        d->browseError = failedOpen(GetLastError());
        return false;
    }
    const auto current = volumeRoot(wchar_t(letter));
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
        || GetFileType(root.get()) != FILE_TYPE_DISK || !same(path, current)) {
        d->browseError = BrowseError::Identity;
        return false;
    }
    d->rootChain.push_back(std::move(root));
    d->browseError = BrowseError::None;
    return true;
}

void WindowsLinkedStorage::stop() { cancelWrite(); d->rootChain.clear(); }

bool WindowsLinkedStorage::list(const std::string &path, std::vector<Entry> &entries, bool *truncated)
{
    entries.clear();
    if (truncated) *truncated = false;
    d->browseError = BrowseError::Enumeration;
    std::vector<Handle> chain;
    std::vector<std::wstring> parts;
    if (!d->root() || !storagePath(path, parts)) return false;
    auto directory = descend(d->root(), parts, parts.size(), chain);
    if (!directory) return false;
    // The pinned root handle already has list rights. Ask the filesystem to
    // restart enumeration, rather than reopening the volume by another name.
    auto informationClass = FileIdBothDirectoryRestartInfo;

    alignas(FILE_ID_BOTH_DIR_INFO) unsigned char buffer[32768];
    std::vector<Entry> result;
    std::size_t scanned = 0;
    while (GetFileInformationByHandleEx(directory, informationClass, buffer, sizeof(buffer))) {
        informationClass = FileIdBothDirectoryInfo;
        DWORD offset = 0;
        for (;;) {
            auto *item = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO *>(buffer + offset);
            constexpr auto nameOffset = offsetof(FILE_ID_BOTH_DIR_INFO, FileName);
            if (++scanned > ListingLimit * 2 || result.size() >= ListingLimit) {
                if (truncated) *truncated = true;
                entries = std::move(result);
                d->browseError = BrowseError::None;
                return true;
            }
            if (item->FileNameLength % sizeof(wchar_t) ||
                item->FileNameLength > sizeof(buffer) - offset - nameOffset)
                return false;
            const std::wstring name(item->FileName, item->FileNameLength / sizeof(wchar_t));
            const bool folder = (item->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (component(name) && (!parts.empty() || !restrictedRootEntry(name))
                && !(item->FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT |
                FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_DEVICE))) {
                auto opened = child(directory, name, folder ? FILE_LIST_DIRECTORY | FILE_TRAVERSE : FILE_READ_DATA, folder);
                auto encoded = utf8(name);
                if (opened && !encoded.empty()) {
                    BY_HANDLE_FILE_INFORMATION fileInfo{};
                    if (folder || GetFileInformationByHandle(opened.get(), &fileInfo)) {
                        const auto size = (std::uint64_t(fileInfo.nFileSizeHigh) << 32)
                            | fileInfo.nFileSizeLow;
                        result.push_back({std::move(encoded), folder, size});
                    }
                }
            }
            if (!item->NextEntryOffset) break;
            if (item->NextEntryOffset < nameOffset + item->FileNameLength ||
                item->NextEntryOffset % alignof(FILE_ID_BOTH_DIR_INFO) ||
                item->NextEntryOffset > sizeof(buffer) - offset - nameOffset)
                return false;
            offset += item->NextEntryOffset;
        }
    }
    const auto error = GetLastError();
    if (error != ERROR_NO_MORE_FILES && (error != ERROR_FILE_NOT_FOUND || scanned != 0)) {
        d->browseError = failedOpen(error);
        return false;
    }
    entries = std::move(result);
    d->browseError = BrowseError::None;
    return true;
}

bool WindowsLinkedStorage::read(const std::string &path, std::uint64_t offset,
                                std::size_t limit, std::vector<unsigned char> &chunk)
{
    chunk.clear();
    std::vector<Handle> chain;
    std::vector<std::wstring> parts;
    if (!d->root() || offset > LLONG_MAX || limit > ChunkLimit || !storagePath(path, parts) || parts.empty())
        return false;
    auto parent = descend(d->root(), parts, parts.size() - 1, chain, FILE_TRAVERSE);
    auto file = child(parent, parts.back(), FILE_READ_DATA, false);
    if (!file) return false;
    LARGE_INTEGER position{};
    position.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(file.get(), position, nullptr, FILE_BEGIN)) return false;
    if (!limit) return true;
    std::vector<unsigned char> data(limit);
    DWORD actual = 0;
    if (!ReadFile(file.get(), data.data(), static_cast<DWORD>(limit), &actual, nullptr)) {
        if (GetLastError() != ERROR_HANDLE_EOF) return false;
        actual = 0;
    }
    data.resize(actual);
    chunk = std::move(data);
    return true;
}

bool WindowsLinkedStorage::makeDirectory(const std::string &path)
{
    std::vector<Handle> chain;
    std::vector<std::wstring> parts;
    if (!d->root() || !storagePath(path, parts) || parts.empty()) return false;
    constexpr auto rights = FILE_TRAVERSE | FILE_ADD_SUBDIRECTORY;
    auto parent = descend(d->root(), parts, parts.size() - 1, chain, rights);
    if (parent && parts.size() == 1) {
        chain.emplace_back(ReOpenFile(parent, rights, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_FLAG_BACKUP_SEMANTICS));
        parent = chain.back().get();
    }
    return bool(child(parent, parts.back(), FILE_TRAVERSE, true, createNew));
}

bool WindowsLinkedStorage::remove(const std::string &path, bool directory)
{
    std::vector<Handle> chain;
    std::vector<std::wstring> parts;
    if (!d->root() || !storagePath(path, parts) || parts.empty()) return false;
    const auto parent = descend(d->root(), parts, parts.size() - 1, chain, FILE_TRAVERSE);
    auto file = child(parent, parts.back(), DELETE, directory, openExisting, 0);
    return file && markDelete(file.get());
}

WindowsLinkedStorage::RenameResult WindowsLinkedStorage::renameInFolder(
        const std::string &path, const std::string &target, bool directory)
{
    std::vector<std::wstring> parts, newParts;
    std::vector<Handle> chain;
    if (d->stage || !d->root() || !storagePath(path, parts) || !storagePath(target, newParts)
            || parts.size() != newParts.size() || parts.empty()
            || !std::equal(parts.begin(), parts.end() - 1, newParts.begin()))
        return RenameResult::Failed;
    const auto rights = FILE_TRAVERSE | (directory ? FILE_ADD_SUBDIRECTORY : FILE_ADD_FILE);
    auto parent = descend(d->root(), parts, parts.size() - 1, chain, rights);
    if (parent && parts.size() == 1) {
        chain.emplace_back(ReOpenFile(parent, rights, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_FLAG_BACKUP_SEMANTICS));
        parent = chain.back().get();
    }
    auto file = child(parent, parts.back(), DELETE, directory, openExisting, 0);
    if (!file) return RenameResult::Failed;
    const auto code = renameNoReplace(file.get(), parent, newParts.back());
    if (code >= 0) return RenameResult::Renamed;
    return static_cast<unsigned long>(code) == 0xC0000035UL ? RenameResult::Exists : RenameResult::Failed;
}

bool WindowsLinkedStorage::beginWrite(const std::string &path, std::uint64_t size)
{
    if (d->stage || !d->root() || size > static_cast<std::uint64_t>(LLONG_MAX)) return false;
    std::vector<std::wstring> parts;
    if (!storagePath(path, parts) || parts.empty()) return false;
    std::vector<Handle> chain;
    constexpr auto rights = FILE_TRAVERSE | FILE_ADD_FILE;
    auto parent = descend(d->root(), parts, parts.size() - 1, chain, rights);
    if (parent && parts.size() == 1) {
        chain.emplace_back(ReOpenFile(parent, rights, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_FLAG_BACKUP_SEMANTICS));
        parent = chain.back().get();
    }
    if (!parent) return false;
    GUID id{};
    wchar_t random[40]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, random, static_cast<int>(std::size(random)))) return false;

    auto stage = child(parent, std::wstring(stagePrefix) + random, FILE_WRITE_DATA | DELETE, false, createNew, 0);
    if (!stage) return false;
    d->stage = std::move(stage);
    d->stageChain = std::move(chain);
    d->targetName = std::move(parts.back());
    d->expected = size;
    d->written = 0;
    return true;
}

bool WindowsLinkedStorage::append(const unsigned char *data, std::size_t size)
{
    if (!d->stage) return false;
    if ((!data && size) || size > ChunkLimit || size > d->expected - d->written) {
        cancelWrite();
        return false;
    }
    DWORD actual = 0;
    if (size && (!WriteFile(d->stage.get(), data, static_cast<DWORD>(size), &actual, nullptr) || actual != size)) {
        cancelWrite();
        return false;
    }
    d->written += actual;
    return true;
}

bool WindowsLinkedStorage::finishWrite()
{
    if (!d->stage) return false;
    if (d->expected != d->written || !FlushFileBuffers(d->stage.get())) {
        cancelWrite();
        return false;
    }
    if (renameNoReplace(d->stage.get(), d->stageChain.empty() ? d->root() : d->stageChain.back().get(),
                        d->targetName) < 0) {
        cancelWrite();
        return false;
    }
    d->stage.reset();
    cancelWrite();
    return true;
}

void WindowsLinkedStorage::cancelWrite()
{
    if (d->stage) markDelete(d->stage.get());
    d->stage.reset();
    d->stageChain.clear();
    d->targetName.clear();
    d->expected = d->written = 0;
}

} // namespace nearline
#endif
