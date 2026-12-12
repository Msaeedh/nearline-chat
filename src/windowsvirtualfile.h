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

// Lazily returns one read-only IStream ref to the receiver. The source must
// remain valid independently of the drag UI and must not overwrite data.
// Do not use this object for a move or advertise a physical file path.
using OpenStream = std::function<HRESULT(IStream **)>;
HRESULT create(const std::wstring &name, std::uint64_t size, OpenStream open, IDataObject **out);
}
#endif
