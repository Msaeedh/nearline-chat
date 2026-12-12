#include "windowsvirtualfile.h"
#include "windowsvirtualstream.h"

#include <windows.h>
#include <ole2.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <algorithm>
#include <array>
#include <limits>
#include <cstdio>
#include <cwchar>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "Virtual-file check %d: %s\n", __LINE__, #test); return 1; } } while (false)

int main() {
    CHECK(SUCCEEDED(OleInitialize(nullptr)));
    using namespace NearlineWindowsVirtualFile;
    IDataObject *data = nullptr;
    int opened = 0;
    bool available = true;
    const auto source = [&](IStream **stream) {
        ++opened;
        if (!available) return STG_E_REVERTED;
        constexpr BYTE bytes[]{0x4e, 0x65, 0x61, 0x72};
        *stream = SHCreateMemStream(bytes, sizeof(bytes));
        return *stream ? S_OK : E_OUTOFMEMORY;
    };
    CHECK(create(L"..\\outside", 4, source, &data) == E_INVALIDARG && !data);
    CHECK(create(L"..", 4, source, &data) == E_INVALIDARG && !data);
    CHECK(create(L"COM\u00b9.txt", 4, source, &data) == E_INVALIDARG && !data);
    CHECK(create(L"nul .txt", 4, source, &data) == E_INVALIDARG && !data);
    CHECK(create(L"name.txt:stream", 4, source, &data) == E_INVALIDARG && !data);
    CHECK(create(std::wstring(260, L'x'), 4, source, &data) == E_INVALIDARG && !data);
    constexpr std::uint64_t size = (5ULL << 30) + 71;
    constexpr auto file = L"\u06af\u0632\u0627\u0631\u0634.zip";
    CHECK(create(file, size, source, &data) == S_OK && data && opened == 0);
    IEnumFORMATETC *enumerator = nullptr;
    CHECK(data->EnumFormatEtc(DATADIR_GET, &enumerator) == S_OK && enumerator);
    FORMATETC items[3]{};
    ULONG fetched = 0;
    CHECK(enumerator->Next(3, items, &fetched) == S_OK && fetched == 3);
    enumerator->Release();
    CHECK(items[0].cfFormat == RegisterClipboardFormatW(L"FileGroupDescriptorW"));
    CHECK(items[1].cfFormat == RegisterClipboardFormatW(L"FileContents") && items[1].lindex == 0);
    CHECK(items[2].cfFormat == RegisterClipboardFormatW(L"Preferred DropEffect"));

    STGMEDIUM medium{};
    CHECK(data->GetData(&items[0], &medium) == S_OK && medium.tymed == TYMED_HGLOBAL);
    const auto *meta = static_cast<const FILEGROUPDESCRIPTORW *>(GlobalLock(medium.hGlobal));
    CHECK(meta && meta->cItems == 1 && std::wcscmp(meta->fgd[0].cFileName, file) == 0);
    CHECK((std::uint64_t(meta->fgd[0].nFileSizeHigh) << 32 | meta->fgd[0].nFileSizeLow) == size);
    GlobalUnlock(medium.hGlobal);
    ReleaseStgMedium(&medium);
    CHECK(data->GetData(&items[2], &medium) == S_OK);
    const auto *effect = static_cast<const DWORD *>(GlobalLock(medium.hGlobal));
    CHECK(effect && *effect == DROPEFFECT_COPY);
    GlobalUnlock(medium.hGlobal);
    ReleaseStgMedium(&medium);
    FORMATETC unwanted{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    CHECK(data->QueryGetData(&unwanted) == DV_E_FORMATETC && opened == 0);
    auto contents = items[1];
    contents.lindex = -1;
    CHECK(data->QueryGetData(&contents) == S_OK);
    CHECK(data->GetData(&contents, &medium) == DV_E_LINDEX && opened == 0);
    contents.lindex = 1;
    CHECK(data->GetData(&contents, &medium) == DV_E_LINDEX && opened == 0);
    contents.lindex = 0;
    contents.tymed = TYMED_HGLOBAL;
    CHECK(data->GetData(&contents, &medium) == DV_E_TYMED && opened == 0);
    contents.tymed = TYMED_ISTREAM;
    CHECK(data->GetData(&contents, &medium) == S_OK && medium.tymed == TYMED_ISTREAM && opened == 1);
    std::array<char, 4> bytes{};
    ULONG nread = 0;
    CHECK(medium.pstm->Read(bytes.data(), ULONG(bytes.size()), &nread) == S_OK && nread == bytes.size());
    CHECK((bytes == std::array<char, 4>{'N', 'e', 'a', 'r'}));
    ReleaseStgMedium(&medium);
    available = false;
    CHECK(data->GetData(&contents, &medium) == STG_E_REVERTED && medium.tymed == TYMED_NULL && opened == 2);
    data->Release();

    // A target may ask for metadata on hover, but must not start a copy
    // until left-button release. Cancel and invalidation never open it.
    IDropSource *drag = nullptr;
    available = true;
    opened = 0;
    CHECK(createDrag(file, 4, source, [&] { return available; }, &data, &drag) == S_OK);
    CHECK(drag->QueryContinueDrag(FALSE, MK_LBUTTON) == S_OK);
    CHECK(data->GetData(&items[0], &medium) == S_OK && opened == 0);
    ReleaseStgMedium(&medium);
    CHECK(data->GetData(&contents, &medium) == E_PENDING && opened == 0);
    CHECK(drag->QueryContinueDrag(TRUE, 0) == DRAGDROP_S_CANCEL);
    CHECK(drag->QueryContinueDrag(FALSE, 0) == DRAGDROP_S_CANCEL);
    CHECK(data->GetData(&contents, &medium) == STG_E_REVERTED && opened == 0);
    drag->Release();
    data->Release();

    CHECK(createDrag(file, 4, source, [&] { return available; }, &data, &drag) == S_OK);
    CHECK(drag->QueryContinueDrag(FALSE, MK_LBUTTON | MK_RBUTTON) == DRAGDROP_S_CANCEL);
    CHECK(data->GetData(&contents, &medium) == STG_E_REVERTED && opened == 0);
    drag->Release();
    data->Release();

    CHECK(createDrag(file, 4, source, [&] { return available; }, &data, &drag) == S_OK);
    CHECK(drag->QueryContinueDrag(FALSE, 0) == DRAGDROP_S_DROP);
    CHECK(data->GetData(&contents, &medium) == S_OK && opened == 1);
    ReleaseStgMedium(&medium);
    available = false;
    CHECK(data->GetData(&contents, &medium) == STG_E_REVERTED && opened == 1);
    drag->Release();
    data->Release();
    CHECK(createDrag(file, 4, source, [&] { return available; }, &data, &drag) == STG_E_REVERTED);
    CHECK(!data && !drag);

    // A logical >5 GiB file needs no allocation. Read across a >4 GiB
    // offset, clone the cursor, and check cancellation and bounded CopyTo.
    IStream *stream = nullptr;
    ULONG largestRequest = 0;
    available = true;
    const auto readAt = [&](std::uint64_t at, void *target, ULONG count, ULONG *out) -> HRESULT {
        *out = 0;
        if (!available) return STG_E_REVERTED;
        largestRequest = std::max(largestRequest, count);
        auto *payload = static_cast<unsigned char *>(target);
        for (ULONG i = 0; i < count; ++i) payload[i] = static_cast<unsigned char>((at + i) % 251);
        *out = count;
        return S_OK;
    };
    CHECK(createStream(file, size, readAt, &stream) == S_OK && stream != nullptr);
    STATSTG stat{};
    CHECK(stream->Stat(&stat, STATFLAG_DEFAULT) == S_OK && stat.cbSize.QuadPart == size &&
          stat.pwcsName && std::wcscmp(stat.pwcsName, file) == 0);
    CoTaskMemFree(stat.pwcsName);
    LARGE_INTEGER where{};
    where.QuadPart = (4LL << 30) + 77;
    CHECK(stream->Seek(where, STREAM_SEEK_SET, nullptr) == S_OK);
    IStream *clone = nullptr;
    CHECK(stream->Clone(&clone) == S_OK && clone != nullptr);
    std::array<unsigned char, 140000> longBuffer{};
    CHECK(stream->Read(longBuffer.data(), ULONG(longBuffer.size()), &nread) == S_OK && nread == longBuffer.size());
    CHECK(longBuffer[0] == where.QuadPart % 251 && longBuffer[139999] == (where.QuadPart + 139999) % 251);
    CHECK(largestRequest <= 65536);
    CHECK(clone->Read(bytes.data(), ULONG(bytes.size()), &nread) == S_OK &&
          static_cast<unsigned char>(bytes[0]) == longBuffer[0]);
    CHECK(stream->Write(bytes.data(), 1, &nread) == STG_E_ACCESSDENIED && nread == 0);
    where.QuadPart = std::numeric_limits<std::int64_t>::min();
    CHECK(stream->Seek(where, STREAM_SEEK_CUR, nullptr) == STG_E_INVALIDFUNCTION);
    where.QuadPart = -3;
    CHECK(clone->Seek(where, STREAM_SEEK_END, nullptr) == S_OK);
    IStream *sink = SHCreateMemStream(nullptr, 0);
    CHECK(sink);
    ULARGE_INTEGER count{}, read{}, written{};
    count.QuadPart = 4;
    CHECK(clone->CopyTo(sink, count, &read, &written) == S_FALSE && read.QuadPart == 3 && written.QuadPart == 3);
    sink->Release();
    available = false;
    CHECK(stream->Read(bytes.data(), ULONG(bytes.size()), &nread) == STG_E_REVERTED && nread == 0);
    clone->Release();
    stream->Release();
    IStream *reentrant = nullptr;
    HRESULT nested = S_OK;
    CHECK(createStream(L"reentrant.bin", 1, [&](std::uint64_t, void *target, ULONG amount, ULONG *out) {
        LARGE_INTEGER zero{};
        nested = reentrant->Seek(zero, STREAM_SEEK_SET, nullptr);
        static_cast<char *>(target)[0] = 'a';
        *out = amount;
        return S_OK;
    }, &reentrant) == S_OK);
    CHECK(reentrant->Read(bytes.data(), 1, &nread) == S_OK && nested == STG_E_INUSE);
    reentrant->Release();
    OleUninitialize();
    return 0;
}
