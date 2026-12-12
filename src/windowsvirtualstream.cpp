#include "windowsvirtualstream.h"

#ifdef _WIN32
#include <windows.h>
#include <ole2.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <utility>

namespace NearlineWindowsVirtualFile {
namespace {

struct Source {
    std::wstring name;
    std::uint64_t size;
    ReadAt read;
};

class ReadOnlyStream final : public IStream {
public:
    explicit ReadOnlyStream(std::shared_ptr<const Source> source, std::uint64_t at = 0)
        : source_(std::move(source)), offset_(at) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (!IsEqualIID(id, IID_IUnknown) && !IsEqualIID(id, IID_IStream) && !IsEqualIID(id, IID_ISequentialStream))
            return E_NOINTERFACE;
        *out = static_cast<IStream *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto count = --refs_;
        if (!count) delete this;
        return count;
    }

    HRESULT STDMETHODCALLTYPE Read(void *dest, ULONG count, ULONG *received) override {
        if (received) *received = 0;
        if (!count) return S_OK;
        if (!dest) return STG_E_INVALIDPOINTER;
        std::lock_guard lock(mutex_);
        if (reading_) return STG_E_INUSE;
        // An STA provider can pump messages while obtaining bytes. Reject a
        // nested operation on this cursor instead of deadlocking or moving it.
        struct Guard {
            bool &flag;
            ~Guard() { flag = false; }
        } guard{reading_};
        reading_ = true;
        const auto remain = offset_ < source_->size ? source_->size - offset_ : 0;
        const auto length = ULONG(std::min<std::uint64_t>(remain, count));
        ULONG copied = 0;
        while (copied < length) {
            // Bound any producer callback, even when Explorer asks for a very
            // large buffer in a single Read.
            const auto part = std::min<ULONG>(length - copied, 65536);
            ULONG written = 0;
            HRESULT hr = E_FAIL;
            try { hr = source_->read(offset_, static_cast<unsigned char *>(dest) + copied, part, &written); }
            catch (...) { hr = E_FAIL; }
            if (hr != S_OK || written != part) {
                if (received) *received = copied;
                return FAILED(hr) ? hr : STG_E_READFAULT;
            }
            copied += written;
            offset_ += written;
        }
        if (received) *received = copied;
        return copied == count ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Write(const void *, ULONG, ULONG *written) override {
        if (written) *written = 0;
        return STG_E_ACCESSDENIED;
    }

    HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER delta, DWORD origin, ULARGE_INTEGER *position) override {
        std::lock_guard lock(mutex_);
        if (reading_) return STG_E_INUSE;
        std::uint64_t base = 0;
        if (origin == STREAM_SEEK_CUR) base = offset_;
        else if (origin == STREAM_SEEK_END) base = source_->size;
        else if (origin != STREAM_SEEK_SET) return STG_E_INVALIDFUNCTION;
        const auto step = delta.QuadPart;
        if (step < 0) {
            const auto backwards = std::uint64_t(-(step + 1)) + 1;
            if (backwards > base) return STG_E_INVALIDFUNCTION;
            offset_ = base - backwards;
        } else {
            const auto forward = std::uint64_t(step);
            constexpr auto limit = std::uint64_t(std::numeric_limits<std::int64_t>::max());
            if (base > limit || forward > limit - base) return STG_E_INVALIDFUNCTION;
            offset_ = base + forward;
        }
        if (position) position->QuadPart = offset_;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override { return STG_E_ACCESSDENIED; }

    HRESULT STDMETHODCALLTYPE CopyTo(IStream *other, ULARGE_INTEGER bytes, ULARGE_INTEGER *numRead,
                                      ULARGE_INTEGER *numWritten) override {
        if (numRead) numRead->QuadPart = 0;
        if (numWritten) numWritten->QuadPart = 0;
        if (!other || other == this) return STG_E_INVALIDPOINTER;
        std::array<unsigned char, 65536> buffer;
        std::uint64_t read = 0, written = 0;
        while (read < bytes.QuadPart) {
            const auto count = ULONG(std::min<std::uint64_t>(bytes.QuadPart - read, buffer.size()));
            ULONG got = 0;
            const auto hr = Read(buffer.data(), count, &got);
            read += got;
            if (numRead) numRead->QuadPart = read;
            if (FAILED(hr)) return hr;
            if (got) {
                ULONG sent = 0;
                const auto writeStatus = other->Write(buffer.data(), got, &sent);
                written += sent;
                if (numWritten) numWritten->QuadPart = written;
                if (writeStatus != S_OK || sent != got)
                    return FAILED(writeStatus) ? writeStatus : STG_E_WRITEFAULT;
            }
            if (hr == S_FALSE) return S_FALSE;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Commit(DWORD) override { return STG_E_ACCESSDENIED; }
    HRESULT STDMETHODCALLTYPE Revert() override { return STG_E_ACCESSDENIED; }
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return STG_E_INVALIDFUNCTION; }
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return STG_E_INVALIDFUNCTION; }

    HRESULT STDMETHODCALLTYPE Stat(STATSTG *info, DWORD flags) override {
        if (!info) return E_POINTER;
        *info = {};
        if (flags != STATFLAG_DEFAULT && flags != STATFLAG_NONAME) return STG_E_INVALIDFLAG;
        info->type = STGTY_STREAM;
        info->cbSize.QuadPart = source_->size;
        info->grfMode = STGM_READ;
        if (flags == STATFLAG_DEFAULT) {
            const auto length = (source_->name.size() + 1) * sizeof(wchar_t);
            info->pwcsName = static_cast<wchar_t *>(CoTaskMemAlloc(length));
            if (!info->pwcsName) return E_OUTOFMEMORY;
            std::memcpy(info->pwcsName, source_->name.c_str(), length);
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Clone(IStream **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        std::lock_guard lock(mutex_);
        if (reading_) return STG_E_INUSE;
        try { *out = new ReadOnlyStream(source_, offset_); }
        catch (const std::bad_alloc &) { return E_OUTOFMEMORY; }
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    std::recursive_mutex mutex_;
    bool reading_ = false;
    const std::shared_ptr<const Source> source_;
    std::uint64_t offset_ = 0;
};
}

HRESULT createStream(const std::wstring &name, std::uint64_t size, ReadAt read, IStream **out) {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (!read || name.empty() || name.size() >= MAX_PATH ||
        size > std::uint64_t(std::numeric_limits<std::int64_t>::max())) return E_INVALIDARG;
    try {
        *out = new ReadOnlyStream(std::make_shared<Source>(Source{name, size, std::move(read)}));
        return S_OK;
    } catch (const std::bad_alloc &) { return E_OUTOFMEMORY; }
    catch (...) { return E_FAIL; }
}
}
#endif
