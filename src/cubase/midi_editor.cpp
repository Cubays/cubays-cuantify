#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "midi_editor.h"

#include <cstring>
#include <iterator>
#include <new>
#include "events.h"
#include "internal.h"

namespace cuantify::cubase::me {

using namespace detail;
using namespace tp;

namespace {

constexpr int32_t  kScratchPitch    = 60;   // same arguments pattern as MidiNoteInsertionManipulator::insertNote
constexpr int32_t  kScratchVelocity = 100;
constexpr uint32_t kSnapPosFlags    = 1;    // MEventViewer::snapPos flags the stock mouse-down passes
constexpr uint8_t  kCtxAtPointExact = 1;    // last argument of the context-at-point slot

using PixelToTimeFn   = uint8_t (__fastcall*)(void* timeScale, int32_t pixelX, void* outTimePos);
using TimeToPixelFn   = uint8_t (__fastcall*)(void* timeScale, const void* timePos, int32_t* outPixelX);
using GetEventColorFn = const void* (__fastcall*)(void* viewer, void* note, void* editCtx);
using NoteCtorFn      = void*   (__fastcall*)(void* mem, int32_t pitch, int32_t velocity);
using NoteLabelFn     = void*   (__fastcall*)(void* image, void* outString, void* note, void* editCtx);
using StringDtorFn    = void    (__fastcall*)(void* string);

using MouseMoveFn  = uint8_t (__fastcall*)(void* viewer, const int32_t* ptXY);
using MouseDownFn  = uint8_t (__fastcall*)(void* viewer, const int32_t* ptXY);
using MouseLeaveFn = uint8_t (__fastcall*)(void* viewer, void* arg);
using SetToolFn    = void    (__fastcall*)(void* viewer, void* tool);
using ViewerDtorFn = void*   (__fastcall*)(void* viewer, uint32_t flags);
using DrawEventsFn = void    (__fastcall*)(void* viewer, void* portDevice, const int32_t* dirtyRect);
// GViewer::onKeyDown / onKeyUp (shared base): the return value is passed through whole (void / bool / pointer alike).
using ViewerKeyFn  = uint64_t(__fastcall*)(void* view, const int16_t* keyEvent);

Handlers g_h{};

MouseMoveFn  g_origMouseMove  = nullptr;
MouseDownFn  g_origMouseDown  = nullptr;
MouseLeaveFn g_origMouseLeave = nullptr;
SetToolFn    g_origSetTool    = nullptr;
ViewerDtorFn g_origViewerDtor = nullptr;
DrawEventsFn g_origDrawEvents = nullptr;
ViewerKeyFn  g_origKeyDown    = nullptr;
ViewerKeyFn  g_origKeyUp      = nullptr;

uint8_t __fastcall hkMouseMove(void* viewer, const int32_t* ptXY) { return g_h.mouseMove(as<Viewer>(viewer), ptXY); }
uint8_t __fastcall hkMouseLeave(void* viewer, void* arg) { return g_h.mouseLeave(as<Viewer>(viewer), as<Object>(arg)); }
uint8_t __fastcall hkMouseDown(void* viewer, const int32_t* ptXY) { return g_h.mouseDown(as<Viewer>(viewer), ptXY); }
void __fastcall hkSetTool(void* viewer, void* tool) { g_h.setTool(as<Object>(viewer), as<Tool>(tool)); }
void* __fastcall hkViewerDtor(void* viewer, uint32_t flags) { return g_h.viewerDtor(as<Viewer>(viewer), flags); }
void __fastcall hkDrawEvents(void* viewer, void* portDevice, const int32_t* dirtyRect)
{
    g_h.drawEvents(as<Viewer>(viewer), as<PortDevice>(portDevice), dirtyRect);
}
uint64_t __fastcall hkViewerKeyDown(void* view, const int16_t* keyEvent) { return g_h.keyDown(as<Object>(view), keyEvent); }
uint64_t __fastcall hkViewerKeyUp(void* view, const int16_t* keyEvent) { return g_h.keyUp(as<Object>(view), keyEvent); }

void* g_scratchNote   = nullptr; // one MMidiNote that is never inserted anywhere, used for colour and geometry probes
bool  g_scratchFailed = false;

inline void* viewerRaw(Viewer* v) { return raw(v); }

bool createScratchNoteImpl(void* mem)
{
    reinterpret_cast<NoteCtorFn>(g_sym.noteCtor)(mem, kScratchPitch, kScratchVelocity);
    return isTypeOf(mem, "MMidiNote") && ev::notePitch(as<Note>(mem)) == kScratchPitch;
}

bool createScratchNoteSeh(void* mem)
{
    __try {
        return createScratchNoteImpl(mem);
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void prepareScratchNote(const NoteProbe& p)
{
    Note* n = as<Note>(g_scratchNote);
    ev::setNotePitch(n, p.pitch);
    ev::setNoteVelocity(n, p.velocity);
    ev::setNoteStart(n, p.start);
    ev::setNoteLength(n, p.length);
}

bool scratchReadbackImpl(ScratchReadback& r)
{
    NoteProbe p;
    p.pitch    = 72;
    p.velocity = 33;
    p.start    = 123.5;
    p.length   = 7.25;
    prepareScratchNote(p);
    Note* n = as<Note>(g_scratchNote);
    r.pitch    = ev::notePitch(n);
    r.velocity = ev::noteVelocity(n);
    r.start    = ev::noteStart(n);
    r.length   = ev::noteLength(n);
    return true;
}

bool noteColorImpl(NoteProbe& p)
{
    prepareScratchNote(p);
    const void* uc = reinterpret_cast<GetEventColorFn>(g_sym.getEventColor)(raw(p.viewer), g_scratchNote, raw(p.ctx));
    if (!uc) return false;
    std::memcpy(p.color, static_cast<const char*>(uc) + kOffUColorValue, sizeof p.color);
    return true;
}

bool cubaseRectImpl(NoteProbe& p)
{
    prepareScratchNote(p);
    return vcall<uint8_t>(raw(p.viewer), kVslotViewerGetEventRect, g_scratchNote, raw(p.ctx), static_cast<int32_t*>(p.rect)) != 0;
}

bool noteNameImpl(NoteProbe& p, char16_t (&out)[kNoteNameChars])
{
    void* image = field<void*>(raw(p.viewer), kOffViewerEventImage);
    if (!image) return false;
    prepareScratchNote(p);
    alignas(16) unsigned char str[kStringBytes] = {};
    reinterpret_cast<NoteLabelFn>(g_sym.noteLabel)(image, str, g_scratchNote, raw(p.ctx));

    static int checked = 0; // the string's text slot: 0 = not yet, 1 = usable, -1 = not usable
    if (checked == 0) {
        const void* vt = *reinterpret_cast<const void* const*>(str);
        checked = (vt && isExecutablePtr(reinterpret_cast<const void* const*>(vt)[kVslotStringText])) ? 1 : -1;
    }
    const char16_t* text = checked > 0 ? vcall<const char16_t*>(str, kVslotStringText) : nullptr;
    size_t n = 0;
    for (; text && text[n] && n + 1 < kNoteNameChars; ++n) out[n] = text[n];
    out[n] = 0;
    reinterpret_cast<StringDtorFn>(g_sym.stringDtor)(str);
    return text != nullptr;
}

constexpr uint8_t kPreferDown = 0;   // only read for delta 0

void scaleSnapFault(const char* what)
{
    g_scaleSlotsOk = false;
    g_host->log(g_host, CU_LOG_ERROR, "group stamps do not follow Snap Pitch Editing for this session: exception 0x%08lX in %s",
                static_cast<unsigned long>(g_lastFault), what);
}

} // namespace

// --- viewer state ---
bool isKeyEditor(Viewer* v) { return isTypeOf(viewerRaw(v), "PKeyEditViewer"); }

bool noteExpressionActive(Viewer* v)
{
    void* sna = field<void*>(viewerRaw(v), kOffViewerSnaLayer);
    return sna && vcall<uint8_t>(sna, kVslotSnaIsActive) != 0;
}

Tool* currentTool(Viewer* v) { return as<Tool>(vcall<void*>(viewerRaw(v), kVslotViewerGetTool)); }
bool isDrawTool(Tool* t) { return isTypeOf(raw(t), "GDrawTool"); }
bool isSelectTool(Tool* t) { return isTypeOf(raw(t), "GSelectTool"); }

double verticalZoom(Viewer* v)
{
    void* z = vcall<void*>(viewerRaw(v), kVslotViewerVZoom);
    return z ? vcall<double>(z, kVslotZoomGetValue) : 1.0;
}

bool keyboardFolded(Viewer* v)
{
    void* fold = field<void*>(viewerRaw(v), kOffViewerFoldModel);
    return fold && field<int32_t>(fold, kOffFoldModelActive) != 0;
}

// Same test as MidiViewerAdapter (0x21666D0): the viewer shows transposed pitches.
bool transposeDisplayActive(Viewer* v)
{
    uint32_t flags = field<uint32_t>(viewerRaw(v), kOffViewerFlags);
    if ((flags & kViewerFlagTranspose) != 0) return true;
    const uint8_t* flag = static_cast<const uint8_t*>(g_sym.transposeFlag);
    return flag && (*flag & 1u) != 0;
}

// Number of edit contexts (parts) the viewer shows. The list is an embedded member object at viewer + 0x140
// (not a base class, so no RTTI vtable to verify at start): its slot is checked once, on first use.
int32_t contextCount(Viewer* v)
{
    static int checked = 0; // 0 = not yet, 1 = usable, -1 = not usable
    void* list = subobject(viewerRaw(v), kOffViewerCtxList);
    if (checked == 0) {
        const void* vt = *reinterpret_cast<const void* const*>(list);
        checked = (vt && isExecutablePtr(reinterpret_cast<const void* const*>(vt)[kVslotCtxListCount])) ? 1 : -1;
        if (checked < 0) g_host->log(g_host, CU_LOG_WARN, "ghost: viewer context list at +0x%zX looks wrong; assuming one part", kOffViewerCtxList);
    }
    return checked > 0 ? vcall<int32_t>(list, kVslotCtxListCount) : 1;
}

// --- geometry ---
TimeScale* timeScale(Viewer* v) { return as<TimeScale>(vcall<void*>(viewerRaw(v), kVslotViewerTimeScale)); }

bool pixelToTime(TimeScale* s, int32_t x, double& outProjTime)
{
    TimePos raw_;
    if (!reinterpret_cast<PixelToTimeFn>(g_sym.pixelToTime)(raw(s), x, raw_.buf)) return false;
    outProjTime = raw_.value();
    return true;
}

bool hitTestNote(Viewer* v, const int32_t* ptXY)
{
    void* hitEvent = nullptr;
    void* hitCtx   = nullptr;
    return vcall<uint8_t>(viewerRaw(v), kVslotViewerHitTestEvent, ptXY, &hitEvent, &hitCtx) != 0;
}

Note* noteAt(Viewer* v, const int32_t* ptXY)
{
    void* hitEvent = nullptr;
    void* hitCtx   = nullptr;
    if (!vcall<uint8_t>(viewerRaw(v), kVslotViewerHitTestEvent, ptXY, &hitEvent, &hitCtx)) return nullptr;
    return (hitEvent && isTypeOf(hitEvent, "MMidiNote")) ? as<Note>(hitEvent) : nullptr;
}

EditCtx* contextAtPoint(Viewer* v, double rawTime, int32_t rowPitch)
{
    return as<EditCtx>(vcall<void*>(viewerRaw(v), kVslotViewerCtxAtPoint, static_cast<void*>(nullptr), rawTime, rowPitch,
                                    kCtxAtPointExact));
}

int32_t yToPitch(Viewer* v, int32_t y) { return vcall<int32_t>(viewerRaw(v), kVslotViewerYToPitchRaw, y); }

int32_t yToPitchSnapped(Viewer* v, int32_t y, double projTime)
{
    return vcall<int32_t>(viewerRaw(v), kVslotViewerYToPitchSnap, y, projTime);
}

int32_t pitchBottomY(Viewer* v, int32_t displayPitch)
{
    return vcall<int32_t>(viewerRaw(v), kVslotViewerPitchBottomY, displayPitch);
}

double snapPosition(Viewer* v, double rawTime, int32_t y)
{
    return vcall<double>(viewerRaw(v), kVslotViewerSnapPos, rawTime, y, viewerRaw(v), kSnapPosFlags);
}

int32_t transposeOffset(Viewer* v, EditCtx* ctx, double projTime)
{
    TimePos tp(projTime);
    return vcall<int32_t>(viewerRaw(v), kVslotViewerTransposeOffset, static_cast<const void*>(tp.buf), raw(ctx));
}

bool scaleSnapOn(Viewer* v)
{
    if (!g_scaleSlotsOk) return false;
    __try {
        return vcall<uint8_t>(raw(v), kVslotViewerScaleSnapOn) != 0;
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        scaleSnapFault("the Snap Pitch Editing switch");
        return false;
    }
}

bool scaleSnapPitch(Viewer* v, int32_t& pitch, double projTime, int32_t delta)
{
    if (!g_scaleSlotsOk) return false;
    __try {
        return vcall<uint8_t>(raw(v), kVslotViewerScaleSnapPitch, &pitch, projTime, delta, kPreferDown) != 0;
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        scaleSnapFault("the Snap Pitch Editing snap");
        return false;
    }
}

void invalidate(Viewer* v, const PxRect& u)
{
    int32_t r[4] = { u.l, u.t, u.r, u.b };
    vcall<void>(viewerRaw(v), kVslotViewerInvalidRect, static_cast<const int32_t*>(r));
}

// Pixel rectangle of every ghost note at the viewer's current zoom / scroll (view coordinates, as invalidRect).
bool noteRects(Viewer* v, const std::vector<GhostNote>& notes, std::vector<PxRect>& out)
{
    out.clear();
    void* scale = raw(timeScale(v));
    if (!scale) return false;
    int32_t rowH = keyRowHeight(verticalZoom(v));
    out.reserve(notes.size());
    for (const auto& n : notes) {
        TimePos a(n.projStart);
        TimePos b(n.projEnd);
        int32_t l = 0, r = 0;
        reinterpret_cast<TimeToPixelFn>(g_sym.timeToPixel)(scale, a.buf, &l);
        reinterpret_cast<TimeToPixelFn>(g_sym.timeToPixel)(scale, b.buf, &r);
        int32_t bottom = pitchBottomY(v, n.displayPitch);
        out.push_back(ghostRect(l, r, bottom, rowH));
    }
    return !out.empty();
}

bool drawsRectangularNotes(Viewer* v)
{
    void* image = field<void*>(viewerRaw(v), kOffViewerEventImage);
    return image && field<uint32_t>(image, kOffEventImageStyle) < kEventImageRectStyles;
}

bool notesAreNamed(Viewer* v)
{
    void* image = field<void*>(viewerRaw(v), kOffViewerEventImage);
    return image && field<uint32_t>(image, kOffEventImageStyle) == kEventImageNamedStyle;
}

// --- scratch note ---
// The scratch note lives for the rest of the process (Cubase memory model: the note is ref-counted and
// nothing ever references it, so there is nothing to release; the block is never freed).
bool ensureScratchNote()
{
    if (g_scratchNote) return true;
    if (g_scratchFailed) return false;
    // Same CRT heap Cubase uses (dynamic ucrt): were Cubase ever to release the note, its free() is valid.
    void* mem = ::operator new(kScratchNoteBytes, std::nothrow);
    if (!mem) {
        g_scratchFailed = true;
        g_host->log(g_host, CU_LOG_ERROR, "ghost off: scratch note allocation failed");
        return false;
    }
    std::memset(mem, 0, kScratchNoteBytes);
    if (!createScratchNoteSeh(mem)) {
        g_scratchFailed = true;
        g_host->log(g_host, CU_LOG_ERROR, "ghost off: scratch MMidiNote construction failed (exception 0x%08lX)",
                    static_cast<unsigned long>(g_lastFault));
        return false;
    }
    g_scratchNote = mem;
    g_host->log(g_host, CU_LOG_INFO, "ghost: scratch MMidiNote ready (%p, pitch=%d velocity=%d)",
                mem, ev::notePitch(as<Note>(mem)), ev::noteVelocity(as<Note>(mem)));
    return true;
}

bool scratchReadback(ScratchReadback& r)
{
    __try {
        return scratchReadbackImpl(r);
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int transposeFlagForLog()
{
    const uint8_t* flag = static_cast<const uint8_t*>(g_sym.transposeFlag);
    return flag ? static_cast<int>(*flag & 1u) : -1;
}

// Cubase's own colour for this note in the viewer's current Event Color mode (copied at once: the
// returned UColor is a shared static that the next call overwrites).
bool noteColor(NoteProbe& p)
{
    __try {
        return noteColorImpl(p);
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool noteName(NoteProbe& p, char16_t (&out)[kNoteNameChars])
{
    out[0] = 0;
    g_lastFault = 0;
    __try {
        return noteNameImpl(p, out);
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        out[0] = 0;
        return false;
    }
}

// Diagnostic only: the rectangle Cubase itself would give the note (PKeyEditViewer::getEventRect).
bool cubaseNoteRect(NoteProbe& p)
{
    __try {
        return cubaseRectImpl(p);
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// --- hooks ---
void setHandlers(const Handlers& h) { g_h = h; }

namespace original {
uint8_t mouseMove(Viewer* v, const int32_t* ptXY) { return g_origMouseMove(raw(v), ptXY); }
uint8_t mouseLeave(Viewer* v, Object* arg) { return g_origMouseLeave(raw(v), raw(arg)); }
uint8_t mouseDown(Viewer* v, const int32_t* ptXY) { return g_origMouseDown(raw(v), ptXY); }
void setTool(Object* view, Tool* tool) { g_origSetTool(raw(view), raw(tool)); }
void* viewerDtor(Viewer* v, uint32_t flags) { return g_origViewerDtor(raw(v), flags); }
void drawEvents(Viewer* v, PortDevice* port, const int32_t* dirtyRect) { g_origDrawEvents(raw(v), raw(port), dirtyRect); }
uint64_t keyDown(Object* view, const int16_t* keyEvent) { return g_origKeyDown(raw(view), keyEvent); }
uint64_t keyUp(Object* view, const int16_t* keyEvent) { return g_origKeyUp(raw(view), keyEvent); }
} // namespace original

} // namespace cuantify::cubase::me

namespace cuantify::cubase::detail {

using namespace me;

#define CQ_HOOK(sym, detour, orig) { sym, reinterpret_cast<void*>(&detour), reinterpret_cast<void**>(&orig) }
const HookBinding kMidiEditorHooks[] = {
    CQ_HOOK("PMidiViewer::onMouseMove",  hkMouseMove,     g_origMouseMove),
    CQ_HOOK("PMidiViewer::onMouseLeave", hkMouseLeave,    g_origMouseLeave),
    CQ_HOOK("PMidiViewer::onMouseDown",  hkMouseDown,     g_origMouseDown),
    CQ_HOOK("GViewer::setTool",          hkSetTool,       g_origSetTool),
    CQ_HOOK("PKeyEditViewer::dtor",      hkViewerDtor,    g_origViewerDtor),
    CQ_HOOK("PKeyEditViewer::drawEvents", hkDrawEvents,   g_origDrawEvents),
    CQ_HOOK("GViewer::onKeyDown",        hkViewerKeyDown, g_origKeyDown),
    CQ_HOOK("GViewer::onKeyUp",          hkViewerKeyUp,   g_origKeyUp),
};
#undef CQ_HOOK
const size_t kMidiEditorHookCount = std::size(kMidiEditorHooks);

bool midiEditorHandlersSet()
{
    const Handlers& h = g_h;
    return h.mouseMove && h.mouseLeave && h.mouseDown && h.setTool && h.viewerDtor && h.drawEvents && h.keyDown && h.keyUp;
}

} // namespace cuantify::cubase::detail
