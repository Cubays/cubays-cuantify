#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// The MIDI functions (Quantize, Transpose, Velocity ...) on a range that is limited to pitches. Each of them walks the notes of a
// part with an event iterator and a filter of its own that knows the time span only. While one of the functions listed here
// runs for a limited range, its iterators get a filter of ours around Cubase's: a note passes when the range held it as the
// function began, so what changes is what was shown as selected. Functions not listed are never filtered: some need every
// note of a part (Dissolve Part, Repeat Loop, bounce, Merge Tempo).
#include "range_tool.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <intrin.h>
#include <iterator>
#include <memory>
#include <string>
#include <vector>
#include "events.h"
#include "midi_editor.h"
#include "range_state.h"

namespace cuantify::cubase::rt {

using namespace detail;
using namespace tp;
using namespace state;

namespace {

using MidiCommandFn = uint64_t (__fastcall*)(void* methods, void* ctxHolder, void* step, uint8_t checkOnly);
using SetFilterFn   = uint64_t (__fastcall*)(void* iterator, void* filter);
using NewIteratorFn = void*    (__fastcall*)(void* part, int32_t mode);

MidiCommandFn o_midiCommand = nullptr;
SetFilterFn   o_setFilter   = nullptr;
NewIteratorFn o_newIterator = nullptr;

struct MidiFunction { const char* name; uintptr_t start; };
MidiFunction g_functions[] = {
    { "MidiEdit::quantize", 0 },
    { "MidiEdit::quantizeLengths", 0 },
    { "MidiEdit::quantizeEnds", 0 },
    { "MidiEdit::undoQuantize", 0 },
    { "MidiEdit::freezeQuantize", 0 },
    { "MidiEdit::transpose", 0 },
    { "MidiEdit::velocity", 0 },
    { "MidiEdit::fixedVelocity", 0 },
    { "MidiEdit::fixedLengths", 0 },
    { "MidiEdit::freezeLength", 0 },
    { "MidiEdit::legato", 0 },
    { "MidiEdit::legatoSliding", 0 },
    { "MidiEdit::oNoteConversion", 0 },
    { "MidiEdit::deleteNotes", 0 },
    { "MidiEdit::deleteOverlaps", 0 },
    { "MidiEdit::restrictPolyphony", 0 },
    { "MidiEdit::reverse", 0 },
    { "MidiEdit::mirror", 0 },
    { "MidiEdit::mapToChordTrack", 0 },
    { "MidiEdit::logicalPreset", 0 },
};

struct NoteGate;

// One MIDI command that runs for a view with a limited range.
struct MidiRun {
    struct Held { void* note; int32_t row; };

    void*                                  viewer;
    void*                                  range     = nullptr;
    bool                                   collected = false;
    bool                                   nothing   = false;   // after a fault, or the range is gone: no event at all
    bool                                   fault     = false;   // while an event was looked at
    bool                                   transposed = false;  // the transpose display is on
    uint64_t                               step      = 0;       // the undo step Cubase added for it; not kept alive
    std::vector<Held>                      held;                // the range's notes as the first function began, by address
    std::vector<std::unique_ptr<NoteGate>> gates;               // they live as long as Cubase's iterators

    explicit MidiRun(void* v) : viewer(v) {}
    MidiRun(const MidiRun&) = delete;
    MidiRun& operator=(const MidiRun&) = delete;
    ~MidiRun() { for (const Held& h : held) vcall<uint32_t>(h.note, kVslotRelease); }

    bool holds(const void* note) const
    {
        const auto it = std::lower_bound(held.begin(), held.end(), note, [](const Held& h, const void* n) { return h.note < n; });
        return it != held.end() && it->note == note;
    }
};
std::atomic<MidiRun*> g_run{ nullptr };                          // set on the UI thread; other threads only see that one runs
RangeSteps            g_steps;

// --- the filter around Cubase's own (`inner`, null = none). Cubase borrows it: the run owns and frees it. ---
struct NoteGate {
    void* const* vtable;
    MidiRun*     run;
    void*        inner;
};

bool leftOut(MidiRun& run, void* event)
{
    if (run.nothing) return true;
    __try {
        if (isNote(event)) return !run.holds(event);
        if (!isLyric(event)) return false;
        void* note = lyricNote(run.viewer, event);
        return !note || !run.holds(note);
    } __except (g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        run.fault = run.nothing = true;
        return true;
    }
}

void* __fastcall gateDtor(NoteGate* g, uint32_t) { return g; }
uint8_t __fastcall gateAccept(NoteGate* g, void* event)
{
    if (leftOut(*g->run, event)) return 0;
    return g->inner ? vcall<uint8_t>(g->inner, kVslotFilterAccept, event) : 1;
}
void* const kGateVtable[] = { reinterpret_cast<void*>(&gateDtor), reinterpret_cast<void*>(&gateAccept) };

// --- which function asks ---
// The first instruction of the function an address of Cubase is in, or 0.
uintptr_t functionStart(uintptr_t at)
{
    DWORD64 base = 0;
    const RUNTIME_FUNCTION* f = RtlLookupFunctionEntry(at, &base, nullptr);
    while (f) {                                      // a part of a function that was split points to the part before it
        const auto* unwind = reinterpret_cast<const uint8_t*>(base + f->UnwindData);
        if (!((unwind[0] >> 3) & UNW_FLAG_CHAININFO)) return base + f->BeginAddress;
        f = reinterpret_cast<const RUNTIME_FUNCTION*>(unwind + 4 + size_t{ (unwind[2] + 1u) & ~1u } * 2);
    }
    return 0;
}

bool isListed(uintptr_t start)
{
    return start && std::any_of(std::begin(g_functions), std::end(g_functions), [&](const MidiFunction& f) { return f.start == start; });
}

// Called by one of our MIDI functions? `caller` = the detour's return address; it is not in Cubase when another mod's detour sits
// in between, then the first one on the stack that is.
bool calledByMidiFunction(void* caller)
{
    const auto& code = cubays::native::hostCode();
    uintptr_t at = reinterpret_cast<uintptr_t>(caller);
    if (!code.contains(at)) {
        void* stack[12];
        const USHORT n = RtlCaptureStackBackTrace(1, static_cast<DWORD>(std::size(stack)), stack, nullptr);
        void** end = stack + n;
        void** hit = std::find_if(stack, end, [&](void* a) { return code.contains(reinterpret_cast<uintptr_t>(a)); });
        if (hit == end) return false;
        at = reinterpret_cast<uintptr_t>(*hit);
    }
    return isListed(functionStart(at));
}

// --- the run ---
bool isLimited(const MidiRun& run)
{
    const ViewRange* v = viewState(run.viewer);
    return v && v->range && limitOf(run.viewer);
}

// The notes the range holds now. A dialog may have been open since the command began, so the view is looked up again.
void collect(MidiRun& run)
{
    run.collected = true;
    if (run.nothing) return;
    void* events = nullptr;
    bool  ok     = false;
    guarded("a MIDI function", [&] {
        if (!isLimited(run)) return;
        run.range      = viewState(run.viewer)->range;
        run.transposed = me::transposeDisplayActive(as<Viewer>(run.viewer));
        ok             = true;
    });
    if (ok) {
        vcall<void>(run.range, kVslotRangeStale);                // Cubase fills it again here, through the view's filter (ours)
        events = vcall<void*>(run.range, kVslotRangeEvents);
    }
    ok = events && g_on;
    if (ok) {
        ok = guarded("a MIDI function", [&] {
            while (!vcall<uint8_t>(events, kVslotListIterDone)) {
                void* event = vcall<void*>(events, kVslotListIterNext);
                if (!isNote(event)) continue;
                run.held.push_back({ event, rowOf(run.viewer, event, run.transposed) });
                vcall<uint32_t>(event, kVslotAddRef);
            }
        });
    }
    if (events) vcall<void*>(events, kVslotListIterDelete, uint32_t{ 1 });
    std::sort(run.held.begin(), run.held.end(), [](const MidiRun::Held& a, const MidiRun::Held& b) { return a.note < b.note; });
    if (!ok) run.nothing = true;
}

NoteGate* gateFor(MidiRun& run, void* inner)
{
    if (!run.collected) collect(run);
    run.gates.push_back(std::make_unique<NoteGate>(NoteGate{ kGateVtable, &run, inner }));
    return run.gates.back().get();
}

uint64_t __fastcall hkSetFilter(void* iterator, void* filter)
{
    MidiRun* run = g_run.load(std::memory_order_relaxed);
    if (run && onUi() && calledByMidiFunction(_ReturnAddress())) filter = gateFor(*run, filter);
    return o_setFilter(iterator, filter);
}

// Some set no filter, or none for a second walk (Reverse, Mirror): the iterator has ours from the start.
void* __fastcall hkNewIterator(void* part, int32_t mode)
{
    void* iterator = o_newIterator(part, mode);
    MidiRun* run = g_run.load(std::memory_order_relaxed);
    if (run && iterator && onUi() && calledByMidiFunction(_ReturnAddress())) o_setFilter(iterator, gateFor(*run, nullptr));
    return iterator;
}

// The range follows its notes: when the function changed a pitch, the rows are the ones its notes are on now.
void followNotes(const MidiRun& run)
{
    if (!isLimited(run)) return;
    ViewRange& v = *viewState(run.viewer);
    if (v.range != run.range) return;
    vcall<void>(v.range, kVslotRangeStale);                      // collect() filled it, maybe with notes that are deleted now
    bool      moved = false;
    PitchLimit now;
    now.on = true;
    for (const MidiRun::Held& h : run.held) {
        const int32_t row = rowOf(run.viewer, h.note, run.transposed);
        moved |= row != h.row;
        now.rows.add(row);
    }
    if (!moved || now == v.rows.limit()) return;
    if (run.step) g_steps.ran({ run.step, idOf(run.viewer), v.rows.span(), v.rows.limit().rows, now.rows });
    v.rows.set(now);
    repaint(v.range);
}

// 0 = as in Cubase, 1 = for a limited range (`viewer` = the editor it is in), 2 = nothing may change.
// The command may come from another view than the editor: a controller lane that has the focus runs it on the editor's range.
// So the selection is asked for as Cubase's functions do it, and the editor is the one that shows it.
int planRun(void* ctxHolder, void*& viewer)
{
    int plan = 2;
    guarded("a MIDI function", [&] {
        void* range = vcall<void*>(ctxHolder, kVslotHolderGetSel);
        if (range && g_refused.holdsRange(idOf(range))) return;
        viewer = range ? viewerShowing(range) : nullptr;
        plan   = viewer && limitOf(viewer) ? 1 : 0;
    });
    return plan;
}

uint64_t __fastcall hkMidiCommand(void* methods, void* ctxHolder, void* step, uint8_t checkOnly)
{
    if (checkOnly || !onUi()) return o_midiCommand(methods, ctxHolder, step, checkOnly);
    void* viewer   = nullptr;
    const int plan = editsWatched() ? planRun(ctxHolder, viewer) : 0;
    MidiRun* outer = g_run.load(std::memory_order_relaxed);
    if (!plan && !outer) return o_midiCommand(methods, ctxHolder, step, checkOnly);

    MidiRun run(viewer);
    run.nothing = plan == 2;
    struct Leave {
        MidiRun* outer;
        ~Leave() { g_run.store(outer, std::memory_order_relaxed); }
    };
    uint64_t r;
    {
        Leave leave{ outer };
        g_run.store(plan ? &run : nullptr, std::memory_order_relaxed);
        r = o_midiCommand(methods, ctxHolder, step, checkOnly);
    }
    if (run.fault && g_on) partOff("a MIDI function");
    if (g_on && !run.held.empty()) guarded("a MIDI function", [&] { followNotes(run); });
    return r;
}

// Undo and redo of such a step. Cubase puts the notes back and leaves the range alone.
void followStep(void* step, bool undo)
{
    if (!onUi() || !g_on || g_steps.empty()) return;
    guarded("undo", [&] {
        const RangeStep* s = g_steps.find(idOf(step));
        ViewRange* v = s ? viewState(reinterpret_cast<void*>(s->view)) : nullptr;
        if (!v) return;
        if (undo) {
            g_steps.join(s->step, v->rows.limit().rows);
            s = g_steps.find(idOf(step));
        }
        if (v->rows.follow(*s, undo) && v->range) repaint(v->range);
    });
}

} // namespace

namespace midi {

#define CQ_HOOK(sym, detour, orig) { sym, reinterpret_cast<void*>(&detour), reinterpret_cast<void**>(&orig) }
const HookBinding kHooks[] = {
    CQ_HOOK("MMidiEditMethods::perform",  hkMidiCommand, o_midiCommand),
    CQ_HOOK("MEventIterator::setFilter",  hkSetFilter,   o_setFilter),
    CQ_HOOK("MPart::newEventIterator",    hkNewIterator, o_newIterator),
};
#undef CQ_HOOK
const size_t kHookCount = std::size(kHooks);

bool setFunction(const char* name, const void* at)
{
    for (MidiFunction& f : g_functions) {
        if (std::strcmp(f.name, name) != 0) continue;
        f.start = functionStart(reinterpret_cast<uintptr_t>(at));
        return true;
    }
    return false;
}

bool functionsSet()
{
    return std::all_of(std::begin(g_functions), std::end(g_functions), [](const MidiFunction& f) { return f.start != 0; });
}

void viewerGone(void* viewer) { g_steps.forgetView(idOf(viewer)); }
void clear() { g_steps.clear(); }

} // namespace midi

void stepUndone(EditStep* step) { followStep(raw(step), true); }
void stepRedone(EditStep* step) { followStep(raw(step), false); }

// Some functions add a step of their own instead of the command's, so the step is taken from here.
void stepAdded(EditStep* step)
{
    MidiRun* run = g_run.load(std::memory_order_relaxed);
    if ((!run && g_steps.empty()) || !onUi()) return;
    if (run) run->step = idOf(step);
    guarded("a new step", [&] {
        const RangeStep* old = g_steps.find(idOf(step));         // it was freed, the new one is at its address
        if (!old) return;
        const ViewRange* v = viewState(reinterpret_cast<void*>(old->view));
        g_steps.replaced(old->step, v ? v->rows.limit().rows : PitchRows{});
    });
}

} // namespace cuantify::cubase::rt
