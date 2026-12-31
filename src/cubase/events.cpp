#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "events.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include "internal.h"

namespace cuantify::cubase::ev {

using namespace detail;
using namespace tp;

namespace {

constexpr size_t   kMaxSelectionScan = 4096;   // selections above this are not scanned
constexpr int32_t  kSelModeAcceptsNotes = 1;   // MMidiEventSelection::mode() of the stock insert gesture's selection
constexpr uint32_t kNotifyEventFlag = 1;       // MPart::notifyEventChange flag the stock gestures pass
constexpr int32_t  kChangedMsg = 1;            // FObject::changed message the stock gestures send to the part
constexpr int32_t  kSetPitchArg2 = 0;          // second argument of the pitch setter (the value 1.2.0 passed)
constexpr int32_t  kEventCtxArg2 = 0;          // second argument of the holder's getContextForEvent (as 1.2.0)

using GetActiveCtxFn = void*   (__fastcall*)(void* viewerPlus0x138);
using TimeConvCtxFn  = double  (__fastcall*)(void* ctx, double t);
using SelListenersFn = void*   (__fastcall*)();
using ListenerListFn = uint8_t (__fastcall*)(void* list, void* listener);

using EditStepFn       = uint8_t (__fastcall*)(void* step);
using AddDoneFn     = uint8_t  (__fastcall*)(void* manager, void* step);
using PostSelChgFn     = uint8_t (__fastcall*)(void* view, void* sel);
using DirectSizeFn     = uint8_t (__fastcall*)(void* manip, const int32_t* ptXY);
using TrimApplyFn      = uint8_t (__fastcall*)(void* trimTool);
using VelManipRunFn    = uint8_t (__fastcall*)(void* manip);
using CtrlPaintMoveFn  = uint8_t (__fastcall*)(void* ctrlView, void* tool, const int32_t* ptXY);
using VelLaneSetNoteFn = void    (__fastcall*)(void* note, void* ctx, void* editData, double hrVel);
using CtrlDoCurveFn    = int32_t (__fastcall*)(void* ctrlView, void* action);
using ScaleCurveRunFn  = uint8_t (__fastcall*)(void* manip);
using InfoCtrlUpdateFn = void    (__fastcall*)(void* ctrl, void* sender, int32_t msg);
using ListValUpdateFn  = void    (__fastcall*)(void* self, void* sender, int32_t msg);
using LengthCmdDoItFn  = uint8_t (__fastcall*)(void* cmd);
using VertCmdDoItFn    = uint8_t (__fastcall*)(void* cmd);

Handlers g_h{};

EditStepFn       g_origStepUndo      = nullptr;
EditStepFn       g_origStepRedo      = nullptr;
AddDoneFn        g_origAddDone       = nullptr;
PostSelChgFn     g_origPostSelChg    = nullptr;
DirectSizeFn     g_origDirectSize    = nullptr;
TrimApplyFn      g_origTrimApply     = nullptr;
VelManipRunFn    g_origVelManipRun   = nullptr;
CtrlPaintMoveFn  g_origCtrlPaintMove = nullptr;
VelLaneSetNoteFn g_origVelLaneSet    = nullptr;
CtrlDoCurveFn    g_origCtrlDoCurve   = nullptr;
ScaleCurveRunFn  g_origScaleCurveRun = nullptr;
InfoCtrlUpdateFn g_origInfoUpdate    = nullptr;
ListValUpdateFn  g_origListUpdate    = nullptr;
LengthCmdDoItFn  g_origLenCmdDoIt    = nullptr;
VertCmdDoItFn    g_origVertCmdDoIt   = nullptr;

uint8_t __fastcall hkEditStepUndo(void* step) { return g_h.editStepUndo(as<EditStep>(step)); }
uint8_t __fastcall hkEditStepRedo(void* step) { return g_h.editStepRedo(as<EditStep>(step)); }
uint8_t __fastcall hkAddDoneAction(void* manager, void* step)
{
    g_h.editStepAdded(as<EditStep>(step));
    return g_origAddDone(manager, step);
}
uint8_t __fastcall hkPostSelChange(void* view, void* sel) { return g_h.postSelChange(as<Object>(view), as<Selection>(sel)); }
uint8_t __fastcall hkDirectSize(void* manip, const int32_t* ptXY) { return g_h.directSize(as<Manip>(manip), ptXY); }
uint8_t __fastcall hkTrimApply(void* trimTool) { return g_h.trimApply(as<Manip>(trimTool)); }
uint8_t __fastcall hkVelManipRun(void* manip) { return g_h.velocityRun(as<Manip>(manip)); }
uint8_t __fastcall hkCtrlPaintMove(void* ctrlView, void* tool, const int32_t* ptXY)
{
    return g_h.controllerPaintMove(as<Object>(ctrlView), as<Tool>(tool), ptXY);
}
void __fastcall hkVelLaneSetNote(void* note, void* ctx, void* editData, double hrVel)
{
    g_h.laneSetVelocity(as<Note>(note), as<EditCtx>(ctx), as<Object>(editData), hrVel);
}
int32_t __fastcall hkCtrlDoCurve(void* ctrlView, void* action) { return g_h.controllerCurve(as<Object>(ctrlView), as<Object>(action)); }
uint8_t __fastcall hkScaleCurveRun(void* manip) { return g_h.scaleCurveRun(as<Manip>(manip)); }
void __fastcall hkInfoCtrlUpdate(void* ctrl, void* sender, int32_t msg) { g_h.infoLineUpdate(as<Object>(ctrl), as<Object>(sender), msg); }
void __fastcall hkListValUpdate(void* self, void* sender, int32_t msg) { g_h.listUpdate(as<Object>(self), as<Object>(sender), msg); }
uint8_t __fastcall hkLengthCmdDoIt(void* cmd) { return g_h.lengthCommandDoIt(as<Command>(cmd)); }
uint8_t __fastcall hkVertCmdDoIt(void* cmd) { return g_h.verticalCommandDoIt(as<Command>(cmd)); }

// Raw Steinberg MSelection::ChangeEvent listener (vt[kVslotSelListenerOnChange] = onChange(this, const ChangeEvent*);
// the sender is at kOffChangeEventSender).
struct SelectionListener { void** vt; };
void (*g_onSelChange)(Object* sender) = nullptr;

void __fastcall selOnChange(SelectionListener*, const void* ev)
{
    if (!ev || !g_onSelChange) return;
    g_onSelChange(as<Object>(field<void*>(ev, kOffChangeEventSender)));
}

void __fastcall selNoop(SelectionListener*) {}
void* g_selVt[kSelListenerVtSlots] = {
    reinterpret_cast<void*>(&selOnChange),   // kVslotSelListenerOnChange
    reinterpret_cast<void*>(&selNoop),
    reinterpret_cast<void*>(&selNoop),
    reinterpret_cast<void*>(&selNoop),
    reinterpret_cast<void*>(&selNoop),
    reinterpret_cast<void*>(&selNoop),
    reinterpret_cast<void*>(&selNoop),
    reinterpret_cast<void*>(&selNoop),
};
static_assert(kVslotSelListenerOnChange == 0 && kSelListenerVtSlots == 8, "g_selVt lists onChange first, then 7 no-ops");
SelectionListener g_selListener{ g_selVt };

double partToProjectRaw(void* ctx, double t) { return reinterpret_cast<TimeConvCtxFn>(g_sym.partToProject)(ctx, t); }
double projectToPartRaw(void* ctx, double t) { return reinterpret_cast<TimeConvCtxFn>(g_sym.projectToPart)(ctx, t); }

} // namespace

// --- notes ---
bool isMidiNote(Note* n) { return isTypeOf(raw(n), "MMidiNote"); }
double noteStart(Note* n) { return vcall<double>(raw(n), kVslotNoteGetStart); }
void setNoteStart(Note* n, double start) { vcall<void>(raw(n), kVslotNoteSetStart, start); }
double noteLength(Note* n) { return vcall<double>(raw(n), kVslotNoteGetLength); }
void setNoteLength(Note* n, double length) { vcall<void>(raw(n), kVslotNoteSetLength, length); }
bool noteSelected(Note* n) { return vcall<uint8_t>(raw(n), kVslotNoteIsSelected) != 0; }
int32_t noteVelocity(Note* n) { return static_cast<int32_t>(vcall<uint8_t>(raw(n), kVslotNoteGetVelocity)); }
void setNoteVelocity(Note* n, int32_t velocity)
{
    vcall<void>(raw(n), kVslotNoteSetVelocity, static_cast<uint8_t>(clampVelocity(velocity)));
}
int32_t notePitch(Note* n) { return vcall<int32_t>(subobject(raw(n), kOffNotePitchSubobj), kVslotPitchGet); }
void setNotePitch(Note* n, int32_t pitch)
{
    vcall<void>(subobject(raw(n), kOffNotePitchSubobj), kVslotPitchSet, clampPitch(pitch), kSetPitchArg2);
}

// --- parts ---
Part* contextPart(EditCtx* ctx) { return as<Part>(vcall<void*>(raw(ctx), kVslotCtxGetPart)); }

void notifyNoteChanged(Part* part, Note* n)
{
    if (part && n) vcall<void>(raw(part), kVslotPartNotifyEvent, raw(n), kNotifyEventFlag);
}

void notifyPartChanged(Part* part)
{
    if (part) vcall<void>(raw(part), kVslotChanged, kChangedMsg);
}

// --- edit contexts and time ---
EditCtx* activeContext(Viewer* v)
{
    return as<EditCtx>(reinterpret_cast<GetActiveCtxFn>(g_sym.getActiveCtx)(subobject(raw(v), kOffViewerEditCtxHolder)));
}

// Per-note MEditContext lookup via (viewer + 0x138)->vslot 3 (+0x18), falling back to the active context.
EditCtx* noteContext(Viewer* v, Note* n)
{
    if (!v) return nullptr;
    void* holder = subobject(raw(v), kOffViewerEditCtxHolder);
    void* ctx = n ? vcall<void*>(holder, kVslotHolderGetEventCtx, raw(n), kEventCtxArg2) : nullptr;
    if (!ctx) ctx = reinterpret_cast<GetActiveCtxFn>(g_sym.getActiveCtx)(holder);
    return as<EditCtx>(ctx);
}

bool contextIsLinear(EditCtx* ctx)
{
    if (!ctx) return false;
    return field<int32_t>(raw(ctx), kOffCtxTimebase) != 0;
}

double partToProject(EditCtx* ctx, double partTime) { return partToProjectRaw(raw(ctx), partTime); }
double projectToPart(EditCtx* ctx, double projTime) { return projectToPartRaw(raw(ctx), projTime); }

// Converts a part-relative span (partStart, partLen) to musical 480 PPQ ticks.
// Refuses conversion (returns false) if ctx is null, preventing raw linear seconds from
// ever being mistaken for musical ticks.
bool partSpanToTicks(EditCtx* ctxH, double partStart, double partLen, double& outStartTicks, double& outLenTicks)
{
    void* ctx = raw(ctxH);
    if (!ctx || !std::isfinite(partStart) || !std::isfinite(partLen) || partLen <= 0.0) return false;
    if (!contextIsLinear(ctxH)) {
        double originTicks = field<double>(ctx, kOffCtxPartOrigin);
        outStartTicks = (std::isfinite(originTicks) ? originTicks : 0.0) + partStart;
        outLenTicks = partLen;
        return true;
    }
    void* conv = subobject(ctx, kOffCtxTimeConvEmbedded); // embedded subobject!
    double startProjSec = partToProjectRaw(ctx, partStart);
    double endProjSec   = partToProjectRaw(ctx, partStart + partLen);
    double startTicks   = vcall<double>(conv, kVslotTimeConvSecToTicks, startProjSec);
    double endTicks     = vcall<double>(conv, kVslotTimeConvSecToTicks, endProjSec);
    double lenTicks     = endTicks - startTicks;
    if (!std::isfinite(startTicks) || !std::isfinite(lenTicks) || lenTicks <= 0.0) return false;
    outStartTicks = startTicks;
    outLenTicks = lenTicks;
    return true;
}

// Converts a musical length in ticks at partStart into part units (ticks or seconds).
bool ticksToPartLength(EditCtx* ctxH, double partStart, double lenTicks, double& outPartLen)
{
    void* ctx = raw(ctxH);
    if (!std::isfinite(partStart) || !std::isfinite(lenTicks) || lenTicks <= 0.0) return false;
    double safeTicks = std::max(kMinStampNoteTicks, lenTicks);
    if (!contextIsLinear(ctxH)) {
        outPartLen = safeTicks;
        return true;
    }
    void* conv = subobject(ctx, kOffCtxTimeConvEmbedded);
    double startProjSec   = partToProjectRaw(ctx, partStart);
    double startProjTicks = vcall<double>(conv, kVslotTimeConvSecToTicks, startProjSec);
    double endProjSec     = vcall<double>(conv, kVslotTimeConvTicksToSec, startProjTicks + safeTicks);
    double endPart        = projectToPartRaw(ctx, endProjSec);
    double partLen        = endPart - partStart;
    if (!std::isfinite(partLen) || partLen <= 0.0) return false;
    outPartLen = std::max(kMinLinearPartSeconds, partLen);
    return true;
}

// Converts a relative offset + length in musical ticks from anchorPartStart into part units.
bool ticksOffsetToPartSpan(EditCtx* ctxH, double anchorPartStart, double dtTicks, double lenTicks,
                           double& outPartStart, double& outPartLen)
{
    void* ctx = raw(ctxH);
    if (!std::isfinite(anchorPartStart) || !std::isfinite(dtTicks) || !std::isfinite(lenTicks) || lenTicks <= 0.0)
        return false;
    double safeDt  = std::max(0.0, dtTicks);
    double safeLen = std::max(kMinStampNoteTicks, lenTicks);
    if (!contextIsLinear(ctxH)) {
        outPartStart = anchorPartStart + safeDt;
        outPartLen = safeLen;
        return true;
    }
    void* conv = subobject(ctx, kOffCtxTimeConvEmbedded);
    double anchorProjSec   = partToProjectRaw(ctx, anchorPartStart);
    double anchorProjTicks = vcall<double>(conv, kVslotTimeConvSecToTicks, anchorProjSec);
    double startProjSec    = vcall<double>(conv, kVslotTimeConvTicksToSec, anchorProjTicks + safeDt);
    double endProjSec      = vcall<double>(conv, kVslotTimeConvTicksToSec, anchorProjTicks + safeDt + safeLen);
    double pStart          = projectToPartRaw(ctx, startProjSec);
    double pEnd            = projectToPartRaw(ctx, endProjSec);
    double pLen            = pEnd - pStart;
    if (!std::isfinite(pStart) || !std::isfinite(pLen) || pLen <= 0.0) return false;
    outPartStart = pStart;
    outPartLen = std::max(kMinLinearPartSeconds, pLen);
    return true;
}

bool partToTicks(EditCtx* ctxH, double partTime, double& outTicks)
{
    void* ctx = raw(ctxH);
    if (!ctx || !std::isfinite(partTime)) return false;
    if (contextIsLinear(ctxH)) {
        outTicks = vcall<double>(subobject(ctx, kOffCtxTimeConvEmbedded), kVslotTimeConvSecToTicks, partToProjectRaw(ctx, partTime));
    } else {
        const double origin = field<double>(ctx, kOffCtxPartOrigin);
        outTicks = (std::isfinite(origin) ? origin : 0.0) + partTime;
    }
    return std::isfinite(outTicks);
}

bool ticksToPart(EditCtx* ctxH, double ticks, double& outPartTime)
{
    void* ctx = raw(ctxH);
    if (!ctx || !std::isfinite(ticks)) return false;
    if (contextIsLinear(ctxH)) {
        outPartTime = projectToPartRaw(ctx, vcall<double>(subobject(ctx, kOffCtxTimeConvEmbedded), kVslotTimeConvTicksToSec, ticks));
    } else {
        const double origin = field<double>(ctx, kOffCtxPartOrigin);
        outPartTime = ticks - (std::isfinite(origin) ? origin : 0.0);
    }
    return std::isfinite(outPartTime);
}

// --- viewers and selections ---

// Resolves a viewer or paired PMidiControllerView to a non-drum PMidiViewer*.
Viewer* midiViewerOf(Object* objH)
{
    void* obj = raw(objH);
    if (!obj) return nullptr;
    void* viewer = nullptr;
    if (isTypeOf(obj, "PMidiViewer")) {
        viewer = obj;
    } else if (isTypeOf(obj, "PMidiControllerView")) {
        viewer = field<void*>(obj, kOffCtrlViewMidiViewer);
    }
    if (!viewer || !isTypeOf(viewer, "PMidiViewer") || isTypeOf(viewer, "PDrumViewer")) {
        return nullptr;
    }
    return as<Viewer>(viewer);
}

Object* viewerObject(Viewer* v) { return as<Object>(raw(v)); }
bool isDrumViewer(Viewer* v) { return isTypeOf(raw(v), "PDrumViewer"); }
Selection* selectionOf(Viewer* v) { return as<Selection>(vcall<void*>(raw(v), kVslotViewerGetSel)); }
Selection* viewSelection(Object* view) { return as<Selection>(vcall<void*>(raw(view), kVslotViewerGetSel)); }
int32_t selectionCount(Selection* s) { return vcall<int32_t>(raw(s), kVslotSelCount); }
bool selectionAcceptsNotes(Selection* s) { return vcall<int32_t>(raw(s), kVslotSelMode) == kSelModeAcceptsNotes; }
void selectionAdd(Selection* s, Note* n) { vcall<uint8_t>(raw(s), kVslotSelAdd, raw(n)); }
void selectionRemove(Selection* s, Note* n) { vcall<uint8_t>(raw(s), kVslotSelRemove, raw(n)); }
void postSelectionChange(Object* view, Selection* s) { vcall<void>(raw(view), kVslotViewerPostSelChg, raw(s)); }

// Collects only opaque note IDs directly from a live MSelection* (bounded by kMaxSelectionScan).
std::vector<uint64_t> selectionNoteIds(Selection* selH)
{
    std::vector<uint64_t> ids;
    void* sel = raw(selH);
    if (!sel) return ids;

    int32_t count = vcall<int32_t>(sel, kVslotSelCount);
    if (count <= 0 || static_cast<size_t>(count) > kMaxSelectionScan) return ids;

    ids.reserve(static_cast<size_t>(count));
    for (int32_t i = 0; i < count; ++i) {
        void* item = vcall<void*>(sel, kVslotSelAt, i);
        if (item && isTypeOf(item, "MMidiNote")) {
            ids.push_back(idOf(item));
        }
    }
    return ids;
}

// Collects only opaque note IDs of currently selected MMidiNotes from a live viewer.
std::vector<uint64_t> selectedNoteIds(Viewer* v)
{
    if (!v) return {};
    return selectionNoteIds(selectionOf(v));
}

// Captures raw part-space measurements of selected MMidiNotes for before/after diffing.
bool selectedNoteMeasures(Viewer* v, std::vector<NoteMeasure>& out)
{
    out.clear();
    if (!v) return false;
    void* sel = raw(selectionOf(v));
    if (!sel) return false;

    int32_t count = vcall<int32_t>(sel, kVslotSelCount);
    if (count <= 0 || static_cast<size_t>(count) > kMaxSelectionScan) return false;

    out.reserve(std::min<size_t>(static_cast<size_t>(count), kMaxGroupTemplateNotes));
    for (int32_t i = 0; i < count; ++i) {
        void* item = vcall<void*>(sel, kVslotSelAt, i);
        if (!item || !isTypeOf(item, "MMidiNote")) continue;
        if (out.size() >= kMaxGroupTemplateNotes) return false; // oversized -> leave template unchanged
        Note* n = as<Note>(item);
        NoteMeasure m;
        m.id        = idOf(item);
        m.startPart = noteStart(n);
        m.lenPart   = noteLength(n);
        m.velocity  = noteVelocity(n);
        out.push_back(m);
    }
    return !out.empty();
}

// Collects all selected MMidiNotes from viewer using each note's own MEditContext.
// Sets outExceededCap = true (and returns false) if the selection exceeds kMaxGroupTemplateNotes.
bool selectedNotes(Viewer* v, std::vector<RawNote>& outNotes, std::vector<uint64_t>& outIds, bool& outExceededCap)
{
    outNotes.clear();
    outIds.clear();
    outExceededCap = false;
    if (!v) return false;

    void* sel = raw(selectionOf(v));
    if (!sel) return false;

    int32_t count = vcall<int32_t>(sel, kVslotSelCount);
    if (count <= 0) return false;

    if (static_cast<size_t>(count) > kMaxSelectionScan) {
        outExceededCap = true;
        return false;
    }

    outNotes.reserve(std::min<size_t>(static_cast<size_t>(count), kMaxGroupTemplateNotes));
    outIds.reserve(std::min<size_t>(static_cast<size_t>(count), kMaxGroupTemplateNotes));

    for (int32_t i = 0; i < count; ++i) {
        void* item = vcall<void*>(sel, kVslotSelAt, i);
        if (!item || !isTypeOf(item, "MMidiNote")) continue;

        if (outNotes.size() >= kMaxGroupTemplateNotes) {
            outNotes.clear();
            outIds.clear();
            outExceededCap = true;
            return false;
        }

        Note* n = as<Note>(item);
        EditCtx* ctx = noteContext(v, n);
        double startTicks = 0.0, lenTicks = 0.0;
        if (!partSpanToTicks(ctx, noteStart(n), noteLength(n), startTicks, lenTicks))
            continue;

        uint64_t id = idOf(item);
        RawNote rn;
        rn.startTicks  = startTicks;
        rn.lengthTicks = lenTicks;
        rn.pitch       = notePitch(n);
        rn.velocity    = noteVelocity(n);
        rn.id          = id;
        outNotes.push_back(rn);
        outIds.push_back(id);
    }

    return !outNotes.empty();
}

bool addSelectionListener(void (*onChange)(Object* sender))
{
    g_onSelChange = onChange;
    void* list = reinterpret_cast<SelListenersFn>(g_sym.selListeners)();
    if (!list) return false;
    return reinterpret_cast<ListenerListFn>(g_sym.listenerAdd)(list, &g_selListener) != 0;
}

void removeSelectionListener()
{
    if (!g_sym.selListeners || !g_sym.listenerRemove) return;
    void* list = reinterpret_cast<SelListenersFn>(g_sym.selListeners)();
    if (list) reinterpret_cast<ListenerListFn>(g_sym.listenerRemove)(list, &g_selListener);
}

// --- gesture readers ---
Object* manipView(Manip* m) { return as<Object>(field<void*>(raw(m), kOffManipViewer)); }
int32_t manipPhase(Manip* m) { return vcall<int32_t>(raw(m), kVslotManipPhase); }
bool directSizeHasMacro(Manip* m) { return field<void*>(raw(m), kOffDirectSizeMacroCmd) != nullptr; }
uint8_t directSizeCancelled(Manip* m) { return field<uint8_t>(raw(m), kOffDirectSizeCancelled); }
Object* trimView(Manip* trimTool) { return as<Object>(field<void*>(raw(trimTool), kOffTrimViewer)); }

// Mirrors 0x21E3FE0 line 18: viewer->vslot 133(manip + 0x30).
Note* velocityHitNote(Viewer* v, Manip* m)
{
    void* hitObj = vcall<void*>(raw(v), kVslotViewerHitTest, subobject(raw(m), kOffVelManipPoint));
    return (hitObj && isTypeOf(hitObj, "MMidiNote")) ? as<Note>(hitObj) : nullptr;
}

void velocityFirstItem(Manip* m, Note*& outNote, EditCtx*& outCtx)
{
    outNote = nullptr;
    outCtx  = nullptr;
    void* items = subobject(raw(m), kOffVelManipItems);
    int32_t n = vcall<int32_t>(items, kVslotSelListCount);
    if (n > 0) {
        void* entry = vcall<void*>(items, kVslotSelAt, static_cast<int32_t>(0));
        if (entry) {
            void* candNote = field<void*>(entry, kOffVelManipItemNote);
            void* candCtx  = field<void*>(entry, kOffVelManipItemCtx);
            if (isTypeOf(candNote, "MMidiNote")) {
                outNote = as<Note>(candNote);
                if (isTypeOf(candCtx, "MEditContext")) outCtx = as<EditCtx>(candCtx);
            }
        }
    }
}

bool isControllerView(Object* obj) { return isTypeOf(raw(obj), "PMidiControllerView"); }
int32_t controllerMode(Object* ctrlView) { return field<int32_t>(raw(ctrlView), kOffCtrlViewMode); }

bool infoLineIsNoteEdit(Object* ctrl, Object* sender)
{
    return isTypeOf(raw(ctrl), "MMidiNoteController") && isTypeOf(raw(sender), "Binding::Value");
}

bool isBindingValue(Object* sender) { return isTypeOf(raw(sender), "Binding::Value"); }
uint32_t valueTag(Object* sender) { return field<uint32_t>(raw(sender), kOffBindingValueTag); }
uint8_t infoLineFlags(Object* ctrl) { return field<uint8_t>(raw(ctrl), kOffInfoCtrlFlags); }

Object* infoLineView(Object* ctrl)
{
    void* hostObj = field<void*>(raw(ctrl), kOffInfoCtrlHost);
    return as<Object>(hostObj ? vcall<void*>(hostObj, kVslotInfoHostGetView) : nullptr);
}

Object* listView(Object* listDef)
{
    void* listCtrl = field<void*>(raw(listDef), kOffListMatCtrl);
    return as<Object>(listCtrl ? field<void*>(listCtrl, kOffListCtrlViewer) : nullptr);
}

LengthCommandInfo lengthCommand(Command* cmdH)
{
    void* cmd = raw(cmdH);
    LengthCommandInfo i;
    i.flags = field<uint16_t>(cmd, kOffLenCmdFlags);
    void* candEv = field<void*>(cmd, kOffLenCmdEvent);
    void* part   = field<void*>(cmd, kOffLenCmdPart);
    i.event = as<Note>(candEv);
    i.part  = as<Part>(part);
    i.partIsMidiPart  = part && isTypeOf(part, "MMidiPart");
    i.eventIsMidiNote = candEv && isTypeOf(candEv, "MMidiNote");
    return i;
}

VerticalCommandInfo verticalCommand(Command* cmdH)
{
    void* cmd = raw(cmdH);
    VerticalCommandInfo i;
    void* candNote = field<void*>(cmd, kOffVertCmdNote);
    void* part     = field<void*>(cmd, kOffVertCmdPart);
    i.note = as<Note>(candNote);
    i.part = as<Part>(part);
    i.partIsMidiPart = part && isTypeOf(part, "MMidiPart");
    i.noteIsMidiNote = candNote && isTypeOf(candNote, "MMidiNote");
    return i;
}

// --- hooks ---
void setHandlers(const Handlers& h) { g_h = h; }

namespace original {
uint8_t editStepUndo(EditStep* step) { return g_origStepUndo(raw(step)); }
uint8_t editStepRedo(EditStep* step) { return g_origStepRedo(raw(step)); }
uint8_t postSelChange(Object* view, Selection* sel) { return g_origPostSelChg(raw(view), raw(sel)); }
uint8_t directSize(Manip* m, const int32_t* ptXY) { return g_origDirectSize(raw(m), ptXY); }
uint8_t trimApply(Manip* trimTool) { return g_origTrimApply(raw(trimTool)); }
uint8_t velocityRun(Manip* m) { return g_origVelManipRun(raw(m)); }
uint8_t controllerPaintMove(Object* ctrlView, Tool* tool, const int32_t* ptXY) { return g_origCtrlPaintMove(raw(ctrlView), raw(tool), ptXY); }
void laneSetVelocity(Note* n, EditCtx* ctx, Object* editData, double hrVel) { g_origVelLaneSet(raw(n), raw(ctx), raw(editData), hrVel); }
int32_t controllerCurve(Object* ctrlView, Object* action) { return g_origCtrlDoCurve(raw(ctrlView), raw(action)); }
uint8_t scaleCurveRun(Manip* m) { return g_origScaleCurveRun(raw(m)); }
void infoLineUpdate(Object* ctrl, Object* sender, int32_t msg) { g_origInfoUpdate(raw(ctrl), raw(sender), msg); }
void listUpdate(Object* listDef, Object* sender, int32_t msg) { g_origListUpdate(raw(listDef), raw(sender), msg); }
uint8_t lengthCommandDoIt(Command* cmd) { return g_origLenCmdDoIt(raw(cmd)); }
uint8_t verticalCommandDoIt(Command* cmd) { return g_origVertCmdDoIt(raw(cmd)); }
} // namespace original

} // namespace cuantify::cubase::ev

namespace cuantify::cubase::detail {

using namespace ev;

#define CQ_HOOK(sym, detour, orig) { sym, reinterpret_cast<void*>(&detour), reinterpret_cast<void**>(&orig) }
const HookBinding kEventsHooks[] = {
    CQ_HOOK("EditStep::undo",                                    hkEditStepUndo,   g_origStepUndo),
    CQ_HOOK("EditStep::redo",                                    hkEditStepRedo,   g_origStepRedo),
    CQ_HOOK("GUndoManager::addDoneAction",                       hkAddDoneAction,  g_origAddDone),
    CQ_HOOK("MTimeView::postSelChange",                          hkPostSelChange,  g_origPostSelChg),
    CQ_HOOK("PDirectSizeEventManipulator::onDirectManipulation", hkDirectSize,     g_origDirectSize),
    CQ_HOOK("PTrimTool::applyTrim",                              hkTrimApply,      g_origTrimApply),
    CQ_HOOK("PVelocityManipulator::run",                         hkVelManipRun,    g_origVelManipRun),
    CQ_HOOK("PMidiControllerView::onPaintMove",                  hkCtrlPaintMove,  g_origCtrlPaintMove),
    CQ_HOOK("VelocityLane::setNoteVelocity",                     hkVelLaneSetNote, g_origVelLaneSet),
    CQ_HOOK("PMidiControllerView::doCurveManipulation",          hkCtrlDoCurve,    g_origCtrlDoCurve),
    CQ_HOOK("PScaleCurveManipulator::run",                       hkScaleCurveRun,  g_origScaleCurveRun),
    CQ_HOOK("MEventInfoController::update",                      hkInfoCtrlUpdate, g_origInfoUpdate),
    CQ_HOOK("PListMatrixDef::update",                            hkListValUpdate,  g_origListUpdate),
    CQ_HOOK("MLengthCommand::doIt",                              hkLengthCmdDoIt,  g_origLenCmdDoIt),
    CQ_HOOK("MMidiCVerticalCommand::doIt",                       hkVertCmdDoIt,    g_origVertCmdDoIt),
};
#undef CQ_HOOK
const size_t kEventsHookCount = std::size(kEventsHooks);

bool eventsHandlersSet()
{
    const Handlers& h = g_h;
    return h.editStepUndo && h.editStepRedo && h.editStepAdded && h.postSelChange && h.directSize && h.trimApply && h.velocityRun &&
           h.controllerPaintMove && h.laneSetVelocity && h.controllerCurve && h.scaleCurveRun && h.infoLineUpdate &&
           h.listUpdate && h.lengthCommandDoIt && h.verticalCommandDoIt;
}

} // namespace cuantify::cubase::detail
