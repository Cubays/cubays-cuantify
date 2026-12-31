#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "range_tool.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <new>
#include <vector>
#include "events.h"
#include "midi_editor.h"
#include "range_state.h"

namespace cuantify::cubase::rt {

using namespace detail;
using namespace tp;
using namespace state;

bool         state::g_on = false;
RefusedEdits state::g_refused;

namespace {

constexpr const char* kRttiKeyEditor   = ".?AVPKeyEditViewer@Steinberg@@";
constexpr const char* kRttiClassFilter = ".?AVMEventClassFilter@Steinberg@@";
constexpr const char* kRttiLyricFilter = ".?AVLyricMEventFilter@Lyrics@Steinberg@@";

constexpr int32_t  kOptionAll  = 0;      // the only value Cubase ever stores
constexpr int32_t  kOptionBox  = 1;
constexpr int32_t  kMenuItemAll = 0;     // giveMenu adds it first
constexpr int32_t  kNowhere    = -100000; // a y outside every view
constexpr uint8_t  kDeleteThis = 1;       // argument of a deleting destructor

struct Point { int32_t x, y; };
struct Rect  { int32_t l, t, r, b; };
// The std::string addOption takes over (empty: the option has no key command name).
struct EmptyString { char text[16]; uint64_t size, capacity; };

using BuildToolsFn  = void     (__fastcall*)(void* list);
using ToolCtorFn    = void*    (__fastcall*)(void* mem, void* view);
using ToolCloneFn   = void*    (__fastcall*)(void* tool);
using ToolDtorFn    = void*    (__fastcall*)(void* tool, uint32_t flags);
using ToolConfigFn  = uint32_t (__fastcall*)(void* view, void* message);
using ToolStateFn   = uint64_t (__fastcall*)(void* controller, void* attributes);
using ToolHoverFn   = void     (__fastcall*)(uint32_t* state, void* view, const Point* pt);
using PressFn       = void*    (__fastcall*)(void* displays, void* tool, const Point* pt, void* view);
using DragFn        = uint64_t (__fastcall*)(void* viewer, void* manipulator, const Point* pt);
using ViewerFn      = void     (__fastcall*)(void* viewer);
using TransferFn    = void*    (__fastcall*)(void* ctxHolder, void* selection, uint8_t remove, uint32_t flags);
using GroupFn       = void     (__fastcall*)(void* groups, void* event);
using MakeFilterFn  = void*    (__fastcall*)(void* event);
using InsertTimeFn  = uint64_t (__fastcall*)(void* self, void* preparer, void* ctx, void* range, uint8_t test, uint8_t flag, void* iterator, void* out);
using DeleteTimeFn  = uint64_t (__fastcall*)(void* self, void* preparer, void* ctx, double start, double length, uint8_t test, uint8_t flag, void* iterator, void* out);
using RemoveFn      = uint64_t (__fastcall*)(void* self, void* preparer, void* ctx, double start, double length, uint8_t test, void* iterator, int32_t flag);
using BandFn        = void     (__fastcall*)(void* viewer, void* device, const Rect* rect);
using DrawEventFn   = void     (__fastcall*)(void* viewer, void* event, void* a, void* b, void* c, void* d, void* e);
using NotInRangeFn  = uint8_t  (__fastcall*)(void* viewer);
using RangeMsgFn    = void     (__fastcall*)(void* range, uint8_t message);
using RangeCloneFn  = void*    (__fastcall*)(void* range);
using RangeAssignFn = uint64_t (__fastcall*)(void* range, void* copy);
using RangeDtorFn   = void*    (__fastcall*)(void* range, uint32_t flags);
using RangeRectFn   = uint8_t  (__fastcall*)(void* range, Rect* rect);
using ToViewTimeFn  = void     (__fastcall*)(void* range, const void* rangeTime, void* viewTime);
using SetSpanFn     = uint8_t  (__fastcall*)(void* range, const void* viewStart, const void* viewEnd);
using PixelToTimeFn = uint8_t  (__fastcall*)(void* timeScale, int32_t x, void* time);
using ToolMenuFn    = uint64_t (__fastcall*)(void* tool, void* control);
using MenuPopupFn   = int32_t  (__fastcall*)(void* menu, const int32_t* at, int32_t checked, int32_t* tag, int32_t noTag, void** item, void* e);

BuildToolsFn  o_buildTools  = nullptr;
ToolCtorFn    o_toolCtor    = nullptr;
ToolCloneFn   o_toolClone   = nullptr;
ToolDtorFn    o_toolDtor    = nullptr;
ToolConfigFn  o_toolConfig  = nullptr;
ToolStateFn   o_toolsSave   = nullptr;
ToolStateFn   o_toolsLoad   = nullptr;
ToolHoverFn   o_toolHover   = nullptr;
ToolMenuFn    o_toolMenu    = nullptr;
MenuPopupFn   o_menuPopup   = nullptr;
PressFn       o_press       = nullptr;
DragFn        o_drag        = nullptr;
ViewerFn      o_makeFilter  = nullptr;
TransferFn    o_transfer    = nullptr;
GroupFn       o_group       = nullptr;
MakeFilterFn  o_groupFilter = nullptr;
InsertTimeFn  o_insertTime  = nullptr;
DeleteTimeFn  o_deleteTime  = nullptr;
RemoveFn      o_remove      = nullptr;
BandFn        o_band        = nullptr;
DrawEventFn   o_drawEvent   = nullptr;
NotInRangeFn  o_notInRange  = nullptr;
RangeMsgFn    o_changed     = nullptr;
RangeCloneFn  o_rangeClone  = nullptr;
RangeAssignFn o_rangeAssign = nullptr;
RangeDtorFn   o_rangeDtor   = nullptr;

// Called, not hooked (resolved by start()).
void* g_addOption    = nullptr;   // GTool: append one option
void* g_repaintRange = nullptr;   // PRangeSelection: repaint its rectangle
void* g_fullVertical = nullptr;   // PRangeSelection: every display counts
void* g_manipCtor    = nullptr;   // PRangeSelectManipulator
void* g_lyricNote    = nullptr;   // the note Cubase shows a lyric at
void* g_rangeRect    = nullptr;   // PRangeSelection: its rectangle on screen, as the pointer sees it
void* g_toViewTime   = nullptr;   // PRangeSelection: its start or end in the time of the view
void* g_setSpan      = nullptr;   // PRangeSelection: new start and end, in the time of the view
const void* g_vtKeyEditor   = nullptr;
const void* g_vtClassFilter = nullptr;
const void* g_vtLyricFilter = nullptr;

Config                 g_config{};
bool                   g_menuOn    = false;   // the hooks of the tool itself (options, stored value) do their work
bool                   g_box       = false;   // "only the pitches in the box"
DWORD                  g_uiThread  = 0;
int                    g_building  = 0;       // inside the Key Editor's tool set builder
int                    g_ownWrites = 0;       // option values change by our hand
bool                   g_ownMenu   = false;   // our tool opens its menu, with "all pitches" checked
std::vector<void*>     g_tools;               // Range tools with our options
std::vector<ViewRange> g_views;
RangeCopies            g_copies;

// The edit that is running takes only these rows of that view. A fault while a note is looked at leaves the note alone for
// the rest of the edit.
struct EditScope {
    void*     viewer;
    PitchRows rows;
    bool      transposed;
    bool      fault;
};
EditScope* g_edit      = nullptr;
bool       g_skipShade = false;   // the note or lyric being drawn is left out: Cubase must not highlight it

// --- reading Cubase ---
void* rangeOf(void* viewer)
{
    void* s = vcall<void*>(viewer, kVslotViewerGetSel);
    return isTypeOf(s, "PRangeSelection") ? s : nullptr;
}

RangeSpan spanOf(void* range)
{
    return { field<double>(range, kOffRangeStart), field<double>(range, kOffRangeEnd), field<int32_t>(range, kOffRangeState) };
}

bool fullVertical(void* range) { return reinterpret_cast<uint8_t (__fastcall*)(void*)>(g_fullVertical)(range) != 0; }

// A Key Editor of its own window or zone. The In-Place Editor paints its range through the Project window and stays as it is.
bool limitable(void* viewer)
{
    return viewer && *static_cast<const void* const*>(viewer) == g_vtKeyEditor &&
           (field<uint32_t>(viewer, kOffViewerFlags) & kViewerFlagInPlace) == 0;
}

void* viewerOfRange(void* range)
{
    char* base = field<char*>(range, kOffRangeView);
    return base ? base - kOffViewSubobj : nullptr;
}

ViewRange* rangeState(void* range)
{
    for (ViewRange& v : g_views) {
        if (v.range == range) return &v;
    }
    return nullptr;
}

// The view's state for the range it shows now (a new one when the range object is new).
ViewRange& stateFor(void* viewer, void* range)
{
    ViewRange* v = viewState(viewer);
    if (!v) {
        g_views.push_back({});
        v = &g_views.back();
        v->viewer = viewer;
    }
    if (v->range != range) {
        v->range = range;
        v->rows.comeBack(spanOf(range));
    }
    return *v;
}

// A folded keyboard hides pitches; a pitch that is shown has a row that ends at its bottom edge.
bool rowShown(void* viewer, int32_t p)
{
    return me::yToPitch(as<Viewer>(viewer), me::pitchBottomY(as<Viewer>(viewer), p) - 1) == p;
}

PitchRows shownRows(void* viewer)
{
    if (!me::keyboardFolded(as<Viewer>(viewer))) return allRows();
    PitchRows r;
    for (int32_t p = 0; p < kPitchRows; ++p) {
        if (rowShown(viewer, p)) r.add(p);
    }
    return r;
}

// A note the running edit must not touch, or its lyric. A lyric without a note stays where it is.
bool leftOutImpl(const EditScope& e, void* event)
{
    void* note = event;
    if (!isNote(event)) {
        if (!isLyric(event)) return false;
        note = lyricNote(e.viewer, event);
        if (!note) return true;
    }
    return !e.rows.has(rowOf(e.viewer, note, e.transposed));
}

bool leftOut(EditScope& e, void* event)
{
    if (e.fault) return true;
    __try {
        return leftOutImpl(e, event);
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        e.fault = true;
        return true;
    }
}

EditScope scopeFor(void* viewer, const PitchLimit& l)
{
    return { viewer, l.rows & shownRows(viewer), me::transposeDisplayActive(as<Viewer>(viewer)), false };
}

// --- the event filter handed to Cubase: the notes of the rows, or their lyrics. Cubase deletes it through slot 0. ---
struct RowsFilter {
    void* const* vtable;
    EditScope    scope;
    bool         lyrics;
};

void* __fastcall filterDtor(RowsFilter* f, uint32_t flags)
{
    if (flags & kDeleteThis) delete f;
    return f;
}
uint8_t __fastcall filterAccept(RowsFilter* f, void* event)
{
    return (f->lyrics ? isLyric(event) : isNote(event)) && !leftOut(f->scope, event) ? 1 : 0;
}
void* const kFilterVtable[] = { reinterpret_cast<void*>(&filterDtor), reinterpret_cast<void*>(&filterAccept) };

RowsFilter* newFilter(const EditScope& e, bool lyrics) { return new (std::nothrow) RowsFilter{ kFilterVtable, e, lyrics }; }

void dropLimits()
{
    for (ViewRange& v : g_views) {
        if (!v.rows.limit().on) continue;
        v.rows.set(PitchLimit{});
        if (v.range) repaint(v.range);
    }
}

// With "all pitches" only a limited range has a state, so that the hooks go straight back to Cubase without one.
void forgetFullRanges()
{
    if (g_box) return;
    std::erase_if(g_views, [](const ViewRange& v) { return !v.rows.limit().on && !v.rows.dragging() && !v.pressing; });
}

void setToolValue(void* tool, int32_t value) { *fieldPtr<int32_t>(tool, kOffToolValue) = value; }

} // namespace

// --- shared with range_midi.cpp ---
bool state::onUi() { return GetCurrentThreadId() == g_uiThread; }
bool state::editsWatched() { return ((g_on && !g_views.empty()) || !g_refused.empty()) && onUi(); }

ViewRange* state::viewState(void* viewer)
{
    for (ViewRange& v : g_views) {
        if (v.viewer == viewer) return &v;
    }
    return nullptr;
}

void* state::viewerShowing(void* selection)
{
    for (const ViewRange& v : g_views) {
        if (vcall<void*>(v.viewer, kVslotViewerGetSel) == selection) return v.viewer;
    }
    return nullptr;
}

// The rows the view's range is limited to, or null: every pitch.
const PitchLimit* state::limitOf(void* viewer)
{
    if (!g_on || g_views.empty()) return nullptr;
    ViewRange* v = viewState(viewer);
    if (!v || !v->rows.limit().on) return nullptr;
    if (!v->range) {                                 // the Range tool may be back since
        void* range = rangeOf(viewer);
        if (!range || spanOf(range).state != kSpanSet) return nullptr;
        stateFor(viewer, range);
        if (!v->rows.limit().on) return nullptr;
    }
    if (vcall<void*>(viewer, kVslotViewerGetSel) != v->range || fullVertical(v->range)) return nullptr;
    return &v->rows.limit();
}

// The row a note is shown on (its pitch, moved by the transpose display when that is on).
int32_t state::rowOf(void* viewer, void* note, bool transposed)
{
    Note* n = as<Note>(note);
    int32_t p = ev::notePitch(n);
    if (transposed) {
        if (EditCtx* ctx = ev::noteContext(as<Viewer>(viewer), n)) {
            p += me::transposeOffset(as<Viewer>(viewer), ctx, ev::partToProject(ctx, ev::noteStart(n)));
        }
    }
    return p;
}

bool state::isNote(void* event) { return event && isTypeOf(event, "MMidiNote"); }
bool state::isLyric(void* event) { return event && isTypeOf(event, "MScoreEvent") && field<uint8_t>(event, kOffScoreEventType) == kScoreEventLyric; }

// The note Cubase shows a lyric at, or null.
void* state::lyricNote(void* viewer, void* lyric)
{
    EditCtx* ctx = ev::noteContext(as<Viewer>(viewer), as<Note>(lyric));
    void* part = ctx ? raw(ev::contextPart(ctx)) : nullptr;
    return part ? reinterpret_cast<void* (__fastcall*)(void*, void*)>(g_lyricNote)(lyric, part) : nullptr;
}

void state::repaint(void* range)
{
    vcall<void>(range, kVslotRangeStale);            // the events it holds are counted again
    reinterpret_cast<void (__fastcall*)(void*)>(g_repaintRange)(range);
}

void state::partOff(const char* what)
{
    g_on = g_box = false;                            // first: nothing below comes back here
    // The edit that runs may take its notes in several steps, and the view may still show the rows.
    for (const ViewRange& v : g_views) {
        if (v.range && v.rows.limit().on) g_refused.add(idOf(v.viewer), idOf(v.range), v.rows.span());
    }
    g_views.clear();
    g_copies.clear();
    for (void* t : g_tools) setToolValue(t, kOptionAll);
    g_host->log(g_host, CU_LOG_ERROR, "range tool: limiting to pitches is off for this session: exception 0x%08lX in %s",
                static_cast<unsigned long>(g_lastFault), what);
}

namespace {

// --- the tool and its menu ---
bool isOurTool(void* tool) { return tool && std::find(g_tools.begin(), g_tools.end(), tool) != g_tools.end(); }

void addOption(void* tool, const wchar_t* text, int32_t value, const char* icon)
{
    EmptyString command{ {}, 0, sizeof(EmptyString::text) - 1 };
    reinterpret_cast<void (__fastcall*)(void*, const wchar_t*, int32_t, const char*, void*, EmptyString*)>(g_addOption)(
        tool, text, value, icon, nullptr, &command);
}

void giveMenu(void* tool)
{
    addOption(tool, g_config.textAll, kOptionAll, "rangeXIcon");
    addOption(tool, g_config.textBox, kOptionBox, "rangeIcon");
    setToolValue(tool, g_on && g_box ? kOptionBox : kOptionAll);
    g_tools.push_back(tool);
}

void takeMenu(void* tool)
{
    vcall<void>(subobject(tool, kOffToolOptions), kVslotListClear);
    setToolValue(tool, kOptionAll);
}

void choose(void* picked, bool box)
{
    g_box = box;
    // The button of every other open Key Editor shows the same choice.
    ++g_ownWrites;
    for (void* t : g_tools) {
        if (t == picked) continue;
        setToolValue(t, box ? kOptionBox : kOptionAll);
        vcall<void>(t, kVslotChanged, int32_t{ 1 });
    }
    --g_ownWrites;
    if (!box) {
        dropLimits();
        forgetFullRanges();
    }
    g_host->log(g_host, CU_LOG_INFO, "range tool: %s", box ? "only the pitches in the box" : "all pitches");
}

void __fastcall hkBuildTools(void* list)
{
    ++g_building;
    o_buildTools(list);
    --g_building;
}

void* __fastcall hkToolCtor(void* mem, void* view)
{
    void* tool = o_toolCtor(mem, view);
    if (tool && g_building > 0 && g_menuOn && onUi()) guarded("the tool's menu", [&] { giveMenu(tool); });
    return tool;
}

void* __fastcall hkToolClone(void* tool)
{
    void* copy = o_toolClone(tool);                  // the options are copied with it
    if (copy && isOurTool(tool)) g_tools.push_back(copy);
    return copy;
}

void* __fastcall hkToolDtor(void* tool, uint32_t flags)
{
    std::erase(g_tools, tool);
    return o_toolDtor(tool, flags);
}

// "ToolConfigure" of a view: Cubase would switch the view to its second stored range for any option but the first.
uint32_t __fastcall hkToolConfig(void* view, void* message)
{
    if (g_tools.empty() || !onUi()) return o_toolConfig(view, message);
    void* tool = vcall<void*>(subobject(message, kOffMessageArgs), kVslotArgsObject, static_cast<const char*>("Tool"));
    if (!isOurTool(tool)) return o_toolConfig(view, message);
    const bool box = field<int32_t>(tool, kOffToolValue) == kOptionBox;
    if (g_ownWrites == 0 && box != g_box) {
        if (!g_on) {
            setToolValue(tool, kOptionAll);          // switched off after a fault: the menu stays on "all pitches"
        } else if (guarded("the tool's menu", [&] { choose(tool, box); }) && g_config.choiceChanged) {
            g_config.choiceChanged(box);
        }
    }
    return 1;
}

// Cubase says nothing when the entry that is checked is picked again, but "all pitches" also ends a limit made with Shift.
uint64_t __fastcall hkToolMenu(void* tool, void* control)
{
    if (!g_on || g_box || g_views.empty() || !onUi() || !isOurTool(tool)) return o_toolMenu(tool, control);
    g_ownMenu = true;
    const uint64_t r = o_toolMenu(tool, control);
    g_ownMenu = false;
    return r;
}

int32_t __fastcall hkMenuPopup(void* menu, const int32_t* at, int32_t checked, int32_t* tag, int32_t noTag, void** item, void* e)
{
    if (!g_ownMenu || !onUi()) return o_menuPopup(menu, at, checked, tag, noTag, item, e);
    g_ownMenu = false;                               // only the menu itself, nothing that opens while it is open
    const int32_t picked = o_menuPopup(menu, at, checked, tag, noTag, item, e);
    if (picked == kMenuItemAll && g_on && !g_box) {
        guarded("the tool's menu", [] {
            dropLimits();
            forgetFullRanges();
        });
    }
    return picked;
}

// Cubase stores and restores the option of every tool: it only ever sees the first one.
template <class F>
uint64_t withStockValue(F&& f)
{
    ++g_ownWrites;
    for (void* t : g_tools) setToolValue(t, kOptionAll);
    const uint64_t r = f();
    for (void* t : g_tools) setToolValue(t, g_on && g_box ? kOptionBox : kOptionAll);
    --g_ownWrites;
    return r;
}

uint64_t __fastcall hkToolsSave(void* controller, void* attributes)
{
    if (g_tools.empty() || !onUi()) return o_toolsSave(controller, attributes);
    return withStockValue([&] { return o_toolsSave(controller, attributes); });
}

uint64_t __fastcall hkToolsLoad(void* controller, void* attributes)
{
    if (g_tools.empty() || !onUi()) return o_toolsLoad(controller, attributes);
    return withStockValue([&] { return o_toolsLoad(controller, attributes); });
}

// --- mouse ---
// Over a row that is left out the pointer is outside the range: no move and no edge there, a press starts a new range.
void __fastcall hkToolHover(uint32_t* state, void* view, const Point* pt)
{
    Point p = *pt;
    if (g_on && !g_views.empty() && onUi()) {
        guarded("the pointer", [&] {
            const PitchLimit* l = limitOf(view);
            if (l && !l->takes(me::yToPitch(as<Viewer>(view), p.y))) p.y = kNowhere;
        });
    }
    o_toolHover(state, view, &p);
}

struct PressPlan {
    bool       ours     = false;
    bool       edge     = false;
    bool       inside   = false;             // in the range's time span
    bool       noNotes  = false;             // the range is on controller lanes only
    SpanColumns columns;                     // the range on screen
    RangePress shift    = RangePress::Edge;  // Add or Take: Shift changes the rows of the range
    int32_t    pitch    = 0;
    uint32_t   assigned = 0;
    RangeSpan  before;

    bool byShift() const { return shift != RangePress::Edge; }
};

bool keyDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

void planPress(PressPlan& plan, void* tool, const Point* pt, void* view)
{
    if (!isOurTool(tool) || !limitable(view)) return;
    void* range = rangeOf(view);
    if (!range) return;
    const bool shift = keyDown(VK_SHIFT) && !keyDown(VK_CONTROL) && !keyDown(VK_MENU);
    ViewRange* v     = g_box || viewState(view) ? &stateFor(view, range) : nullptr;
    if (!v && !shift) return;
    plan.before = spanOf(range);
    plan.pitch  = me::yToPitch(as<Viewer>(view), pt->y);
    plan.edge   = (field<uint32_t>(tool, kOffToolHover) & kToolHoverEdge) != 0;
    if (shift && plan.before.state == kSpanSet && !fullVertical(range)) {
        plan.noNotes = o_notInRange(view) != 0;
        PitchLimit rows = v ? v->rows.limit() : PitchLimit{};
        if (plan.noNotes) rows = PitchLimit{ g_box, {} };            // no row is in it
        if (g_box || !plan.noNotes) {
            Rect r{};
            reinterpret_cast<RangeRectFn>(g_rangeRect)(range, &r);
            plan.columns = { r.l, r.r };
            plan.inside  = plan.columns.holds(pt->x);
            plan.shift   = shiftPress(g_box, rows, { plan.pitch, plan.inside });
        }
        if (v && plan.noNotes) v->rows.set(rows);
    }
    if (!v) {
        if (!plan.byShift()) return;
        v = &stateFor(view, range);
    }
    plan.assigned = v->assigned;
    plan.ours     = true;
    v->pressing   = true;
}

// The manipulator Cubase makes for Shift: outside the range it moves the start or the end; inside it holds both, where Cubase would
// begin a new range. Cubase would also put every controller lane up to the last one into the range; only the notes are to join it.
void* shiftManipulator(void* displays, const PressPlan& plan, const Point* pt, void* view)
{
    void* range = rangeOf(view);
    void* mem   = ::operator new(kRangeManipBytes, std::nothrow);   // the CRT heap Cubase uses: its free() is valid
    if (!mem) return nullptr;
    std::memset(mem, 0, kRangeManipBytes);
    if (plan.noNotes) *fieldPtr<uint8_t>(displays, kOffDisplaysNotes) = 1;       // finishPress repaints the range
    return reinterpret_cast<void* (__fastcall*)(void*, void*, const Point*, void*, uint32_t)>(g_manipCtor)(
        mem, view, pt, field<void*>(range, kOffRangeRowProvider), plan.inside ? kManipKeepSpan : kManipExtend);
}

void finishPress(const PressPlan& plan, void* manipulator, void* view)
{
    ViewRange* v = viewState(view);
    void* range  = rangeOf(view);
    if (!v || !range) return;
    v->pressing = false;
    if (v->range != range) return;
    const RangeSpan now = spanOf(range);
    v->rows.setSpan(now);
    if (!isTypeOf(manipulator, "PRangeSelectManipulator")) {
        // A move ran inside the press, or a note was double-clicked: the range is now that note's extent.
        if (v->assigned == plan.assigned && now.state == kSpanSet && !(now == plan.before)) {
            PitchLimit l;
            l.on = g_box;
            l.rows.add(clampRow(plan.pitch));
            v->rows.set(l);
            repaint(range);
        }
        return;
    }
    RangePress press = g_box ? RangePress::Fresh : RangePress::Every;
    if (plan.byShift()) {
        press = plan.shift;
    } else if ((field<uint32_t>(manipulator, kOffManipMode) & kManipExtend) != 0 &&
               (plan.before.state == kSpanSet || v->rows.limit().on)) {
        press = plan.edge || !g_box ? RangePress::Edge : RangePress::Add;
    }
    v->rows.begin(press, plan.pitch);
    v->lastX = v->lastY = kNowhere;
    v->ours      = plan.byShift();
    v->grows     = v->ours && plan.inside && press == RangePress::Add;
    v->stretches = v->ours && !plan.inside;
    v->spanRead  = false;
    v->columns   = plan.columns;
    repaint(range);
}

// A new range drawn by a press that is not ours, as in a controller lane, has every pitch: it is the same range object, so the
// rows of the old one go before Cubase gives it a start and an end.
void newRange(void* manipulator, void* view)
{
    if (!isTypeOf(manipulator, "PRangeSelectManipulator")) return;
    if ((field<uint32_t>(manipulator, kOffManipMode) & (kManipExtend | kManipKeepSpan)) != 0) return;
    ViewRange* v = rangeState(rangeOf(view));
    if (!v || !v->rows.limit().on) return;
    v->rows.set(PitchLimit{});
    repaint(v->range);
    forgetFullRanges();
}

// The press is over, and with it a move that Cubase ran inside it: a range that was refused after a fault may show rows that do
// not count any more.
void endRefusal(void* view)
{
    if (!g_refused.holds(idOf(view))) return;
    g_refused.viewDone(idOf(view));
    guarded("a press", [&] {
        if (void* range = rangeOf(view)) repaint(range);
    });
}

void* __fastcall hkPress(void* displays, void* tool, const Point* pt, void* view)
{
    PressPlan plan;
    if (g_on && (g_box || !g_views.empty() || keyDown(VK_SHIFT)) && onUi()) guarded("a press", [&] { planPress(plan, tool, pt, view); });
    if (!plan.ours || !g_on) {
        void* m = o_press(displays, tool, pt, view); // a move of the range runs inside: it is still refused after a fault
        if (g_on && m && !g_views.empty() && onUi()) guarded("a press", [&] { newRange(m, view); });
        if (!g_refused.empty() && onUi()) endRefusal(view);
        return m;
    }
    void* manipulator = nullptr;
    if (plan.byShift()) guarded("Shift", [&] { manipulator = shiftManipulator(displays, plan, pt, view); });
    if (!manipulator) {
        plan.shift  = RangePress::Edge;
        manipulator = o_press(displays, tool, pt, view);
    }
    if (g_on) guarded("a press", [&] { finishPress(plan, manipulator, view); });
    else endRefusal(view);                           // the fault came in a move inside the press: that move is over
    return manipulator;
}

// Shift adds rows from inside the range: start and end move outwards with the pointer when it leaves the range. Cubase keeps the
// pressed time, snapped, in the manipulator; its second time is free in this mode.
void growSpan(ViewRange& v, void* manipulator, const Point* pt)
{
    void*   from   = subobject(manipulator, kOffManipFrom);
    void*   to     = subobject(manipulator, kOffManipTo);
    double& fromAt = *fieldPtr<double>(from, kOffTimePosValue);
    double& toAt   = *fieldPtr<double>(to, kOffTimePosValue);
    if (!v.spanRead) {
        const auto toViewTime = reinterpret_cast<ToViewTimeFn>(g_toViewTime);
        toViewTime(v.range, subobject(v.range, kOffRangeStart - kOffTimePosValue), to);
        v.before.start = toAt;
        toViewTime(v.range, subobject(v.range, kOffRangeEnd - kOffTimePosValue), to);
        v.before.end = toAt;
        v.now        = v.before;
        v.spanRead   = true;
    }
    const bool out = !v.columns.holds(pt->x);
    if (out) {
        void* scale = raw(me::timeScale(as<Viewer>(v.viewer)));
        if (!scale || !reinterpret_cast<PixelToTimeFn>(g_sym.pixelToTime)(scale, pt->x, to)) return;
        vcall<uint8_t>(v.viewer, kVslotViewerSnapManip, to, pt->y, manipulator, int32_t{ 0 });
    }
    const RangeSpan next = spanTo(v.before, { toAt, out });
    if (next == v.now) return;
    v.now = next;
    const double pressed = fromAt;
    fromAt = next.start;
    toAt   = next.end;
    repaint(v.range);                                // where it is not any more
    reinterpret_cast<SetSpanFn>(g_setSpan)(v.range, from, to);
    fromAt = pressed;
    repaint(v.range);
}

// Polled without a pause while a button is down: nothing to do until the pointer is somewhere else.
void followDrag(void* viewer, void* manipulator, const Point* pt)
{
    ViewRange* v = viewState(viewer);
    if (!v || !v->rows.dragging() || !v->range) return;
    const bool up = field<int32_t>(manipulator, kOffManipPhase) == kManipPhaseUp;
    if (!up && v->lastY == pt->y && (!v->grows || v->lastX == pt->x)) return;
    const PitchRows shown = shownRows(viewer);
    if (v->lastY != pt->y && v->rows.dragTo(me::yToPitch(as<Viewer>(viewer), pt->y), shown)) repaint(v->range);
    if (v->grows && (v->lastX != pt->x || v->lastY != pt->y)) growSpan(*v, manipulator, pt);
    v->lastX = pt->x;
    v->lastY = pt->y;
    if (!up) return;
    const bool noLength = v->stretches && field<double>(manipulator, kOffManipFrom + kOffTimePosValue) ==
                                              field<double>(manipulator, kOffManipTo + kOffTimePosValue);
    if (!v->rows.settle(g_box, shown, noLength) || !v->ours) return;
    // No range is left: Cubase ends the drag as it ends a click elsewhere.
    *fieldPtr<uint32_t>(manipulator, kOffManipMode) = kManipExtend;
    *fieldPtr<double>(manipulator, kOffManipTo + kOffTimePosValue) = field<double>(manipulator, kOffManipFrom + kOffTimePosValue);
    repaint(v->range);
}

uint64_t __fastcall hkDrag(void* viewer, void* manipulator, const Point* pt)
{
    if (g_on && !g_views.empty() && pt && onUi()) guarded("a drag", [&] { followDrag(viewer, manipulator, pt); });
    return o_drag(viewer, manipulator, pt);
}

// --- which notes an edit takes ---
// Cubase builds the view's filter anew before every edit: its note filter and its lyric filter (Display Lyrics) give way to ours.
void replaceFilters(void* viewer)
{
    EditScope scope{ viewer, {}, false, true };      // nothing, after a fault
    if (!g_refused.holds(idOf(viewer))) {
        const PitchLimit* l = limitOf(viewer);
        if (!l) return;
        scope = scopeFor(viewer, *l);
    }
    void* container = field<void*>(viewer, kOffViewerRangeFilter);
    if (!container) return;
    void* list = subobject(container, kOffFilterList);
    const int32_t n = vcall<int32_t>(list, kVslotFilterCount);
    for (int32_t i = 0; i < n; ++i) {
        void** slot = vcall<void**>(list, kVslotFilterAt, i);
        void*  f    = *slot;
        const void* vt    = *static_cast<const void* const*>(f);
        const bool lyrics = vt == g_vtLyricFilter;
        if (!lyrics && (vt != g_vtClassFilter || std::strcmp(field<const char*>(f, kOffClassFilterName), "MMidiNote") != 0)) continue;
        RowsFilter* own = newFilter(scope, lyrics);
        if (!own) continue;
        *slot = own;
        vcall<void*>(f, kVslotFilterDelete, uint32_t{ kDeleteThis });
    }
}

void __fastcall hkMakeFilter(void* viewer)
{
    o_makeFilter(viewer);
    if (editsWatched()) guarded("the range's filter", [&] { replaceFilters(viewer); });
}

// What an edit works on: a view with a limited range, null (no limit), or kUnknownEdit when a fault kept us from finding out
// or came before in this range (the edit then touches no note at all, rather than one that is not shown as selected).
char  g_unknownEdit;
void* const kUnknownEdit = &g_unknownEdit;

// The view whose limited range an edit with this event iterator works on.
void* limitedViewerOf(void* iterator)
{
    void* filter = iterator ? vcall<void*>(iterator, kVslotIteratorFilter) : nullptr;
    if (!filter) return nullptr;
    for (const ViewRange& v : g_views) {
        if (field<void*>(v.viewer, kOffViewerRangeFilter) == filter) return limitOf(v.viewer) ? v.viewer : nullptr;
    }
    for (const RefusedEdits::Item& i : g_refused.items()) {
        if (field<void*>(reinterpret_cast<void*>(i.view), kOffViewerRangeFilter) == filter) return kUnknownEdit;
    }
    return nullptr;
}

// Cubase asks the filter for the first event of a group and then takes the whole group: while an edit of a limited range runs,
// the left-out notes get into no group and the filter of a group of notes (or of lyrics, a group of their own) is ours.
template <class F>
auto runEdit(void* viewer, F&& f)
{
    EditScope scope{ viewer, {}, false, true };
    if (viewer != kUnknownEdit) guarded("an edit", [&] { scope = scopeFor(viewer, *limitOf(viewer)); });
    EditScope* outer = g_edit;
    g_edit = &scope;
    struct Leave {
        EditScope*  outer;
        EditScope*  scope;
        ~Leave()
        {
            g_edit = outer;
            if (scope->fault && g_on) partOff("an edit");
        }
    } leave{ outer, &scope };
    return f();
}

void* __fastcall hkTransfer(void* ctxHolder, void* selection, uint8_t remove, uint32_t flags)
{
    void* viewer = nullptr;
    if (editsWatched()) {
        const bool known = guarded("a copy", [&] {
            void* v = static_cast<char*>(ctxHolder) - kOffViewerEditCtxHolder;
            if (g_refused.holds(idOf(v))) viewer = kUnknownEdit;
            else if (limitOf(v)) viewer = v;
        });
        if (!known) viewer = kUnknownEdit;
    }
    if (!viewer) return o_transfer(ctxHolder, selection, remove, flags);
    return runEdit(viewer, [&] { return o_transfer(ctxHolder, selection, remove, flags); });
}

void* editedViewer(void* iterator)
{
    void* viewer = nullptr;
    if (editsWatched() && !guarded("an edit", [&] { viewer = limitedViewerOf(iterator); })) return kUnknownEdit;
    return viewer;
}

uint64_t __fastcall hkInsertTime(void* self, void* preparer, void* ctx, void* range, uint8_t test, uint8_t flag, void* iterator, void* out)
{
    void* viewer = editedViewer(iterator);
    if (!viewer) return o_insertTime(self, preparer, ctx, range, test, flag, iterator, out);
    return runEdit(viewer, [&] { return o_insertTime(self, preparer, ctx, range, test, flag, iterator, out); });
}

uint64_t __fastcall hkDeleteTime(void* self, void* preparer, void* ctx, double start, double length, uint8_t test, uint8_t flag, void* iterator, void* out)
{
    void* viewer = editedViewer(iterator);
    if (!viewer) return o_deleteTime(self, preparer, ctx, start, length, test, flag, iterator, out);
    return runEdit(viewer, [&] { return o_deleteTime(self, preparer, ctx, start, length, test, flag, iterator, out); });
}

uint64_t __fastcall hkRemove(void* self, void* preparer, void* ctx, double start, double length, uint8_t test, void* iterator, int32_t flag)
{
    void* viewer = editedViewer(iterator);
    if (!viewer) return o_remove(self, preparer, ctx, start, length, test, iterator, flag);
    return runEdit(viewer, [&] { return o_remove(self, preparer, ctx, start, length, test, iterator, flag); });
}

void __fastcall hkGroup(void* groups, void* event)
{
    if (g_edit && onUi() && leftOut(*g_edit, event)) return;
    o_group(groups, event);
}

void* __fastcall hkGroupFilter(void* event)
{
    if (g_edit && onUi()) {
        bool note = false, lyric = false;
        guarded("an edit", [&] { note = isNote(event); lyric = !note && isLyric(event); });
        if (note || lyric) {
            if (RowsFilter* own = newFilter(*g_edit, lyric)) return own;
        }
    }
    return o_groupFilter(event);
}

// --- what the view shows ---
size_t bandStripes(void* viewer, const PitchLimit& l, RowStripe (&out)[kPitchRows])
{
    Viewer* v = as<Viewer>(viewer);
    const bool folded = me::keyboardFolded(v);
    size_t n = 0;
    int32_t above = 0;                               // bottom edge of the next shown row above = top edge of this one
    for (int32_t p = kPitchRows - 1; p >= 0; --p) {
        if (folded && !rowShown(viewer, p)) continue;
        const int32_t bottom = me::pitchBottomY(v, p);
        if (l.rows.has(p)) out[n++] = { above, bottom };
        above = bottom;
    }
    return joinStripes(out, n);
}

void __fastcall hkBand(void* viewer, void* device, const Rect* rect)
{
    RowStripe stripes[kPitchRows];
    size_t    count   = 0;
    bool      limited = false;
    if (g_on && !g_views.empty() && rect && onUi()) {
        guarded("the range's shade", [&] {
            if (const PitchLimit* l = limitOf(viewer)) {
                count   = bandStripes(viewer, *l, stripes);
                limited = true;
            }
        });
    }
    if (!limited || !g_on) return o_band(viewer, device, rect);
    for (size_t i = 0; i < count; ++i) {
        const Rect r{ rect->l, (std::max)(rect->t, stripes[i].top), rect->r, (std::min)(rect->b, stripes[i].bottom) };
        if (r.b > r.t) o_band(viewer, device, &r);
    }
}

bool (*g_noteHidden)(Viewer* v, Note* n) = nullptr;

void __fastcall hkDrawEvent(void* viewer, void* event, void* a, void* b, void* c, void* d, void* e)
{
    if (g_noteHidden && onUi()) {
        bool hidden = false;
        guarded("a hidden note", [&] { hidden = isNote(event) && g_noteHidden(as<Viewer>(viewer), as<Note>(event)); });
        if (hidden) return;
    }
    const bool outer = g_skipShade;
    if (g_on && !g_views.empty() && onUi()) {
        guarded("a note's highlight", [&] {
            const PitchLimit* l = limitOf(viewer);
            g_skipShade = l && l->on && leftOutImpl({ viewer, l->rows, me::transposeDisplayActive(as<Viewer>(viewer)), false }, event);
        });
    }
    o_drawEvent(viewer, event, a, b, c, d, e);
    g_skipShade = outer;
}

uint8_t __fastcall hkNotInRange(void* viewer) { return g_skipShade ? 1 : o_notInRange(viewer); }

// --- the range changes, is copied, comes back ---
void followChange(void* range)
{
    ViewRange* v = rangeState(range);
    if (!v) return;
    const RangeSpan now = spanOf(range);
    if (v->pressing) v->rows.setSpan(now);
    else if (v->rows.spanChanged(now)) repaint(range);
}

void __fastcall hkChanged(void* range, uint8_t message)
{
    if (g_on && !g_views.empty() && onUi()) guarded("a changed range", [&] { followChange(range); });
    if (!g_refused.empty() && onUi()) guarded("a changed range", [&] { g_refused.changed(idOf(range), spanOf(range)); });
    o_changed(range, message);
}

void* __fastcall hkRangeClone(void* range)
{
    void* copy = o_rangeClone(range);
    if (g_on && copy && onUi() && (!g_views.empty() || g_copies.size() > 0)) {
        guarded("a copied range", [&] {
            const ViewRange* v = rangeState(range);
            g_copies.remember(idOf(copy), v ? v->rows.limit() : g_copies.of(idOf(range)));
        });
    }
    return copy;
}

// Undo, redo and every edit that moves the range end here: the stored range comes with the pitches it had.
uint64_t __fastcall hkRangeAssign(void* range, void* copy)
{
    if (!g_refused.empty() && onUi()) g_refused.rangeDone(idOf(range));
    if (g_on && onUi() && (!g_views.empty() || g_copies.size() > 0)) {
        guarded("a restored range", [&] {
            const PitchLimit l = g_copies.of(idOf(copy));
            ViewRange* v = rangeState(range);
            if (!v) {
                void* viewer = viewerOfRange(range);
                if ((l.on || viewState(viewer)) && limitable(viewer) && rangeOf(viewer) == range) v = &stateFor(viewer, range);
            }
            if (!v) return;
            ++v->assigned;
            v->rows.set(l);
            v->rows.setSpan(spanOf(copy));
        });
    }
    return o_rangeAssign(range, copy);
}

void* __fastcall hkRangeDtor(void* range, uint32_t flags)
{
    if (onUi()) {
        g_refused.rangeDone(idOf(range));
        if (g_copies.size() > 0) g_copies.forget(idOf(range));
        if (ViewRange* v = g_views.empty() ? nullptr : rangeState(range)) {
            v->range = nullptr;
            v->rows.end();
        }
    }
    return o_rangeDtor(range, flags);
}

#define CQ_HOOK(sym, detour, orig) { sym, reinterpret_cast<void*>(&detour), reinterpret_cast<void**>(&orig) }
const HookBinding kHooks[] = {
    CQ_HOOK("KeyEditor::buildTools",                   hkBuildTools,  o_buildTools),
    CQ_HOOK("PRangeSelectTool::ctor",                  hkToolCtor,    o_toolCtor),
    CQ_HOOK("PRangeSelectTool::clone",                 hkToolClone,   o_toolClone),
    CQ_HOOK("PRangeSelectTool::dtor",                  hkToolDtor,    o_toolDtor),
    CQ_HOOK("MTimeView::onToolConfigure",              hkToolConfig,  o_toolConfig),
    CQ_HOOK("GToolController::saveState",              hkToolsSave,   o_toolsSave),
    CQ_HOOK("GToolController::loadState",              hkToolsLoad,   o_toolsLoad),
    CQ_HOOK("PRangeSelectTool::updateHover",           hkToolHover,   o_toolHover),
    CQ_HOOK("GTool::optionMenu",                       hkToolMenu,    o_toolMenu),
    CQ_HOOK("UMenu::popup",                            hkMenuPopup,   o_menuPopup),
    CQ_HOOK("MidiRangeDisplays::press",                hkPress,       o_press),
    CQ_HOOK("PMidiViewer::onManipulatorMove",          hkDrag,        o_drag),
    CQ_HOOK("PMidiViewer::buildRangeFilter",           hkMakeFilter,  o_makeFilter),
    CQ_HOOK("PMidiViewer::createRangeTransfer",        hkTransfer,    o_transfer),
    CQ_HOOK("MidiEventGroups::add",                    hkGroup,       o_group),
    CQ_HOOK("MidiEventGroups::filterFor",              hkGroupFilter, o_groupFilter),
    CQ_HOOK("MMidiPartEditMethods::insertTime",        hkInsertTime,  o_insertTime),
    CQ_HOOK("MMidiPartEditMethods::deleteTime",        hkDeleteTime,  o_deleteTime),
    CQ_HOOK("MMidiPartEditMethods::removeEvents",      hkRemove,      o_remove),
    CQ_HOOK("PMidiViewer::drawRangeShade",             hkBand,        o_band),
    CQ_HOOK("PMidiViewer::drawEvent",                  hkDrawEvent,   o_drawEvent),
    CQ_HOOK("PMidiViewer::rangeExcludesNotes",         hkNotInRange,  o_notInRange),
    CQ_HOOK("PRangeSelection::changed",                hkChanged,     o_changed),
    CQ_HOOK("PRangeSelection::clone",                  hkRangeClone,  o_rangeClone),
    CQ_HOOK("PRangeSelection::assign",                 hkRangeAssign, o_rangeAssign),
    CQ_HOOK("PRangeSelection::dtor",                   hkRangeDtor,   o_rangeDtor),
};
#undef CQ_HOOK

struct CalledFn { const char* name; void** slot; };
const CalledFn kCalled[] = {
    { "GTool::addOption",               &g_addOption },
    { "PRangeSelection::repaint",       &g_repaintRange },
    { "PRangeSelection::fullVertical",  &g_fullVertical },
    { "PRangeSelectManipulator::ctor",  &g_manipCtor },
    { "Lyrics::noteOfLyric",            &g_lyricNote },
    { "PRangeSelection::screenRect",    &g_rangeRect },
    { "PRangeSelection::toViewTime",    &g_toViewTime },
    { "PRangeSelection::setSpan",       &g_setSpan },
};

const HookBinding* bindingOf(const char* name)
{
    for (const HookBinding& b : kHooks) {
        if (std::strcmp(b.symbol, name) == 0) return &b;
    }
    for (size_t i = 0; i < midi::kHookCount; ++i) {
        if (std::strcmp(midi::kHooks[i].symbol, name) == 0) return &midi::kHooks[i];
    }
    return nullptr;
}

// A function by its pattern: at the address it was read at, else by a scan of the whole image (tens of milliseconds a pattern).
void* locate(const Touchpoint& t)
{
    const uintptr_t at = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)) + t.rva;
    const auto& code   = cubays::native::hostCode();
    const size_t bytes = patternBytes(t.sig);
    if (bytes && code.contains(at) && code.contains(at + bytes - 1) && patternMatches(reinterpret_cast<const uint8_t*>(at), t.sig)) {
        return reinterpret_cast<void*>(at);
    }
    return g_host->findPattern(t.sig);
}

bool off(const char* why, const char* what)
{
    g_host->log(g_host, CU_LOG_WARN, "range tool: stays as in Cubase: %s (%s)", why, what);
    return false;
}

} // namespace

bool start(const Config& c)
{
    g_config   = c;
    g_uiThread = GetCurrentThreadId();
    if (!g_host->hook || !c.textAll || !c.textBox) return off("this core has no address hooks", "hook");

    // 1. Every pattern, vtable and slot of this part, before the first hook goes in.
    struct Found { const HookBinding* binding; void* address; };
    std::vector<Found> found;
    for (size_t i = 0; i < kTouchpointCount; ++i) {
        const Touchpoint& t = kTouchpoints[i];
        if (t.check == Check::PatternFeature) {
            void* address = locate(t);
            if (!address) return off("not found", t.name);
            if (t.kind == Kind::Hook) {
                const HookBinding* b = bindingOf(t.name);
                if (!b) return off("no binding", t.name);
                found.push_back({ b, address });
            }
            for (const CalledFn& f : kCalled) {
                if (std::strcmp(f.name, t.name) == 0) *f.slot = address;
            }
            midi::setFunction(t.name, address);
        } else if (t.check == Check::SlotExecFeature) {
            if (!checkVtableSlot(vtableOnce(t.rtti, t.sub), static_cast<size_t>(t.value), t.label)) return off("slot check", t.name);
        }
    }
    for (const CalledFn& f : kCalled) {
        if (!*f.slot) return off("no table row", f.name);
    }
    if (found.size() != std::size(kHooks) + midi::kHookCount) return off("no table row for a hook", "table");
    if (!midi::functionsSet()) return off("no table row for a MIDI function", "table");
    g_vtKeyEditor   = vtableOnce(kRttiKeyEditor, 0);
    g_vtClassFilter = vtableOnce(kRttiClassFilter, 0);
    g_vtLyricFilter = vtableOnce(kRttiLyricFilter, 0);
    if (!g_vtKeyEditor || !g_vtClassFilter || !g_vtLyricFilter) {
        return off("vtable missing", "PKeyEditViewer / MEventClassFilter / LyricMEventFilter");
    }

    // 2. The hooks. All of them pass through until g_menuOn / g_on are set.
    for (const Found& f : found) {
        if (g_host->hook(g_host, f.address, f.binding->detour, f.binding->original) != 0) return off("could not hook", f.binding->symbol);
    }
    g_box = c.boxOnly;
    g_menuOn = g_on = true;
    g_host->log(g_host, CU_LOG_INFO, "range tool: ready, %zu hooks (%s)", found.size(), g_box ? "only the pitches in the box" : "all pitches");
    return true;
}

bool rangeShown(Viewer* v, ShownRange& out)
{
    bool shown = false;
    if (!g_on || !v || !onUi() || !limitable(raw(v))) return false;
    guarded("the range that is shown", [&] {
        void* range = rangeOf(raw(v));
        if (!range || spanOf(range).state != kSpanSet) return;
        const auto toViewTime = reinterpret_cast<ToViewTimeFn>(g_toViewTime);
        TimePos from, to;
        toViewTime(range, subobject(range, kOffRangeStart - kOffTimePosValue), from.buf);
        toViewTime(range, subobject(range, kOffRangeEnd - kOffTimePosValue), to.buf);
        const PitchLimit* l = limitOf(raw(v));
        out   = { from.value(), to.value(), l ? PitchLimit{ true, l->rows & shownRows(raw(v)) } : PitchLimit{} };
        shown = out.end > out.start;
    });
    return shown;
}

void setNoteHidden(bool (*hidden)(Viewer* v, Note* n)) { g_noteHidden = hidden; }

void stop()
{
    g_noteHidden = nullptr;
    if (!g_menuOn) return;
    guarded("the shutdown", [] {
        for (ViewRange& v : g_views) {
            v.rows.set(PitchLimit{});
            if (field<void*>(v.viewer, kOffViewerRangeFilter)) o_makeFilter(v.viewer);   // it may hold our filter: Cubase builds its own again
        }
    });
    guarded("the shutdown", [] {
        for (void* t : g_tools) takeMenu(t);
    });
    g_menuOn = g_on = g_box = false;
    g_tools.clear();
    g_views.clear();
    g_copies.clear();
    g_refused.clear();
    midi::clear();
}

void mouseDownDone(Viewer* v)
{
    if (g_views.empty()) return;
    if (ViewRange* s = viewState(raw(v))) {
        s->rows.end();
        s->pressing = false;
    }
    forgetFullRanges();
}

void viewerGone(Viewer* v)
{
    std::erase_if(g_views, [&](const ViewRange& s) { return s.viewer == raw(v); });
    g_refused.viewDone(idOf(raw(v)));
    midi::viewerGone(raw(v));
}

} // namespace cuantify::cubase::rt
