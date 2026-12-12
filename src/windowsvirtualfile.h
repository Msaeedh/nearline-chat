#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objidl.h>
#include <oleidl.h>
#include <cstdint>
#include <functional>
#include <string>

namespace NearlineWindowsVirtualFile {

// Lazily returns one read-only IStream ref to the receiver. The source must
// remain valid independently of the drag UI and must not overwrite data.
// Do not use this object for a move or advertise a physical file path.
using OpenStream = std::function<HRESULT(IStream **)>;
// Build the matched source and data object for a left-button copy gesture.
// Payload extraction is denied before button release and after invalidation.
// Both returned interfaces carry one owned reference.
using IsCurrent = std::function<bool()>;
HRESULT createDrag(const std::wstring &name, std::uint64_t size, OpenStream open,
                   IsCurrent isCurrent, IDataObject **data, IDropSource **source);

HRESULT create(const std::wstring &name, std::uint64_t size, OpenStream open, IDataObject **out);
}
#endif
