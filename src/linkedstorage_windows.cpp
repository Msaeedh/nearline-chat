#include "linkedstorage_windows.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>
#include <shlobj.h>
#include <knownfolders.h>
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

bool allowedRoot(const std::wstring &root)
{
    for (const KNOWNFOLDERID *id : {&FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads}) {
        wchar_t *path = nullptr;
        const HRESULT result = SHGetKnownFolderPath(*id, KF_FLAG_DEFAULT_PATH, nullptr, &path);
        std::wstring folder = SUCCEEDED(result) && path ? path : L"";
        CoTaskMemFree(path);
        if (!folder.empty() && root.size() > folder.size() && root[folder.size()] == L'\\' &&
            same(root.substr(0, folder.size()), folder))
            return true;
    }
    return false;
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
} // namespace

struct WindowsLinkedStorage::Impl {
    std::vector<Handle> rootChain;
    std::vector<Handle> stageChain;
    Handle stage;
    std::wstring targetName;
    std::uint64_t expected = 0;
    std::uint64_t written = 0;
    HANDLE root() const { return rootChain.empty() ? nullptr : rootChain.back().get(); }
};

WindowsLinkedStorage::WindowsLinkedStorage() : d(std::make_unique<Impl>()) {}
WindowsLinkedStorage::~WindowsLinkedStorage() { stop(); }

bool WindowsLinkedStorage::start(const std::string &localRoot)
{
    stop();
    const auto root = wide(localRoot);
    if (root.size() < 4 || !((root[0] >= L'A' && root[0] <= L'Z') ||
                             (root[0] >= L'a' && root[0] <= L'z')) ||
        root[1] != L':' || root[2] != L'\\' || !native().create || !native().set ||
        !allowedRoot(root))
        return false;
    std::vector<std::wstring> parts;
    if (!split(root.substr(3), L'\\', parts)) return false;
    HANDLE token = nullptr;
    TOKEN_ELEVATION elevation{};
    DWORD returned = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    const Handle tokenHandle(token);
    if (!GetTokenInformation(tokenHandle.get(), TokenElevation, &elevation, sizeof(elevation), &returned) ||
        elevation.TokenIsElevated)
        return false;

    const std::wstring volume = root.substr(0, 3);
    if (GetDriveTypeW(volume.c_str()) != DRIVE_FIXED) return false;
    wchar_t fileSystem[16]{};
    if (!GetVolumeInformationW(volume.c_str(), nullptr, 0, nullptr, nullptr, nullptr,
                               fileSystem, static_cast<DWORD>(std::size(fileSystem))) ||
        !same(fileSystem, L"NTFS"))
        return false;
    const std::wstring nativeRoot = L"\\\\?\\" + volume;
    std::vector<Handle> chain;
    chain.emplace_back(CreateFileW(nativeRoot.c_str(), FILE_TRAVERSE | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!chain.back() || !descend(chain.back().get(), parts, parts.size(), chain,
        FILE_LIST_DIRECTORY | FILE_TRAVERSE | FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY))
        return false;

    d->rootChain = std::move(chain);
    return true;
}

void WindowsLinkedStorage::stop() { cancelWrite(); d->rootChain.clear(); }

bool WindowsLinkedStorage::list(const std::string &path, std::vector<Entry> &entries)
{
    entries.clear();
    std::vector<Handle> chain;
    std::vector<std::wstring> parts;
    if (!d->root() || (!path.empty() && (wide(path).empty() || !split(wide(path), L'/', parts)))) return false;
    auto directory = descend(d->root(), parts, parts.size(), chain);
    // Duplicate the root via a new handle for a fresh enumeration position.
    Handle rootList;
    if (parts.empty()) {
        rootList = Handle(ReOpenFile(directory, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_FLAG_BACKUP_SEMANTICS));
        directory = rootList.get();
    }
    if (!directory) return false;

    alignas(FILE_ID_BOTH_DIR_INFO) unsigned char buffer[32768];
    std::vector<Entry> result;
    std::size_t scanned = 0;
    while (GetFileInformationByHandleEx(directory, FileIdBothDirectoryInfo, buffer, sizeof(buffer))) {
        DWORD offset = 0;
        for (;;) {
            auto *item = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO *>(buffer + offset);
            constexpr auto nameOffset = offsetof(FILE_ID_BOTH_DIR_INFO, FileName);
            if (++scanned > ListingLimit * 2 || item->FileNameLength % sizeof(wchar_t) ||
                item->FileNameLength > sizeof(buffer) - offset - nameOffset)
                return false;
            const std::wstring name(item->FileName, item->FileNameLength / sizeof(wchar_t));
            const bool folder = (item->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (component(name) && !(item->FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT |
                FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_DEVICE))) {
                auto opened = child(directory, name, 0, folder);
                auto encoded = utf8(name);
                if (opened && !encoded.empty()) {
                    if (result.size() >= ListingLimit) return false;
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
    if (GetLastError() != ERROR_NO_MORE_FILES) return false;
    entries = std::move(result);
    return true;
}

bool WindowsLinkedStorage::read(const std::string &path, std::uint64_t offset,
                                std::size_t limit, std::vector<unsigned char> &chunk)
{
    chunk.clear();
    std::vector<Handle> chain;
    std::vector<std::wstring> parts;
    if (!d->root() || offset > LLONG_MAX || limit > ChunkLimit || !split(wide(path), L'/', parts) || parts.empty())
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
    if (!d->root() || !split(wide(path), L'/', parts) || parts.empty()) return false;
    const auto parent = descend(d->root(), parts, parts.size() - 1, chain, FILE_TRAVERSE | FILE_ADD_SUBDIRECTORY);
    return bool(child(parent, parts.back(), FILE_TRAVERSE, true, createNew));
}

bool WindowsLinkedStorage::remove(const std::string &path, bool directory)
{
    std::vector<Handle> chain;
    std::vector<std::wstring> parts;
    if (!d->root() || !split(wide(path), L'/', parts) || parts.empty()) return false;
    const auto parent = descend(d->root(), parts, parts.size() - 1, chain, FILE_TRAVERSE);
    auto file = child(parent, parts.back(), DELETE, directory, openExisting, 0);
    return file && markDelete(file.get());
}

bool WindowsLinkedStorage::beginWrite(const std::string &path, std::uint64_t size)
{
    if (d->stage || !d->root() || size > TransferLimit) return false;
    std::vector<std::wstring> parts;
    if (!split(wide(path), L'/', parts) || parts.empty()) return false;
    std::vector<Handle> chain;
    const auto parent = descend(d->root(), parts, parts.size() - 1, chain, FILE_TRAVERSE | FILE_ADD_FILE);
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
    alignas(Rename) unsigned char buffer[sizeof(Rename) + 255 * sizeof(wchar_t)]{};
    auto *info = new (buffer) Rename{};
    info->root = d->stageChain.empty() ? d->root() : d->stageChain.back().get();
    info->nameBytes = static_cast<ULONG>(d->targetName.size() * sizeof(wchar_t));
    std::memcpy(buffer + offsetof(Rename, name), d->targetName.data(), info->nameBytes);
    IO_STATUS_BLOCK status{};
    const auto bytes = static_cast<ULONG>(offsetof(Rename, name) + info->nameBytes);
    constexpr auto fileRename = static_cast<FILE_INFORMATION_CLASS>(10);
    if (native().set(d->stage.get(), &status, info, bytes, fileRename) < 0) {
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
