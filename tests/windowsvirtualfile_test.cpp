#include "windowsvirtualfile.h"

#include <windows.h>
#include <ole2.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <array>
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
    OleUninitialize();
    return 0;
}
