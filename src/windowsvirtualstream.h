#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objidl.h>
#include <cstdint>
#include <functional>
#include <string>

namespace NearlineWindowsVirtualFile {

// Read at most 'want' bytes at the given offset. A healthy provider must fill
// that range up to the pinned file size. Use STG_E_REVERTED if the device or
// permission is no longer available. May be called on a COM worker thread.
using ReadAt = std::function<HRESULT(std::uint64_t offset, void *buffer, ULONG want, ULONG *read)>;

HRESULT createStream(const std::wstring &name, std::uint64_t size, ReadAt read, IStream **out);
}
#endif
