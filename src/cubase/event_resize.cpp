#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "event_resize.h"

#include <iterator>
#include "internal.h"

namespace cuantify::cubase::er {

using namespace detail;

namespace {

using SizeEndManipFn = uint8_t (__fastcall*)(void* manip);

Handlers       g_h{};
SizeEndManipFn g_origSizeEnd = nullptr;

uint8_t __fastcall hkSizeEndManip(void* manip) { return g_h.sizeEndManipulation(as<Manip>(manip)); }

} // namespace

void setHandlers(const Handlers& h) { g_h = h; }

namespace original {
uint8_t sizeEndManipulation(Manip* m) { return g_origSizeEnd(raw(m)); }
} // namespace original

} // namespace cuantify::cubase::er

namespace cuantify::cubase::detail {

using namespace er;

const HookBinding kEventResizeHooks[] = {
    { "GSizeManipulator::endManipulation", reinterpret_cast<void*>(&hkSizeEndManip), reinterpret_cast<void**>(&g_origSizeEnd) },
};
const size_t kEventResizeHookCount = std::size(kEventResizeHooks);

bool eventResizeHandlersSet() { return g_h.sizeEndManipulation != nullptr; }

} // namespace cuantify::cubase::detail
