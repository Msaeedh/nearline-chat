#include "windowsvirtualfile.h"

#ifdef _WIN32
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <new>
#include <memory>
#include <utility>

namespace NearlineWindowsVirtualFile {
namespace {

bool reserved(std::wstring base) {
    for (auto &ch : base) if (ch >= L'a' && ch <= L'z') ch = wchar_t(ch - L'a' + L'A');
    while (!base.empty() && base.back() == L' ') base.pop_back();
    if (base == L"CON" || base == L"PRN" || base == L"NUL" || base == L"AUX"
        || base == L"CONIN$" || base == L"CONOUT$") return true;
    if (base.size() != 4 || (base.compare(0, 3, L"COM") != 0 && base.compare(0, 3, L"LPT") != 0)) return false;
    const auto suffix = base.back();
    return (suffix >= L'1' && suffix <= L'9') || suffix == 0x00b9 || suffix == 0x00b2 || suffix == 0x00b3;
}

bool validLeaf(const std::wstring &name) {
    if (name.empty() || name.size() >= MAX_PATH || name == L"." || name == L".."
        || name.back() == L'.' || name.back() == L' ' ||
        name.find_first_of(L"<>:\"/\\|?*") != std::wstring::npos) return false;
    for (const auto ch : name) if (ch < 32) return false;
    return !reserved(name.substr(0, name.find(L'.')));
}

struct Formats {
    CLIPFORMAT descriptor = CLIPFORMAT(RegisterClipboardFormatW(L"FileGroupDescriptorW"));
    CLIPFORMAT contents = CLIPFORMAT(RegisterClipboardFormatW(L"FileContents"));
    CLIPFORMAT preferred = CLIPFORMAT(RegisterClipboardFormatW(L"Preferred DropEffect"));
    bool valid() const { return descriptor && contents && preferred; }
};

HRESULT allocateMedium(const void *src, SIZE_T length, STGMEDIUM *medium) {
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, length);
    if (!memory) return E_OUTOFMEMORY;
    void *view = GlobalLock(memory);
    if (!view) { GlobalFree(memory); return E_OUTOFMEMORY; }
    std::memcpy(view, src, length);
    GlobalUnlock(memory);
    medium->tymed = TYMED_HGLOBAL;
    medium->hGlobal = memory;
    return S_OK;
}

struct DragGate {
    explicit DragGate(IsCurrent current) : isCurrent(std::move(current)) {}
    enum class State { Dragging, Released, Canceled };
    std::atomic<State> state{State::Dragging};
    const IsCurrent isCurrent;

    bool valid() noexcept {
        if (state.load() == State::Canceled) return false;
        try {
            if (isCurrent()) return state.load() != State::Canceled;
        } catch (...) {}
        state.store(State::Canceled);
        return false;
    }
};

class CopyDropSource final : public IDropSource {
public:
    explicit CopyDropSource(std::shared_ptr<DragGate> gate) : gate_(std::move(gate)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (!IsEqualIID(id, IID_IUnknown) && !IsEqualIID(id, IID_IDropSource)) return E_NOINTERFACE;
        *out = static_cast<IDropSource *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto count = --refs_;
        if (!count) delete this;
        return count;
    }
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override {
        if (escape || (keys & (MK_RBUTTON | MK_MBUTTON | MK_XBUTTON1 | MK_XBUTTON2)) || !gate_->valid()) {
            gate_->state.store(DragGate::State::Canceled);
            return DRAGDROP_S_CANCEL;
        }
        if (keys & MK_LBUTTON) return S_OK;
        auto expected = DragGate::State::Dragging;
        if (gate_->state.compare_exchange_strong(expected, DragGate::State::Released)
            || expected == DragGate::State::Released) return DRAGDROP_S_DROP;
        return DRAGDROP_S_CANCEL;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }

private:
    std::atomic<ULONG> refs_{1};
    const std::shared_ptr<DragGate> gate_;
};

class DataObject final : public IDataObject {
public:
    DataObject(std::wstring name, std::uint64_t bytes, OpenStream open, Formats formats)
        : leaf_(std::move(name)), size_(bytes), open_(std::move(open)), formats_(formats) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (!IsEqualIID(id, IID_IUnknown) && !IsEqualIID(id, IID_IDataObject)) return E_NOINTERFACE;
        *out = static_cast<IDataObject *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto count = --refs_;
        if (!count) delete this;
        return count;
    }

    HRESULT STDMETHODCALLTYPE GetData(FORMATETC *format, STGMEDIUM *out) override {
        if (!out) return E_POINTER;
        *out = {};
        const auto kind = QueryGetData(format);
        if (FAILED(kind)) return kind;
        if (format->cfFormat == formats_.descriptor) {
            FILEGROUPDESCRIPTORW group{};
            group.cItems = 1;
            auto &item = group.fgd[0];
            item.dwFlags = FD_FILESIZE | FD_ATTRIBUTES | FD_PROGRESSUI | FD_UNICODE;
            item.dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
            item.nFileSizeHigh = DWORD(size_ >> 32);
            item.nFileSizeLow = DWORD(size_ & 0xffffffffULL);
            std::copy(leaf_.cbegin(), leaf_.cend(), item.cFileName);
            return allocateMedium(&group, sizeof(group), out);
        }
        if (format->cfFormat == formats_.preferred) {
            const DWORD effect = DROPEFFECT_COPY;
            return allocateMedium(&effect, sizeof(effect), out);
        }
        if (format->lindex != 0) return DV_E_LINDEX;
        IStream *stream = nullptr;
        HRESULT result = E_FAIL;
        try { result = open_(&stream); }
        catch (...) { result = E_FAIL; }
        if (result != S_OK || !stream) {
            if (stream) stream->Release();
            return FAILED(result) ? result : E_FAIL;
        }
        out->tymed = TYMED_ISTREAM;
        out->pstm = stream;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC *format) override {
        if (!format) return E_POINTER;
        if (format->ptd) return DV_E_DVTARGETDEVICE;
        if (format->dwAspect != DVASPECT_CONTENT) return DV_E_DVASPECT;
        if (format->cfFormat == formats_.contents) {
            if (format->lindex != -1 && format->lindex != 0) return DV_E_LINDEX;
            return (format->tymed & TYMED_ISTREAM) ? S_OK : DV_E_TYMED;
        }
        if (format->cfFormat == formats_.descriptor || format->cfFormat == formats_.preferred) {
            if (format->lindex != -1) return DV_E_LINDEX;
            return (format->tymed & TYMED_HGLOBAL) ? S_OK : DV_E_TYMED;
        }
        return DV_E_FORMATETC;
    }

    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC *, STGMEDIUM *) override { return DATA_E_FORMATETC; }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC *input, FORMATETC *out) override {
        if (!input || !out) return E_POINTER;
        *out = *input;
        out->ptd = nullptr;
        return DATA_S_SAMEFORMATETC;
    }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC *, STGMEDIUM *, BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction, IEnumFORMATETC **out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (direction != DATADIR_GET) return E_NOTIMPL;
        FORMATETC formats[] = {{formats_.descriptor, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL},
            {formats_.contents, nullptr, DVASPECT_CONTENT, 0, TYMED_ISTREAM},
            {formats_.preferred, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}};
        return SHCreateStdEnumFmtEtc(3, formats, out);
    }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC *, DWORD, IAdviseSink *, DWORD *) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA **out) override {
        if (out) *out = nullptr;
        return OLE_E_ADVISENOTSUPPORTED;
    }

private:
    std::atomic<ULONG> refs_{1};
    const std::wstring leaf_;
    const std::uint64_t size_;
    const OpenStream open_;
    const Formats formats_;
};
}

HRESULT create(const std::wstring &name, std::uint64_t size, OpenStream open, IDataObject **out) {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (!open) return E_INVALIDARG;
    try {
        if (!validLeaf(name)) return E_INVALIDARG;
        const Formats formats;
        if (!formats.valid()) return E_FAIL;
        *out = new DataObject(name, size, std::move(open), formats);
        return S_OK;
    } catch (const std::bad_alloc &) { return E_OUTOFMEMORY; }
    catch (...) { return E_FAIL; }
}
HRESULT createDrag(const std::wstring &name, std::uint64_t size, OpenStream open,
                   IsCurrent isCurrent, IDataObject **data, IDropSource **source) {
    if (data) *data = nullptr;
    if (source) *source = nullptr;
    if (!data || !source) return E_POINTER;
    if (!open || !isCurrent) return E_INVALIDARG;
    try {
        auto gate = std::make_shared<DragGate>(std::move(isCurrent));
        if (!gate->valid()) return STG_E_REVERTED;
        OpenStream guarded = [gate, open = std::move(open)](IStream **stream) {
            if (!gate->valid()) return STG_E_REVERTED;
            if (gate->state.load() != DragGate::State::Released) return E_PENDING;
            return open(stream);
        };
        auto *dropSource = new CopyDropSource(gate);
        const auto result = create(name, size, std::move(guarded), data);
        if (FAILED(result)) { dropSource->Release(); return result; }
        *source = dropSource;
        return S_OK;
    } catch (const std::bad_alloc &) { return E_OUTOFMEMORY; }
    catch (...) { return E_FAIL; }
}

}
#endif
