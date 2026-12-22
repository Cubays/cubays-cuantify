#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "paint.h"

#include <cstring>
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
using UFontCtorFn = void* (__fastcall*)(void* mem, const void* src);
using FontFn      = void  (__fastcall*)(void* font);
using SetFontFn   = void  (__fastcall*)(void* drawSubobject, void* drawFont);
using DrawTextFn  = void  (__fastcall*)(void* drawSubobject, const char16_t* text, const int32_t* rect, uint32_t align, int32_t hPad);
using MeasureFn   = int32_t (__fastcall*)(void* drawFont, const char16_t* text);

constexpr float kFontSizeMin = 1.0f;       // a size outside these is no font size: the offset or the font is wrong
constexpr float kFontSizeMax = 200.0f;

static_assert(sizeof(NoteFont::mem) == kUFontBytes, "UFont size mismatch");

bool openNoteFontImpl(NoteFont& f)
{
    void* scheme = *static_cast<void* const*>(g_sym.fontManager);
    if (!scheme) return false;
    static int checked = 0; // the font slot: 0 = not yet, 1 = usable, -1 = not usable
    if (checked == 0) {
        const void* vt = *reinterpret_cast<const void* const*>(scheme);
        checked = (vt && isExecutablePtr(reinterpret_cast<const void* const*>(vt)[kVslotSchemeFont])) ? 1 : -1;
    }
    const void* src = checked > 0 ? vcall<const void*>(scheme, kVslotSchemeFont, kNoteNameFontIndex) : nullptr;
    if (!src) return false;
    const float size = field<float>(src, kOffUFontDrawFont);
    if (!(size >= kFontSizeMin && size <= kFontSizeMax)) return false;
    reinterpret_cast<UFontCtorFn>(g_sym.ufontCtor)(f.mem, src);
    f.size = size;
    return true;
}

// The two steps of the label painter 0x2130220 at its end.
void closeNoteFontImpl(NoteFont& f)
{
    reinterpret_cast<FontFn>(g_sym.destroyFont)(f.mem + kOffUFontDrawFont);
    reinterpret_cast<FontFn>(g_sym.ucolorObjDtor)(f.mem);
}

void setClip(const Pass& p, const int32_t rect[4]) { reinterpret_cast<DrawRectFn>(g_sym.setClip)(p.draw, rect); }

// After a fault between the two setClip calls: put the clip of the pass back.
void restoreClipSeh(const Pass& p, const int32_t rect[4])
{
    __try {
        setClip(p, rect);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void setTextColor(const Pass& p, NoteFont& f, const uint16_t rgba16[4])
{
    const int32_t one = 1;
    std::memcpy(f.mem + kOffUFontOwnColor, &one, sizeof one);
    std::memcpy(f.mem + kOffUFontColor, rgba16, 4 * sizeof(uint16_t));
    reinterpret_cast<SetFontFn>(g_sym.setFont)(p.draw, f.mem + kOffUFontDrawFont);
}

void drawTextAt(const Pass& p, const char16_t* text, const PxRect& at, int32_t dx, int32_t dy)
{
    const int32_t rect[4] = { at.l + dx, at.t + dy, at.r + dx, at.b + dy };
    reinterpret_cast<DrawTextFn>(g_sym.drawText)(p.draw, text, rect, kDrawTextLeft, 0);
}

void drawNoteTextImpl(const Pass& p, NoteFont& f, const char16_t* text, const PxRect& note, const PxRect& clip,
                      const uint16_t rgba16[4], const uint16_t* edge16, const int32_t savedClip[4])
{
    const PxRect at = noteNameRect(note);
    const int32_t cut[4] = { clip.l, clip.t, clip.r, clip.b };
    setClip(p, cut);
    if (edge16) {
        setTextColor(p, f, edge16);
        drawTextAt(p, text, at, -1, 0);
        drawTextAt(p, text, at, 1, 0);
        drawTextAt(p, text, at, 0, -1);
        drawTextAt(p, text, at, 0, 1);
    }
    setTextColor(p, f, rgba16);
    drawTextAt(p, text, at, 0, 0);
    setClip(p, savedClip);
}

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

PxRect currentClip(const Pass& p)
{
    int32_t c[4] = { 0, 0, 0, 0 };
    reinterpret_cast<ClipRectFn>(g_sym.getClip)(p.draw, c);
    return PxRect{ c[0], c[1], c[2], c[3] };
}

bool openNoteFont(NoteFont& f)
{
    f.size = 0.0f;
    g_lastFault = 0;
    __try {
        return openNoteFontImpl(f);
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        f.size = 0.0f;
        return false;
    }
}

bool closeNoteFont(NoteFont& f)
{
    if (f.size <= 0.0f) return true;
    f.size = 0.0f;
    g_lastFault = 0;
    __try {
        closeNoteFontImpl(f);
        return true;
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int32_t textWidth(NoteFont& f, const char16_t* text)
{
    g_lastFault = 0;
    __try {
        return reinterpret_cast<MeasureFn>(g_sym.measureText)(f.mem + kOffUFontDrawFont, text);
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool drawNoteText(const Pass& p, NoteFont& f, const char16_t* text, const PxRect& note, const uint16_t rgba16[4],
                  const uint16_t* edge16)
{
    int32_t saved[4] = { 0, 0, 0, 0 };
    bool haveClip = false;
    g_lastFault = 0;
    __try {
        reinterpret_cast<ClipRectFn>(g_sym.getClip)(p.draw, saved);
        haveClip = true;
        PxRect clip;
        if (!noteNameClip(note, PxRect{ saved[0], saved[1], saved[2], saved[3] }, clip)) return true; // nothing of it is visible
        drawNoteTextImpl(p, f, text, note, clip, rgba16, edge16, saved);
        return true;
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        if (haveClip) restoreClipSeh(p, saved);
        return false;
    }
}

} // namespace cuantify::cubase::paint
