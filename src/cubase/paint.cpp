#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "paint.h"

#include "internal.h"

namespace cuantify::cubase::paint {

using namespace detail;
using namespace tp;

namespace {

constexpr uint8_t kSolidPattern = 0;   // GTK::Brush / GTK::Pen pattern argument: solid

using BrushCtorFn = void* (__fastcall*)(void* brush, const uint16_t* rgba16, uint8_t pattern);
using PenCtorFn   = void* (__fastcall*)(void* pen, const uint16_t* rgba16, int32_t width, uint8_t pattern);
using DrawRectFn  = void  (__fastcall*)(void* drawSubobject, const int32_t* rect);
using ClipRectFn  = void  (__fastcall*)(void* drawSubobject, int32_t* rect);

} // namespace

// PortDevice -> PhysicalDevice (virtual base) that owns setFillBrush / setPen, as KeyAndDrumViewerEventImage does.
bool begin(PortDevice* portH, Pass& out)
{
    uint8_t* port = static_cast<uint8_t*>(raw(portH));
    uint8_t* phys = field<uint8_t*>(port, kOffPortDevPhysical);
    if (!phys) return false;
    int32_t vbOff = field<int32_t>(field<uint8_t*>(phys, kOffPhysVbtable), kOffVbtableBase);
    out.device = phys + kOffPhysVbtable + vbOff;
    out.draw   = port + kOffPortDevDraw;
    return true;
}

void fillRect(const Pass& p, const int32_t rect[4], const uint16_t rgba16[4])
{
    alignas(16) unsigned char brush[kBrushBytes] = {};
    reinterpret_cast<BrushCtorFn>(g_sym.brushCtor)(brush, rgba16, kSolidPattern);
    vcall<void>(p.device, kVslotDevSetFillBrush, static_cast<const void*>(brush));
    reinterpret_cast<DrawRectFn>(g_sym.fillRect)(p.draw, rect);
}

// Border exactly as KeyAndDrumViewerEventImage::drawBorder (0x212FE00, rectangular style): clip, pen, frame, restore clip.
void frameRectClipped(const Pass& p, const int32_t clip[4], const int32_t frame[4], const uint16_t rgba16[4], int32_t width)
{
    int32_t savedClip[4] = { 0, 0, 0, 0 };
    reinterpret_cast<ClipRectFn>(g_sym.getClip)(p.draw, savedClip);
    reinterpret_cast<DrawRectFn>(g_sym.setClip)(p.draw, clip);
    alignas(16) unsigned char pen[kPenBytes] = {};
    reinterpret_cast<PenCtorFn>(g_sym.penCtor)(pen, rgba16, width, kSolidPattern);
    vcall<void>(p.device, kVslotDevSetPen, static_cast<const void*>(pen));
    reinterpret_cast<DrawRectFn>(g_sym.frameRect)(p.draw, frame);
    reinterpret_cast<DrawRectFn>(g_sym.setClip)(p.draw, savedClip);
}

} // namespace cuantify::cubase::paint
