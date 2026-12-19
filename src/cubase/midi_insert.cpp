#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "midi_insert.h"

#include <cmath>
#include <iterator>
#include "events.h"
#include "internal.h"

namespace cuantify::cubase::mi {

using namespace detail;
using namespace tp;

namespace {

// MCommand::doCmd (0x2724CF0) / MCommand::undoCmd (0x2724D40) states.
constexpr int32_t kCmdStateReady  = 0;
constexpr int32_t kCmdStateDone   = 1;
constexpr int32_t kCmdStateUndone = 2;

// PMidiViewer::audition(on, note, ctx, oneShotOrChord, force) arguments.
constexpr uint8_t kAuditionOn    = 1;
constexpr uint8_t kAuditionChord = 1;

// FString::assign(src, len, isWide) arguments: the whole 0-terminated UTF-16 string (as 1.2.0 passed them).
constexpr int32_t kFStringLenWhole = -1;
constexpr uint8_t kFStringWide     = 1;

using ToStringFn      = void    (__fastcall*)(void* self, void* fstrOut);
using SetIntFn        = void    (__fastcall*)(void* self, int32_t value);
using FromStringFn    = void    (__fastcall*)(void* ifaceSelf, const void* strArg);
using GetInsertLenFn  = double  (__fastcall*)(void* viewer, double partStart, double draggedLen, int32_t pitch);
using ResolveSnapFn   = double  (__fastcall*)(void* snap, double start, void* tempoMap, double draggedLen, void** ioQuant);
using GetInsertVelFn  = int32_t (__fastcall*)(void* viewer, int32_t pitch);
using AdapterRunFn    = uint8_t (__fastcall*)(void* adapter);
using OnStartFn       = void    (__fastcall*)(void* state);
using OnMoveFn        = void    (__fastcall*)(void* state, const int32_t* ptXY, uint32_t mods);
using OnDragLenFn     = void    (__fastcall*)(void* state, int32_t curX, uint32_t mods);
using InsertNoteFn    = void*   (__fastcall*)(void* state, double partStart, double length, int32_t pitch, int32_t velocity);
using ComputePitchFn  = int32_t (__fastcall*)(void* state, int32_t mouseY, double projTime);
using OnPaintMoveFn   = uint8_t (__fastcall*)(void* viewer, void* tool, const int32_t* ptXY);
using DoCurveManipFn  = int32_t (__fastcall*)(void* viewer, void* action);
using ChordRunFn      = uint8_t (__fastcall*)(void* manip);
using ChordDragLenFn  = void    (__fastcall*)(void* manip, void* viewer, void* ctx, int32_t curX);
using WriteProjectFn  = void    (__fastcall*)(void* setup, void* project);
using WritePrefsFn    = uint8_t (__fastcall*)(void* setup, void* attrs);
using WriteArchiveFn  = uint8_t (__fastcall*)(void* setup, void* archive);
using ReadProjectFn   = void    (__fastcall*)(void* setup, void* project);
using ReadPrefsFn     = uint8_t (__fastcall*)(void* setup, void* attrs);
using ReadArchiveFn   = uint8_t (__fastcall*)(void* setup, void* archive);
using ReadEditSetFn   = uint8_t (__fastcall*)(void* self, void* archive);
using IntSetIntFn     = void    (__fastcall*)(void* intValue, int32_t value);
using FStringAssignFn = void    (__fastcall*)(void* fstr, const char16_t* src, int32_t len, uint8_t isWide);

Handlers g_h{};

ToStringFn     g_origToString     = nullptr;
SetIntFn       g_origSetInt       = nullptr;
FromStringFn   g_origFromString   = nullptr;
GetInsertLenFn g_origGetInsLen    = nullptr;
ResolveSnapFn  g_origResolve      = nullptr;
GetInsertVelFn g_origGetInsVel    = nullptr;
AdapterRunFn   g_origAdapterRun   = nullptr;
OnStartFn      g_origOnStart      = nullptr;
OnMoveFn       g_origOnMove       = nullptr;
OnDragLenFn    g_origOnDragLen    = nullptr;
ComputePitchFn g_origComputePitch = nullptr;
OnPaintMoveFn  g_origPaintMove    = nullptr;
DoCurveManipFn g_origDoCurve      = nullptr;
ChordRunFn     g_origChordRun     = nullptr;
ChordDragLenFn g_origChordDrag    = nullptr;
WriteProjectFn g_origWriteProj    = nullptr;
WritePrefsFn   g_origWritePrefs   = nullptr;
WriteArchiveFn g_origWriteArch    = nullptr;
ReadProjectFn  g_origReadProj     = nullptr;
ReadPrefsFn    g_origReadPrefs    = nullptr;
ReadArchiveFn  g_origReadArch     = nullptr;
ReadEditSetFn  g_origReadEditSet  = nullptr;
IntSetIntFn    g_origIntSetInt    = nullptr;

void __fastcall hkToString(void* self, void* fstrOut) { g_h.snapToString(as<SnapValue>(self), as<Text>(fstrOut)); }
void __fastcall hkSetInt(void* self, int32_t value) { g_h.snapSetInt(as<SnapValue>(self), value); }
void __fastcall hkFromString(void* ifaceSelf, const void* strArg) { g_h.snapFromString(as<Object>(ifaceSelf), strArg); }
double __fastcall hkGetInsertLength(void* viewer, double partStart, double draggedLen, int32_t pitch)
{
    return g_h.getInsertLength(as<Viewer>(viewer), partStart, draggedLen, pitch);
}
double __fastcall hkResolve(void* snap, double start, void* tempoMap, double draggedLen, void** ioQuant)
{
    return g_h.snapResolve(as<LengthSnap>(snap), start, as<Object>(tempoMap), draggedLen, ioQuant);
}
int32_t __fastcall hkGetInsertVelocity(void* viewer, int32_t pitch) { return g_h.getInsertVelocity(as<Viewer>(viewer), pitch); }
uint8_t __fastcall hkAdapterRun(void* adapter) { return g_h.insertRun(as<InsertRun>(adapter)); }
void __fastcall hkOnStart(void* state) { g_h.gestureStart(as<Gesture>(state)); }
void __fastcall hkOnMove(void* state, const int32_t* ptXY, uint32_t mods) { g_h.gestureMove(as<Gesture>(state), ptXY, mods); }
void __fastcall hkOnDragLength(void* state, int32_t curX, uint32_t mods) { g_h.gestureDragLength(as<Gesture>(state), curX, mods); }
int32_t __fastcall hkComputePitch(void* state, int32_t mouseY, double projTime) { return g_h.gesturePitch(as<Gesture>(state), mouseY, projTime); }
uint8_t __fastcall hkPaintMove(void* viewer, void* tool, const int32_t* ptXY) { return g_h.paintMove(as<Viewer>(viewer), as<Tool>(tool), ptXY); }
int32_t __fastcall hkDoCurve(void* viewer, void* action) { return g_h.curveManipulation(as<Viewer>(viewer), as<Object>(action)); }
uint8_t __fastcall hkChordRun(void* manip) { return g_h.chordRun(as<Manip>(manip)); }
void __fastcall hkChordDragLength(void* manip, void* viewer, void* ctx, int32_t curX)
{
    g_h.chordDragLength(as<Manip>(manip), as<Viewer>(viewer), as<EditCtx>(ctx), curX);
}
void __fastcall hkWriteProject(void* setup, void* project) { g_h.writeProject(as<Object>(setup), as<Object>(project)); }
uint8_t __fastcall hkWritePrefs(void* setup, void* attrs) { return g_h.writePrefs(as<Object>(setup), as<Object>(attrs)); }
uint8_t __fastcall hkWriteArchive(void* setup, void* archive) { return g_h.writeArchive(as<Object>(setup), as<Object>(archive)); }
void __fastcall hkReadProject(void* setup, void* project) { g_h.readProject(as<Object>(setup), as<Object>(project)); }
uint8_t __fastcall hkReadPrefs(void* setup, void* attrs) { return g_h.readPrefs(as<Object>(setup), as<Object>(attrs)); }
uint8_t __fastcall hkReadArchive(void* setup, void* archive) { return g_h.readArchive(as<Object>(setup), as<Object>(archive)); }
uint8_t __fastcall hkReadEditSettings(void* self, void* archive) { return g_h.readEditSettings(as<Object>(self), as<Object>(archive)); }
void __fastcall hkIntValueSetInt(void* self, int32_t value) { g_h.intValueSetInt(as<IntValue>(self), value); }

void* midiSetup()
{
    if (!g_sym.midiSetup) return nullptr;
    return *static_cast<void* const*>(g_sym.midiSetup);
}

// Mirrors MCommand::doCmd (0x2724CF0) & MCommand::undoCmd (0x2724D40) state machine.
inline bool doMCommand(void* cmd)
{
    if (!cmd) return false;
    vcall<void>(cmd, kVslotCmdSetState, kCmdStateReady);
    uint8_t ok = vcall<uint8_t>(cmd, kVslotCmdDoIt);
    if (ok) vcall<void>(cmd, kVslotCmdSetState, kCmdStateDone);
    return ok != 0;
}

inline bool undoMCommand(void* cmd)
{
    if (!cmd) return false;
    vcall<void>(cmd, kVslotCmdSetState, kCmdStateDone);
    uint8_t ok = vcall<uint8_t>(cmd, kVslotCmdUndoIt);
    if (ok) vcall<void>(cmd, kVslotCmdSetState, kCmdStateUndone);
    return ok != 0;
}

// Helpers to drop and restore out-of-range extra notes cleanly during Alt-pitch drag.
void eraseStateInsertedNote(void* state, void* note)
{
    if (!state || !note) return;
    void** begin = field<void**>(state, kOffStateInsertedBegin);
    void**& end  = *fieldPtr<void**>(state, kOffStateInsertedEnd);
    if (!begin || end <= begin) return;
    for (void** p = begin; p < end; ++p) {
        if (*p == note) {
            for (void** q = p + 1; q < end; ++q) *(q - 1) = *q;
            --end;
            break;
        }
    }
}

void pushStateInsertedNote(void* state, void* note)
{
    if (!state || !note) return;
    void** begin = field<void**>(state, kOffStateInsertedBegin);
    void**& end  = *fieldPtr<void**>(state, kOffStateInsertedEnd);
    void** cap   = field<void**>(state, kOffStateInsertedCap);
    if (!begin || !end || end >= cap) return;
    for (void** p = begin; p < end; ++p) {
        if (*p == note) return;
    }
    *end = note;
    ++end;
}

// Temporarily points only this viewer's PMidiLengthSnap* (+0x468) at a stack-local stock
// copy (value = 0 / Quantize Link); the destructor puts the viewer's own back, also when an
// exception unwinds through the call. Never mutates the shared global PMidiLengthSnap and
// never holds a mutex across calls into Cubase.
struct ScopedViewerSnapSwap {
    void**               slotPtr  = nullptr;
    void*                origSnap = nullptr;
    LocalStockLengthSnap localStock{};
    bool                 swapped  = false;

    explicit ScopedViewerSnapSwap(void* viewer)
    {
        if (!viewer) return;
        slotPtr  = fieldPtr<void*>(viewer, kOffViewerLengthSnap);
        origSnap = *slotPtr;
        if (origSnap) {
            localStock.vptr     = *reinterpret_cast<void* const*>(origSnap);
            localStock.refCount = 1;
            localStock.pad0C    = 0;
            localStock.value    = static_cast<int16_t>(kQuantizeLinkIndex);
            localStock.pad12    = 0;
            localStock.pad14    = 0;
            *slotPtr            = &localStock;
            swapped             = true;
        }
    }
    ~ScopedViewerSnapSwap()
    {
        if (swapped && slotPtr && *slotPtr == &localStock) {
            *slotPtr = origSnap;
        }
    }
    ScopedViewerSnapSwap(const ScopedViewerSnapSwap&) = delete;
    ScopedViewerSnapSwap& operator=(const ScopedViewerSnapSwap&) = delete;
};

} // namespace

// --- the global Length Quantize value ---
SnapValue* globalSnap()
{
    void* setup = midiSetup();
    if (!setup) return nullptr;
    return as<SnapValue>(field<void*>(setup, kOffSetupLengthSnap));
}

SnapValue* snapOfValueInterface(Object* iface) { return as<SnapValue>(static_cast<char*>(raw(iface)) - kOffSnapValIValueSubobj); }
int32_t snapValue(SnapValue* s) { return field<int32_t>(raw(s), kOffSnapValValue); }
void setSnapValueSilently(SnapValue* s, int32_t value) { *fieldPtr<int32_t>(raw(s), kOffSnapValValue) = value; }

void setSnapValue(SnapValue* s, int32_t value)
{
    if (!s) return;
    if (g_origSetInt) g_origSetInt(raw(s), value);
    else vcall<void>(raw(s), kVslotValueSetInt, value);
}

uint32_t snapFlags(SnapValue* s) { return field<uint32_t>(raw(s), kOffSnapValFlags); }
int32_t snapMax(SnapValue* s) { return field<int32_t>(raw(s), kOffSnapValMax); }
void setSnapMax(SnapValue* s, int32_t max) { *fieldPtr<int32_t>(raw(s), kOffSnapValMax) = max; }

void assignText(Text* out, const char16_t* text)
{
    reinterpret_cast<FStringAssignFn>(g_sym.fstringAssign)(raw(out), text, kFStringLenWhole, kFStringWide);
}

// --- a viewer's Length Quantize object ---
int32_t viewerSnapIndex(Viewer* v)
{
    if (!v) return -1;
    void* snap = field<void*>(raw(v), kOffViewerLengthSnap);
    return snap ? field<int16_t>(snap, kOffLengthSnapIdx) : -1;
}

int32_t lengthSnapIndex(LengthSnap* s) { return field<int16_t>(raw(s), kOffLengthSnapIdx); }

// The stock getInsertLength with this viewer's Length Quantize swapped for a stock copy
// (ScopedViewerSnapSwap): lock-free, per viewer, restored when the call leaves.
double originalInsertLengthStock(Viewer* v, double partStart, double draggedLen, int32_t pitch)
{
    void* viewer = raw(v);
    ScopedViewerSnapSwap swapGuard(viewer);
    return g_origGetInsLen(viewer, partStart, draggedLen, pitch);
}

// Stack-local 24-byte stock copy (value = 0 / Quantize Link): zero locks, zero mutation.
// Honours *ioQuant release semantics automatically via g_origResolve.
double originalResolveStock(LengthSnap* s, double start, Object* tempoMap, double draggedLen, void** ioQuant)
{
    void* snap = raw(s);
    LocalStockLengthSnap localStock{
        *reinterpret_cast<void* const*>(snap),
        1, 0,
        static_cast<int16_t>(kQuantizeLinkIndex),
        0, 0
    };
    return g_origResolve(&localStock, start, raw(tempoMap), draggedLen, ioQuant);
}

// Cubase's own insert length for a click at `partStart` (part-relative, in `ctx` units), in `ctx` units. getInsertLength
// reads the viewer's ACTIVE part, which is not the hovered one when several parts show: it is asked with the active part's
// start and the length is carried over through project time (parts with another time base: no answer). False = no
// active part (the stock code would dereference it) or no usable length.
bool stockInsertLength(Viewer* v, EditCtx* ctx, double partStart, int32_t pitch, double& outLen)
{
    EditCtx* active = ev::activeContext(v);
    if (!active || !ctx) return false;
    double aStart = partStart;
    if (active != ctx) {
        if (ev::contextIsLinear(active) != ev::contextIsLinear(ctx)) return false;
        aStart = ev::projectToPart(active, ev::partToProject(ctx, partStart));
        if (!std::isfinite(aStart)) return false;
    }
    double stock = vcall<double>(raw(v), kVslotViewerGetInsLen, aStart, 0.0, pitch);
    stock = sanitizeStockInsertLength(stock, ev::contextIsLinear(active));
    if (active == ctx) { outLen = stock; return true; }
    double here = ev::projectToPart(ctx, ev::partToProject(active, aStart + stock)) - partStart;
    if (!(std::isfinite(here) && here > 0.0)) return false;
    outLen = here;
    return true;
}

// --- the toolbar Insert Velocity box ---
IntValue* toolbarVelocityBox()
{
    void* setup = midiSetup();
    return as<IntValue>(setup ? field<void*>(setup, kOffSetupInsertVelocity) : nullptr);
}

int32_t intValue(IntValue* v) { return field<int32_t>(raw(v), kOffIntValueValue); }
bool isIntValue(IntValue* v) { return isTypeOf(raw(v), "Binding::IntValue"); }

// --- the click-insert gesture ---
Gesture* runGesture(InsertRun* run) { return as<Gesture>(field<void*>(raw(run), kOffAdapterState)); }
ViewerAdapter* gestureViewerAdapter(Gesture* g) { return as<ViewerAdapter>(field<void*>(raw(g), kOffStateViewerAdapter)); }
Viewer* adapterViewer(ViewerAdapter* a) { return a ? as<Viewer>(field<void*>(raw(a), kOffViewerAdapterViewer)) : nullptr; }

Object* adapterSelectionView(ViewerAdapter* a)
{
    if (!a) return nullptr;
    void* view = field<void*>(raw(a), kOffViewerAdapterTimeVw);
    if (!view) view = field<void*>(raw(a), kOffViewerAdapterViewer);
    return as<Object>(view);
}

int32_t gestureDownX(Gesture* g) { return field<int32_t>(raw(g), kOffStateDownX); }
int32_t gestureAltCounter(Gesture* g) { return field<int32_t>(raw(g), kOffStateAltCounter); }
uint32_t gestureMods(Gesture* g) { return field<uint32_t>(raw(g), kOffStateMods); }
uint32_t gestureBaselineVelocity(Gesture* g) { return field<uint32_t>(raw(g), kOffStateBaseVelocity); }
EditCtx* gestureContext(Gesture* g) { return as<EditCtx>(field<void*>(raw(g), kOffStateEditCtx)); }
Note* gestureAnchor(Gesture* g) { return as<Note>(field<void*>(raw(g), kOffStateAnchorNote)); }

CommandList* gestureCommands(Gesture* g)
{
    void* macroCmd = field<void*>(raw(g), kOffStateMacroCmd);
    return as<CommandList>(macroCmd ? subobject(macroCmd, kOffMacroCmdList) : nullptr);
}

Note* insertNote(Gesture* g, double partStart, double length, int32_t pitch, int32_t velocity)
{
    return as<Note>(reinterpret_cast<InsertNoteFn>(g_sym.insertNote)(raw(g), partStart, length, pitch, velocity));
}

Command* lastInsertCommandFor(CommandList* listH, Note* n)
{
    void* macroList = raw(listH);
    if (!macroList) return nullptr;
    int32_t cmdCount = vcall<int32_t>(macroList, kVslotSelListCount);
    if (cmdCount > 0) {
        void* lastCmd = vcall<void*>(macroList, kVslotSelAt, cmdCount - 1);
        if (lastCmd && isTypeOf(lastCmd, "MInsertCommand") && field<void*>(lastCmd, kOffInsertCmdEvent) == raw(n)) {
            return as<Command>(lastCmd);
        }
    }
    return nullptr;
}

bool detachStamped(Gesture* g, CommandList* listH, Selection* sel, Note* n, Command* insertCmd)
{
    void* state = raw(g);
    void* macroList = raw(listH);
    void* note = raw(n);
    void* cmd = raw(insertCmd);

    if (sel && ev::selectionAcceptsNotes(sel)) {
        ev::selectionRemove(sel, n);
    }
    eraseStateInsertedNote(state, note);

    // Hold a reference across CmDLinkedList::removePointer (which releases the list's reference).
    vcall<uint32_t>(cmd, kVslotAddRef);
    uint8_t removed = vcall<uint8_t>(macroList, kVslotSelRemove, cmd);
    if (!removed) {
        // Not in macroList — balance our addRef and abort drop cleanly.
        vcall<uint32_t>(cmd, kVslotRelease);
        pushStateInsertedNote(state, note);
        if (sel && ev::selectionAcceptsNotes(sel)) {
            ev::selectionAdd(sel, n);
        }
        return false;
    }

    undoMCommand(cmd);
    return true;
}

bool reattachStamped(Gesture* g, CommandList* listH, Selection* sel, Note* n, Command* insertCmd)
{
    void* macroList = raw(listH);
    void* cmd = raw(insertCmd);
    if (!doMCommand(cmd)) return false;

    uint16_t ownMode = field<uint16_t>(macroList, kOffListOwnMode);
    vcall<uint8_t>(macroList, kVslotSelAdd, cmd);
    if (ownMode == kListOwnRefCounted) {
        // Mode 2 (kRefCounted) called addRef inside add(); release our temporary detached ref.
        vcall<uint32_t>(cmd, kVslotRelease);
    }
    // Mode 1 (kOwned, verified on MMacroCommand::ctor @ 0x271BB36): macroList took ownership of our 1 ref.

    pushStateInsertedNote(raw(g), raw(n));
    if (sel && ev::selectionAcceptsNotes(sel)) {
        ev::selectionAdd(sel, n);
    }
    return true;
}

// MInsertCommand state == 2 (kUndone), ownsEvent == 1: release() destroys both
// MInsertCommand and its detached MMidiNote through Cubase's own allocator.
void releaseCommand(Command* cmd) { vcall<uint32_t>(raw(cmd), kVslotRelease); }

// --- chord audition ---
bool feedbackOn(ViewerAdapter* a) { return vcall<uint8_t>(raw(a), kVslotAdapterFeedbackOn) != 0; }

void audition(Viewer* v, Note* n, EditCtx* ctx, bool held)
{
    vcall<void>(raw(v), kVslotViewerAudition, kAuditionOn, raw(n), raw(ctx), kAuditionChord,
                static_cast<uint8_t>(held ? 0 : 1));
}

uint8_t setChainAudition(Viewer* v, bool held)
{
    uint8_t* flag = fieldPtr<uint8_t>(raw(v), kOffViewerChainAudition);
    uint8_t saved = *flag;
    if (held) *flag = 1;
    return saved;
}

void restoreChainAudition(Viewer* v, uint8_t saved) { *fieldPtr<uint8_t>(raw(v), kOffViewerChainAudition) = saved; }

// --- other insert tools ---
int32_t chordDownX(Manip* chordManip) { return field<int32_t>(raw(chordManip), kOffChordDownX); }

void setChordVelocity(Manip* chordManip, int32_t v)
{
    void* manip = raw(chordManip);
    *fieldPtr<int32_t>(manip, kOffChordVel) = v;
    void* helper = field<void*>(manip, kOffChordHelper);
    if (helper) {
        *fieldPtr<int32_t>(helper, kOffChordHelperVel) = v;
    }
}

bool activeCurveToolMode(Viewer* v, int32_t& outMode)
{
    void* activeTool = field<void*>(raw(v), kOffViewerActiveTool);
    if (!activeTool || !isExactClass(activeTool, "PCurveTool")) return false;
    outMode = field<int32_t>(activeTool, kOffCurveToolMode);
    return true;
}

// --- hooks ---
void setHandlers(const Handlers& h) { g_h = h; }

namespace original {
void snapToString(SnapValue* s, Text* out) { g_origToString(raw(s), raw(out)); }
void snapSetInt(SnapValue* s, int32_t value) { g_origSetInt(raw(s), value); }
void snapFromString(Object* iface, const void* str) { g_origFromString(raw(iface), str); }
double getInsertLength(Viewer* v, double partStart, double draggedLen, int32_t pitch) { return g_origGetInsLen(raw(v), partStart, draggedLen, pitch); }
double snapResolve(LengthSnap* s, double start, Object* tempoMap, double draggedLen, void** ioQuant)
{
    return g_origResolve(raw(s), start, raw(tempoMap), draggedLen, ioQuant);
}
int32_t getInsertVelocity(Viewer* v, int32_t pitch) { return g_origGetInsVel ? g_origGetInsVel(raw(v), pitch) : 100; }
uint8_t insertRun(InsertRun* run) { return g_origAdapterRun(raw(run)); }
void gestureStart(Gesture* g) { g_origOnStart(raw(g)); }
void gestureMove(Gesture* g, const int32_t* ptXY, uint32_t mods) { g_origOnMove(raw(g), ptXY, mods); }
void gestureDragLength(Gesture* g, int32_t curX, uint32_t mods) { g_origOnDragLen(raw(g), curX, mods); }
uint8_t paintMove(Viewer* v, Tool* tool, const int32_t* ptXY) { return g_origPaintMove(raw(v), raw(tool), ptXY); }
int32_t curveManipulation(Viewer* v, Object* action) { return g_origDoCurve(raw(v), raw(action)); }
uint8_t chordRun(Manip* m) { return g_origChordRun(raw(m)); }
void chordDragLength(Manip* m, Viewer* v, EditCtx* ctx, int32_t curX) { g_origChordDrag(raw(m), raw(v), raw(ctx), curX); }
void writeProject(Object* setup, Object* project) { g_origWriteProj(raw(setup), raw(project)); }
uint8_t writePrefs(Object* setup, Object* attrs) { return g_origWritePrefs(raw(setup), raw(attrs)); }
uint8_t writeArchive(Object* setup, Object* archive) { return g_origWriteArch(raw(setup), raw(archive)); }
void readProject(Object* setup, Object* project) { g_origReadProj(raw(setup), raw(project)); }
uint8_t readPrefs(Object* setup, Object* attrs) { return g_origReadPrefs(raw(setup), raw(attrs)); }
uint8_t readArchive(Object* setup, Object* archive) { return g_origReadArch(raw(setup), raw(archive)); }
uint8_t readEditSettings(Object* self, Object* archive) { return g_origReadEditSet(raw(self), raw(archive)); }
void intValueSetInt(IntValue* v, int32_t value) { g_origIntSetInt(raw(v), value); }
int32_t gesturePitch(Gesture* g, int32_t mouseY, double projTime) { return g_origComputePitch(raw(g), mouseY, projTime); }
} // namespace original

} // namespace cuantify::cubase::mi

namespace cuantify::cubase::detail {

using namespace mi;

#define CQ_HOOK(sym, detour, orig) { sym, reinterpret_cast<void*>(&detour), reinterpret_cast<void**>(&orig) }
const HookBinding kMidiInsertHooks[] = {
    CQ_HOOK("PLengthSnapValue::toString",                 hkToString,          g_origToString),
    CQ_HOOK("PLengthSnapValue::setInt",                   hkSetInt,            g_origSetInt),
    CQ_HOOK("PLengthSnapValue::fromString",               hkFromString,        g_origFromString),
    CQ_HOOK("PMidiViewer::getInsertLength",               hkGetInsertLength,   g_origGetInsLen),
    CQ_HOOK("PMidiLengthSnap::resolve",                   hkResolve,           g_origResolve),
    CQ_HOOK("PMidiViewer::getInsertVelocity",             hkGetInsertVelocity, g_origGetInsVel),
    CQ_HOOK("MidiNoteInsertionManipulator::Adapter::run", hkAdapterRun,        g_origAdapterRun),
    CQ_HOOK("MidiNoteInsertionManipulator::onStart",      hkOnStart,           g_origOnStart),
    CQ_HOOK("MidiNoteInsertionManipulator::onMove",       hkOnMove,            g_origOnMove),
    CQ_HOOK("MidiNoteInsertionManipulator::onDragLength", hkOnDragLength,      g_origOnDragLen),
    CQ_HOOK("PKeyEditViewer::onPaintMove",                hkPaintMove,         g_origPaintMove),
    CQ_HOOK("PKeyEditViewer::doCurveManipulation",        hkDoCurve,           g_origDoCurve),
    CQ_HOOK("PChordToolManipulator::run",                 hkChordRun,          g_origChordRun),
    CQ_HOOK("PChordToolManipulator::onDragLength",        hkChordDragLength,   g_origChordDrag),
    CQ_HOOK("PMidiSetup::writeProject",                   hkWriteProject,      g_origWriteProj),
    CQ_HOOK("PMidiSetup::writePrefs",                     hkWritePrefs,        g_origWritePrefs),
    CQ_HOOK("PMidiSetup::write",                          hkWriteArchive,      g_origWriteArch),
    CQ_HOOK("PMidiSetup::readProject",                    hkReadProject,       g_origReadProj),
    CQ_HOOK("PMidiSetup::readPrefs",                      hkReadPrefs,         g_origReadPrefs),
    CQ_HOOK("PMidiSetup::read",                           hkReadArchive,       g_origReadArch),
    CQ_HOOK("PMidiEditSettings::read",                    hkReadEditSettings,  g_origReadEditSet),
    CQ_HOOK("Binding::IntValue::setInt",                  hkIntValueSetInt,    g_origIntSetInt),
    CQ_HOOK("MidiNoteInsertionManipulator::computePitch", hkComputePitch,      g_origComputePitch),
};
#undef CQ_HOOK
const size_t kMidiInsertHookCount = std::size(kMidiInsertHooks);

bool midiInsertHandlersSet()
{
    const Handlers& h = g_h;
    return h.snapToString && h.snapSetInt && h.snapFromString && h.getInsertLength && h.snapResolve &&
           h.getInsertVelocity && h.insertRun && h.gestureStart && h.gestureMove && h.gestureDragLength &&
           h.paintMove && h.curveManipulation && h.chordRun && h.chordDragLength && h.writeProject && h.writePrefs &&
           h.writeArchive && h.readProject && h.readPrefs && h.readArchive && h.readEditSettings && h.intValueSetInt &&
           h.gesturePitch;
}

} // namespace cuantify::cubase::detail
