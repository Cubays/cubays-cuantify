/*
 * Cuantify — Cubays layer-3 mod for Cubase Pro 16.0.5.174.
 *
 * Adds item 26 (index 25; menu text "Quantize Link (Cuantify)", closed box "Cuantify") to the global Length Quantize
 * dropdown (Key Editor, In-Place Editor, List Editor; Drum Editor untouched).
 *
 * - Single-note template: copies length (+ velocity per the velocitySource setting)
 *   of the last interactively touched note for Draw / Select+Alt / double-click /
 *   Paint / Line family / Chord tool.
 * - Group template (when groupTemplate is on and 2..256 notes are selected):
 *   insertion-manipulator clicks stamp the whole group relative to its anchor
 *   (earliest note, lowest if tied) in one native undo step; dragging past
 *   dragThresholdPx changes every stamped note's length by the same delta
 *   (minimum 1/128 = 15 ticks); Alt-pitch and vertical-velocity drags keep
 *   group intervals and relative velocities; Paint / Line / Chord use anchor
 *   length and velocity (and Chord tool never replaces the template).
 * - Template changes ONLY through interactive Key / In-Place / List Editor
 *   actions (selecting notes, inserting, resizing, changing velocity). Never
 *   changed by Undo / Redo, MIDI Functions, Drum Editor, Note Expression, or
 *   non-length/non-velocity edits (mute, transpose, pitch, channel, move).
 * - Non-insert consumers (Fixed Lengths, Quantize Lengths, Step Input, List
 *   Editor insert, Project Browser, Score), "Set Insert Length" key commands,
 *   and CC/Note-Expression curves see stock Quantize Link (index 0) via
 *   lock-free stack-local snap objects (zero mutexes held across Cubase calls).
 * - Index 25 is never written to project files, Defaults.xml, or binary
 *   archives (swapped to 0 / Quantize Link around writers); the mod stores its
 *   own `selected` setting and re-applies Cuantify after start, prefs load,
 *   project switches, and legacy binary project reads.
 *
 * v2:
 * - Velocity source (`velocitySource` setting: latest / template / toolbar). `latest` = the user's
 *   latest action wins: a velocity given to a note (or selecting notes) puts the template in front, a
 *   change of the toolbar Insert Velocity box (Binding::IntValue::setInt hook) puts the box in front.
 *   An old `copyVelocity=false` maps to `toolbar`.
 * - Hover ghost (`ghost` setting): with Cuantify selected and the Draw tool over empty note area of a
 *   Key Editor / In-Place Editor, translucent copies of what a click would insert follow the mouse,
 *   painted after Cubase's own notes inside PKeyEditViewer::drawEvents with Cubase's own note colour
 *   (PMidiViewer::getEventColor on a scratch MMidiNote) and brush / pen primitives, only with alpha.
 *   Gone on mouse-down, mouse-leave, tool change, Length Quantize change, setting off.
 * - Settings are read at use time (a file read at most every 250 ms), never only at start.
 *
 * v3:
 * - Labels: the Length Quantize menu item reads "Quantize Link (Cuantify)" / "量化链接 (Cuantify)" (outside a
 *   click-insert Cuantify is Quantize Link); the closed toolbar box is plain "Cuantify".
 * - Chord audition: when a click stamps a group, every stamped note that starts with the anchor sounds with it
 *   through Cubase's own PMidiViewer::audition (the held-list path of Ctrl+click on a note), so the stock
 *   gesture end stops them all. Follows Acoustic Feedback; Alt pitch drag / vertical velocity drag retrigger them.
 * - Pitch lock: the Cubase Key Command "Cuantify - Toggle pitch lock" (category Cubays, no default key; He binds one in
 *   Key Commands) toggles a lock state; while it is on, every click-insert (Draw tool, the Object Selection tool with Alt, a
 *   double-click) puts the anchor on the pitch of the note last touched (the template anchor), a group keeps its
 *   intervals; the hover ghost sits on that row, and the pitch stays pinned for the whole gesture (nothing else moves
 *   it, the drag is stock). Off by itself without a template anchor pitch; not saved across restarts.
 * - The hover ghost and the lock cover every click that inserts: Draw tool, or Select tool with Alt held.
 * - `doubleClickFollows` (default on): off makes a Select-tool double-click insert fully stock (length, velocity,
 *   single note, no pitch lock, no chord audition).
 * - `ghostOtherValues` (default on): the hover ghost also shows for every other Length Quantize value, as one
 *   stock note (Cubase's own insert length for that value, toolbar velocity; no template, group or pitch lock).
 */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <utility>
#include <vector>
#include <cubays/cubays.h>
#include "cuantify_logic.h"

namespace {

using namespace cuantify;

constexpr const char* kVerifiedBuild         = "16.0.5.174";
constexpr size_t      kMaxSelectionScan      = 4096;
constexpr double      kMinLinearPartSeconds  = 1e-4;

// Verified vtable slots (Cubase Pro 16.0.5.174)
constexpr size_t kVslotAddRef                = 1;    // +0x08  FUnknown::addRef()
constexpr size_t kVslotRelease               = 2;    // +0x10  FUnknown::release()
constexpr size_t kVslotIsTypeOf              = 7;    // +0x38  FObject::isTypeOf(const char*, bool)
constexpr size_t kVslotChanged               = 10;   // +0x50  FObject::changed(int32_t)
constexpr size_t kVslotValueSetInt           = 27;   // +0xD8  PLengthSnapValue::setInt(int32_t)
constexpr size_t kVslotValueGetInt           = 28;   // +0xE0  Binding::IntValue::getInt()
constexpr size_t kVslotValueGetMin           = 29;   // +0xE8  Binding::IntValue::getMin()
constexpr size_t kVslotValueGetMax           = 31;   // +0xF8  Binding::IntValue::getMax()

constexpr size_t kVslotViewerGetSel          = 121;  // +0x3C8 PMidiViewer::getSelection()
constexpr size_t kVslotViewerPostSelChg      = 124;  // +0x3E0 PMidiViewer::postSelChange(sel)
constexpr size_t kVslotViewerHitTest         = 133;  // +0x428 MTimeView::hitTest(const Point*) -> MEvent*
constexpr size_t kVslotViewerGetInsLen       = 270;  // +0x870 PMidiViewer::getInsertLength(...)
constexpr size_t kVslotHolderGetEventCtx     = 3;    // +0x18  (PMidiViewer + 0x138)::getContextForEvent(ev, 0)
constexpr size_t kVslotSnaIsActive           = 15;   // +0x78  ISNAEditLayer::isActive() -> uint8_t
constexpr size_t kVslotManipPhase            = 30;   // +0xF0  GManipulator::getPhase() (1=down, 2=move, else=up)
constexpr size_t kVslotInfoHostGetView       = 13;   // +0x68  *(MEventInfoController + 0x48)::getTimeView()

constexpr size_t kVslotSelCount              = 25;   // +0xC8  MMidiEventSelection::count()
constexpr size_t kVslotSelListCount          = 26;   // +0xD0  CmLinkedList / CmDLinkedList::count()
constexpr size_t kVslotSelAdd                = 28;   // +0xE0  MMidiEventSelection::add(MEvent*) / CmDLinkedList::add(void*)
constexpr size_t kVslotSelRemove             = 30;   // +0xF0  MMidiEventSelection::remove(MEvent*) / CmDLinkedList::removePointer(void*)
constexpr size_t kVslotSelAt                 = 33;   // +0x108 MMidiEventSelection::at(int32_t) / CmDLinkedList::at(int32_t)
constexpr size_t kVslotSelMode               = 42;   // +0x150 MMidiEventSelection::mode()

constexpr size_t kVslotCmdDoIt               = 25;   // +0xC8  MCommand::doIt() -> uint8_t
constexpr size_t kVslotCmdUndoIt             = 26;   // +0xD0  MCommand::undoIt() -> uint8_t
constexpr size_t kVslotCmdSetState           = 28;   // +0xE0  MCommand::setState(int32_t)

constexpr size_t kVslotNoteSetStart          = 26;   // +0xD0  MMidiNote::setStart(double)
constexpr size_t kVslotNoteGetStart          = 27;   // +0xD8  MMidiNote::getStart()
constexpr size_t kVslotNoteSetLength         = 28;   // +0xE0  MMidiNote::setLength(double)
constexpr size_t kVslotNoteGetLength         = 29;   // +0xE8  MMidiNote::getLength()
constexpr size_t kVslotNoteIsSelected        = 40;   // +0x140 MMidiNote::isSelected()
constexpr size_t kVslotNoteGetVelocity       = 116;  // +0x3A0 MMidiNote::getVelocity() -> uint8_t
constexpr size_t kVslotNoteSetVelocity       = 117;  // +0x3A8 MMidiNote::setVelocity(uint8_t)
constexpr size_t kVslotPitchGet              = 3;    // +0x18  (MMidiNote + 0xA0)::getPitch() -> int32_t
constexpr size_t kVslotPitchSet              = 6;    // +0x30  (MMidiNote + 0xA0)::setPitch(int32_t, int32_t)

constexpr size_t kVslotPartNotifyEvent       = 31;   // +0xF8  MPart::notifyEventChange(MEvent*, uint32_t)
constexpr size_t kVslotPartGetTimebase       = 33;   // +0x108 MMidiPart::getTimebasePtr() -> const int32_t* (part+0x38)
constexpr size_t kVslotCtxGetPart            = 26;   // +0xD0  MEditContext::getPart()
constexpr size_t kVslotTimeConvSecToTicks    = 6;    // +0x30  (MEditContext + 0xE0)::secToTicks(double)
constexpr size_t kVslotTimeConvTicksToSec    = 7;    // +0x38  (MEditContext + 0xE0)::ticksToSec(double)

// v2 hover ghost: PKeyEditViewer slots (checked against their RVAs at start) and drawing-device slots.
constexpr size_t kVslotViewerInvalidRect     = 33;   // +0x108 UView::invalidRect(const int32 rect[4])
constexpr size_t kVslotViewerGetTool         = 143;  // +0x478 GViewer::getTool() (walks to the parent's tool)
constexpr size_t kVslotViewerVZoom           = 154;  // +0x4D0 MTimeView::getVZoom() -> object (+0xD0 double), may be null
constexpr size_t kVslotViewerTimeScale       = 157;  // +0x4E8 MTimeView::getTimeScale()
constexpr size_t kVslotViewerCtxAtPoint      = 217;  // +0x6C8 (hint, double rawTime, int pitch, bool) -> MEditContext* under the cursor
constexpr size_t kVslotViewerGetEventRect    = 231;  // +0x738 PKeyEditViewer::getEventRect(note, ctx, int32 rect[4])
constexpr size_t kVslotViewerHitTestEvent    = 236;  // +0x760 MEventViewer::hitTestEvent(pt, MEvent**, MEditContext**)
constexpr size_t kVslotViewerSnapPos         = 247;  // +0x7B8 MEventViewer::snapPos(double, int y, viewer, uint32) -> double
constexpr size_t kVslotViewerTransposeOffset = 254;  // +0x7F0 transpose display offset (MTimePos*, MEditContext*)
constexpr size_t kVslotViewerYToPitchRaw     = 302;  // +0x970 y -> displayed pitch row (zoom + folded keyboard)
constexpr size_t kVslotViewerYToPitchSnap    = 303;  // +0x978 (int y, double time) -> displayed pitch (Scale Assistant snap)
constexpr size_t kVslotViewerPitchBottomY    = 304;  // +0x980 displayed pitch -> bottom y of its row
constexpr size_t kVslotZoomGetValue          = 26;   // +0xD0  vertical zoom object -> double
constexpr size_t kVslotCtxListCount          = 26;   // +0xD0  (viewer + 0x140) number of edit contexts
constexpr size_t kVslotDevSetPen             = 16;   // +0x80  PhysicalDevice::setPen(const Pen*)
constexpr size_t kVslotDevSetFillBrush       = 19;   // +0x98  PhysicalDevice::setFillBrush(const Brush*)

// v3 chord audition: PKeyEditViewer slot (checked against its RVA at start) and the adapter's Acoustic Feedback test.
constexpr size_t kVslotViewerAudition        = 306;  // +0x990 PMidiViewer::audition(on, note, ctx, oneShotOrChord, force)
constexpr size_t kVslotAdapterFeedbackOn     = 14;   // +0x70  MidiViewerAdapter: Acoustic Feedback switch (PMidiSetup "editFeedback" > 0)

// Verified field offsets (Cubase Pro 16.0.5.174)
constexpr size_t kOffSetupLengthSnap         = 0xC8;  // PMidiSetup -> PLengthSnapValue*
constexpr size_t kOffSnapValIValueSubobj     = 0x10;  // PLengthSnapValue -> IValue subobject (fromString self)
constexpr size_t kOffSnapValFlags            = 0x20;  // PLengthSnapValue::flags (bit 0x800 = suppress notify / menu enum)
constexpr size_t kOffSnapValValue            = 0x40;  // PLengthSnapValue::value (int32_t)
constexpr size_t kOffSnapValMax              = 0x48;  // PLengthSnapValue::max (int32_t)
constexpr size_t kOffSnapValSnapObj          = 0x50;  // PLengthSnapValue -> PMidiLengthSnap*
constexpr size_t kOffLengthSnapIdx           = 0x10;  // PMidiLengthSnap::value (int16_t)

constexpr size_t kOffViewerActiveTool        = 0x50;  // PKeyEditViewer::activeTool (GTool*)
constexpr size_t kOffViewerFlags             = 0x60;  // PMidiViewer::flags (uint32; 0x200000 = transpose display)
constexpr size_t kOffViewerEditCtxHolder     = 0x138; // PMidiViewer + 0x138 -> embedded MEditContext holder subobject
constexpr size_t kOffViewerCtxList           = 0x140; // PMidiViewer + 0x140 -> embedded edit-context list subobject (count = vslot 26)
constexpr size_t kOffViewerChainAudition     = 0x454; // PMidiViewer::chainAudition (uint8_t): 1 = audition() adds to the held list (stopped by gesture end)
constexpr size_t kOffViewerFoldModel         = 0x5B8; // PKeyEditViewer::foldedKeyboardModel (nullable)
constexpr size_t kOffFoldModelActive         = 0x18;  // FoldedKeyboardModel::activeFlag (int32, != 0 = folded)
constexpr size_t kOffPortDevPhysical         = 0x30;  // GTK::PortDevice -> PhysicalDevice* (virtual base at +8 + vbtable[2])
constexpr size_t kOffPortDevDraw             = 0x88;  // GTK::PortDevice + 0x88 -> drawing subobject (fillRect / frameRect)
constexpr size_t kOffViewerEventImage       = 0x1A8; // MEventViewer -> KeyAndDrumViewerEventImage* (Cubase's own note painter)
constexpr size_t kOffEventImageStyle        = 0x144; // KeyAndDrumViewerEventImage::noteStyle (uint32; < 2 = rectangular notes, vslot 97)
constexpr int32_t kThinNoteBorderPad        = 5;     // 0x212D860 widens the frame by 5 px each side on notes < 3 px wide
constexpr size_t kOffUColorValue             = 0x10;  // UColor -> GtkColor16 {r, g, b, a} (4 x uint16)
constexpr size_t kOffTimePosValue            = 0x10;  // MTimePos -> double value
constexpr size_t kOffSetupInsertVelocity     = 0xC0;  // PMidiSetup -> Binding::IntValue* (toolbar Insert Velocity box)
constexpr size_t kOffIntValueValue           = 0x40;  // Binding::IntValue::value (int32)
constexpr size_t kScratchNoteBytes           = 0x108; // sizeof(MMidiNote) (MidiNoteInsertionManipulator::insertNote allocates 0x108)
constexpr size_t kTimePosBytes               = 0x60;  // room for a MTimePos (Cubase uses 0x40-0x48)
constexpr size_t kOffViewerSnaLayer          = 0x458; // PKeyEditViewer::snaEditLayer (ISNAEditLayer*)
constexpr size_t kOffViewerLengthSnap        = 0x468; // PMidiViewer -> PMidiLengthSnap*
constexpr size_t kOffCurveToolMode           = 0x50;  // PCurveTool::mode (int32_t: 1 = Paint)

constexpr size_t kOffCtrlViewMidiViewer      = 0x3C8; // PMidiControllerView -> paired PMidiViewer*
constexpr size_t kOffCtrlViewMode            = 0x480; // PMidiControllerView::mode (int32_t: 0 = Velocity)

constexpr size_t kOffCtxTimebase             = 0x58;  // MEditContext::timebase (int32_t: 0 musical, != 0 linear)
constexpr size_t kOffCtxPartOrigin           = 0x80;  // MEditContext::partOrigin (double in ctx timebase; 0x272B8A0)
constexpr size_t kOffCtxTimeConvEmbedded     = 0xE0;  // MEditContext embedded converter subobject (NOT a pointer)
constexpr size_t kOffNotePitchSubobj         = 0xA0;  // MMidiNote pitch subobject

constexpr size_t kOffAdapterState            = 0xB0;  // MidiNoteInsertionManipulator::Adapter -> state*
constexpr size_t kOffStateDownX              = 0x50;  // state::downX (int32_t)
constexpr size_t kOffStateAltCounter         = 0x84;  // state: Alt-pitch-drag counter (int32_t; 1 = gesture started by Select tool + Alt)
constexpr size_t kOffStateMods               = 0x60;  // state::mods (uint32_t): modifier mask at mouse-down in onStart (1 = Shift, 2 = Alt, 4 = Ctrl)
constexpr size_t kOffStateBaseVelocity       = 0x78;  // state::baselineVelocity (uint32_t)
constexpr size_t kOffStateEditCtx            = 0x98;  // state::editContext (MEditContext*)
constexpr size_t kOffStateViewerAdapter      = 0xA8;  // state::adapter (IMidiViewerAdapter*)
constexpr size_t kOffStateAnchorNote         = 0xB0;  // state::anchorNote (MMidiNote*)
constexpr size_t kOffStateInsertedBegin      = 0xB8;  // state::insertedNotes.begin (MMidiNote**)
constexpr size_t kOffStateInsertedEnd        = 0xC0;  // state::insertedNotes.end (MMidiNote**)
constexpr size_t kOffStateInsertedCap        = 0xC8;  // state::insertedNotes.cap (MMidiNote**)
constexpr size_t kOffStateMacroCmd           = 0xD0;  // state::macroCmd (MMacroCommand*)
constexpr size_t kOffMacroCmdList            = 0x30;  // MMacroCommand embedded CmDLinkedList
constexpr size_t kOffListOwnMode             = 0x14;  // CmLinkedList/CmDLinkedList ownership mode (uint16_t: 1=owned, 2=refcounted)
constexpr size_t kOffInsertCmdEvent          = 0x28;  // MInsertCommand::event (MEvent*)
constexpr size_t kOffViewerAdapterViewer     = 0x08;  // MidiViewerAdapter -> PMidiViewer*
constexpr size_t kOffViewerAdapterTimeVw     = 0x10;  // MidiViewerAdapter -> PTimeView* (nullable)

constexpr size_t kOffManipViewer             = 0x18;  // GManipulator::viewer (MTimeView* / PMidiViewer* / PMidiControllerView*)
constexpr size_t kOffChordDownX              = 0x30;  // PChordToolManipulator::downX (int32_t)
constexpr size_t kOffChordHelper             = 0xE0;  // PChordToolManipulator -> PChordToolManipulations*
constexpr size_t kOffChordHelperVel          = 0x28;  // PChordToolManipulations::velocity (int32_t)
constexpr size_t kOffChordVel                = 0xF0;  // PChordToolManipulator::velocity (int32_t)

constexpr size_t kOffDirectSizeCancelled     = 0xB4;  // PDirectSizeEventManipulator::cancelled (uint8_t)
constexpr size_t kOffDirectSizeMacroCmd      = 0x158; // PDirectSizeEventManipulator::macroCmd (MGroupCommand*)
constexpr size_t kOffTrimViewer              = 0x38;  // PTrimTool helper -> MTimeView*
constexpr size_t kOffVelManipPoint           = 0x30;  // PVelocityManipulator::downPoint (Point)
constexpr size_t kOffVelManipItems           = 0xA8;  // PVelocityManipulator embedded item list
constexpr size_t kOffVelManipItemNote        = 0x10;  // item -> MMidiNote*
constexpr size_t kOffVelManipItemCtx         = 0x18;  // item -> MEditContext*

constexpr size_t kOffBindingValueTag         = 0x24;  // Binding::Value::tag (uint32_t)
constexpr size_t kOffInfoCtrlHost            = 0x48;  // MEventInfoController -> host object (vslot 13 = MTimeView*)
constexpr size_t kOffInfoCtrlFlags           = 0xB0;  // MEventInfoController::flags (bit 2 = Start trims length)
constexpr size_t kOffListMatCtrl             = 0x38;  // PListMatrixDef -> PNewListEditController*
constexpr size_t kOffListCtrlViewer          = 0x1B0; // PNewListEditController -> PNewListViewer*

constexpr size_t kOffLenCmdFlags             = 0x20;  // MLengthCommand::flags (uint16_t: bit 4 = length changed)
constexpr size_t kOffLenCmdEvent             = 0x50;  // MLengthCommand::event (MEvent*)
constexpr size_t kOffLenCmdPart              = 0x58;  // MLengthCommand::part (MPart*)
constexpr size_t kOffVertCmdNote             = 0x28;  // MMidiCVerticalCommand::note (MMidiNote*)
constexpr size_t kOffVertCmdPart             = 0x30;  // MMidiCVerticalCommand::part (MMidiPart*)

// Info Line & List Editor field tags verified from MEventInfoController (0x2744F40),
// MMidiNoteController (0x21446D0), and PListMatrixDef::update (0x1BA5100).
constexpr uint32_t kInfoTagStart             = 0x22868;
constexpr uint32_t kInfoTagEnd               = 0x22869;
constexpr uint32_t kInfoTagLength            = 0x2286A;
constexpr uint32_t kInfoTagVelocity          = 0x22871;

constexpr uint32_t kListTagEnd               = 0x7C;
constexpr uint32_t kListTagLength            = 0x7D;
constexpr uint32_t kListTagValue2Velocity    = 0x84;

// Verified 24-byte layout of Steinberg::PMidiLengthSnap (PLengthSnapValue::ctor @ 0x227A150:
// mov ecx, 0x18; call operator new; [0]=vptr; [8]=1 (refCount); [0x10]=int16_t value).
struct LocalStockLengthSnap {
    void*   vptr;
    int32_t refCount;
    int32_t pad0C;
    int16_t value;
    int16_t pad12;
    int32_t pad14;
};
static_assert(sizeof(LocalStockLengthSnap) == 0x18, "PMidiLengthSnap size mismatch");

// Function pointer typedefs (Win64 __fastcall)
using ToStringFn        = void    (__fastcall*)(void* self, void* fstrOut);
using SetIntFn          = void    (__fastcall*)(void* self, int32_t value);
using FromStringFn      = void    (__fastcall*)(void* ifaceSelf, const void* strArg);
using GetInsertLenFn    = double  (__fastcall*)(void* viewer, double partStart, double draggedLen, int32_t pitch);
using ResolveSnapFn     = double  (__fastcall*)(void* snap, double start, void* tempoMap, double draggedLen, void** ioQuant);
using GetInsertVelFn    = int32_t (__fastcall*)(void* viewer, int32_t pitch);
using AdapterRunFn      = uint8_t (__fastcall*)(void* adapter);
using OnStartFn         = void    (__fastcall*)(void* state);
using OnMoveFn          = void    (__fastcall*)(void* state, const int32_t* ptXY, uint32_t mods);
using OnDragLenFn       = void    (__fastcall*)(void* state, int32_t curX, uint32_t mods);
using InsertNoteFn      = void*   (__fastcall*)(void* state, double partStart, double length, int32_t pitch, int32_t velocity);
using ComputePitchFn    = int32_t (__fastcall*)(void* state, int32_t mouseY, double projTime);
using OnPaintMoveFn     = uint8_t (__fastcall*)(void* viewer, void* tool, const int32_t* ptXY);
using DoCurveManipFn    = int32_t (__fastcall*)(void* viewer, void* action);
using ChordRunFn        = uint8_t (__fastcall*)(void* manip);
using ChordDragLenFn    = void    (__fastcall*)(void* manip, void* viewer, void* ctx, int32_t curX);
using WriteProjectFn    = void    (__fastcall*)(void* setup, void* project);
using WritePrefsFn      = uint8_t (__fastcall*)(void* setup, void* attrs);
using WriteArchiveFn    = uint8_t (__fastcall*)(void* setup, void* archive);
using ReadProjectFn     = void    (__fastcall*)(void* setup, void* project);
using ReadPrefsFn       = uint8_t (__fastcall*)(void* setup, void* attrs);
using ReadArchiveFn     = uint8_t (__fastcall*)(void* setup, void* archive);
using ReadEditSetFn     = uint8_t (__fastcall*)(void* self, void* archive);
using EditStepFn        = uint8_t (__fastcall*)(void* step);
using PostSelChgFn      = uint8_t (__fastcall*)(void* view, void* sel);
using SizeEndManipFn    = uint8_t (__fastcall*)(void* manip);
using DirectSizeFn      = uint8_t (__fastcall*)(void* manip, const int32_t* ptXY);
using TrimApplyFn       = uint8_t (__fastcall*)(void* trimTool);
using VelManipRunFn     = uint8_t (__fastcall*)(void* manip);
using CtrlPaintMoveFn   = uint8_t (__fastcall*)(void* ctrlView, void* tool, const int32_t* ptXY);
using VelLaneSetNoteFn  = void    (__fastcall*)(void* note, void* ctx, void* editData, double hrVel);
using CtrlDoCurveFn     = int32_t (__fastcall*)(void* ctrlView, void* action);
using ScaleCurveRunFn   = uint8_t (__fastcall*)(void* manip);
using InfoCtrlUpdateFn  = void    (__fastcall*)(void* ctrl, void* sender, int32_t msg);
using ListValUpdateFn   = void    (__fastcall*)(void* self, void* sender, int32_t msg);
using LengthCmdDoItFn   = uint8_t (__fastcall*)(void* cmd);
using VertCmdDoItFn     = uint8_t (__fastcall*)(void* cmd);
using FStringAssignFn   = void    (__fastcall*)(void* fstr, const char16_t* src, int32_t len, uint8_t isWide);
using GetActiveCtxFn    = void*   (__fastcall*)(void* viewerPlus0x138);
using TimeConvCtxFn     = double  (__fastcall*)(void* ctx, double t);
using SelListenersFn    = void*   (__fastcall*)();
using ListenerListFn    = uint8_t (__fastcall*)(void* list, void* listener);
using MouseMoveFn       = uint8_t (__fastcall*)(void* viewer, const int32_t* ptXY);
using MouseDownFn       = uint8_t (__fastcall*)(void* viewer, const int32_t* ptXY);
using MouseLeaveFn      = uint8_t (__fastcall*)(void* viewer, void* arg);
using SetToolFn         = void    (__fastcall*)(void* viewer, void* tool);
using ViewerDtorFn      = void*   (__fastcall*)(void* viewer, uint32_t flags);
using DrawEventsFn      = void    (__fastcall*)(void* viewer, void* portDevice, const int32_t* dirtyRect);
using IntSetIntFn       = void    (__fastcall*)(void* intValue, int32_t value);
// GViewer::onKeyDown / onKeyUp (shared base): the return value is passed through whole (void / bool / pointer alike).
using ViewerKeyFn       = uint64_t(__fastcall*)(void* view, const int16_t* keyEvent);
using PixelToTimeFn     = uint8_t (__fastcall*)(void* timeScale, int32_t pixelX, void* outTimePos);
using TimeToPixelFn     = uint8_t (__fastcall*)(void* timeScale, const void* timePos, int32_t* outPixelX);
using TimePosCtorFn     = void*   (__fastcall*)(void* timePos);
using TimePosDtorFn     = void    (__fastcall*)(void* timePos);
using GetEventColorFn   = const void* (__fastcall*)(void* viewer, void* note, void* editCtx);
using NoteCtorFn        = void*   (__fastcall*)(void* mem, int32_t pitch, int32_t velocity);
using BrushCtorFn       = void*   (__fastcall*)(void* brush, const uint16_t* rgba16, uint8_t pattern);
using PenCtorFn         = void*   (__fastcall*)(void* pen, const uint16_t* rgba16, int32_t width, uint8_t pattern);
using DrawRectFn        = void    (__fastcall*)(void* drawSubobject, const int32_t* rect);

// Global mod state (plain values & static Cubase addresses only — no raw note/viewer/part pointers across frames).
const CuHost*       g_H                = nullptr;
DWORD               g_uiThreadId       = 0;
std::atomic<bool>   g_active           { false };
std::atomic<bool>   g_isZhUi           { false };
bool                g_deactivated      = false;
int                 g_eventToken       = 0;
bool                g_selAdded         = false;
bool                g_loggedReadPrefs  = false;
bool                g_loggedOversized  = false;

Settings            g_settings;
struct NoteMeasure {
    uint64_t id          = 0;
    double   startPart   = 0.0;
    double   lenPart     = 0.0;
    int32_t  velocity    = 0;
};

struct DirectSizeGestureState {
    void*                    manip            = nullptr;
    bool                     hasBefore        = false;
    bool                     sawRealCmdChange = false;
    void*                    lastNote         = nullptr;
    std::vector<NoteMeasure> before;

    void clear()
    {
        manip            = nullptr;
        hasBefore        = false;
        sawRealCmdChange = false;
        lastNote         = nullptr;
        before.clear();
    }
};

TemplateState           g_template;
GroupSnapshot           g_lastGroupSnapshot;
SelectionSuppressor     g_selSuppressor;
SelectionIdCache        g_lastCapturedIds;
DirectSizeGestureState  g_directSize;

// UI-thread-only reentrancy & sequence counters.
int                 g_inPersistenceRead = 0;
int                 g_inInternalSetInt  = 0;
uint64_t            g_setIntSeq         = 0;

// Resolved Cubase globals and direct helpers.
void* const*        g_midiSetupPtr      = nullptr;
InsertNoteFn        g_insertNote        = nullptr;
FStringAssignFn     g_fstringAssign     = nullptr;
GetActiveCtxFn      g_getActiveCtx      = nullptr;
TimeConvCtxFn       g_partToProject     = nullptr;
TimeConvCtxFn       g_projectToPart     = nullptr;
SelListenersFn      g_selListeners      = nullptr;
ListenerListFn      g_listenerAdd       = nullptr;
ListenerListFn      g_listenerRemove    = nullptr;
PixelToTimeFn       g_pixelToTime       = nullptr;
TimeToPixelFn       g_timeToPixel       = nullptr;
TimePosCtorFn       g_timePosCtor       = nullptr;
TimePosDtorFn       g_timePosDtor       = nullptr;
GetEventColorFn     g_getEventColor     = nullptr;
NoteCtorFn          g_noteCtor          = nullptr;
BrushCtorFn         g_brushCtor         = nullptr;
PenCtorFn           g_penCtor           = nullptr;
DrawRectFn          g_fillRect          = nullptr;
DrawRectFn          g_frameRect         = nullptr;
DrawRectFn          g_getClipRect       = nullptr; // GTK::PortDevice::getClip(drawSub, int32 out[4])
DrawRectFn          g_setClipRect       = nullptr; // GTK::PortDevice::setClip(drawSub, const int32 rect[4])
const uint8_t*      g_transposeFlagPtr  = nullptr; // gTransposeDisplayFlag (bit 0)

// v2: "latest change wins" bookkeeping and user settings (UI thread only; `selected` is mod-owned).
VelocityArbiter     g_velArbiter;
int32_t             g_lastToolbarVel    = -1;
std::atomic<void*>  g_toolbarVelBox     { nullptr }; // the toolbar Insert Velocity IntValue, cached at activation
uint64_t            g_templateSeq       = 0;
ULONGLONG           g_settingsStamp     = 0;
constexpr ULONGLONG kSettingsTtlMs      = 250;

// Original trampolines for hooked functions.
ToStringFn          g_origToString      = nullptr;
SetIntFn            g_origSetInt        = nullptr;
FromStringFn        g_origFromString    = nullptr;
GetInsertLenFn      g_origGetInsLen     = nullptr;
ResolveSnapFn       g_origResolve       = nullptr;
GetInsertVelFn      g_origGetInsVel     = nullptr;
AdapterRunFn        g_origAdapterRun    = nullptr;
OnStartFn           g_origOnStart       = nullptr;
OnMoveFn            g_origOnMove        = nullptr;
OnDragLenFn         g_origOnDragLen     = nullptr;
ComputePitchFn      g_origComputePitch  = nullptr;
OnPaintMoveFn       g_origPaintMove     = nullptr;
DoCurveManipFn      g_origDoCurve       = nullptr;
ChordRunFn          g_origChordRun      = nullptr;
ChordDragLenFn      g_origChordDrag     = nullptr;
WriteProjectFn      g_origWriteProj     = nullptr;
WritePrefsFn        g_origWritePrefs    = nullptr;
WriteArchiveFn      g_origWriteArch     = nullptr;
ReadProjectFn       g_origReadProj      = nullptr;
ReadPrefsFn         g_origReadPrefs     = nullptr;
ReadArchiveFn       g_origReadArch      = nullptr;
ReadEditSetFn       g_origReadEditSet   = nullptr;
EditStepFn          g_origStepUndo      = nullptr;
EditStepFn          g_origStepRedo      = nullptr;
PostSelChgFn        g_origPostSelChg    = nullptr;
SizeEndManipFn      g_origSizeEnd       = nullptr;
DirectSizeFn        g_origDirectSize    = nullptr;
TrimApplyFn         g_origTrimApply     = nullptr;
VelManipRunFn       g_origVelManipRun   = nullptr;
CtrlPaintMoveFn     g_origCtrlPaintMove = nullptr;
VelLaneSetNoteFn    g_origVelLaneSet    = nullptr;
CtrlDoCurveFn       g_origCtrlDoCurve   = nullptr;
ScaleCurveRunFn     g_origScaleCurveRun = nullptr;
InfoCtrlUpdateFn    g_origInfoUpdate    = nullptr;
ListValUpdateFn     g_origListUpdate    = nullptr;
LengthCmdDoItFn     g_origLenCmdDoIt    = nullptr;
VertCmdDoItFn       g_origVertCmdDoIt   = nullptr;
MouseMoveFn         g_origMouseMove     = nullptr;
MouseDownFn         g_origMouseDown     = nullptr;
MouseLeaveFn        g_origMouseLeave    = nullptr;
SetToolFn           g_origSetTool       = nullptr;
ViewerDtorFn        g_origViewerDtor    = nullptr;
DrawEventsFn        g_origDrawEvents    = nullptr;
IntSetIntFn         g_origIntSetInt     = nullptr;
ViewerKeyFn         g_origKeyDown       = nullptr;
ViewerKeyFn         g_origKeyUp         = nullptr;

// Synchronous per-gesture insert state (lives only while an insert entry point is on the call stack).
struct StampedExtraLive {
    void*   note         = nullptr;
    void*   insertCmd    = nullptr; // MInsertCommand* (owned by macroCmd when inPart==true, by us when inPart==false)
    double  dtTicks      = 0.0;
    int32_t dp           = 0;
    double  initLenTicks = 120.0;
    int32_t initVel      = 100;
    bool    inPart       = true;
};

struct InsertScopeState {
    int                           depth              = 0;
    bool                          active             = false;
    bool                          allowGroupStamp    = false;
    bool                          isChord            = false;
    bool                          groupStamped       = false;
    bool                          inOnStart          = false; // g_origOnStart is on the stack (computePitch override window)
    bool                          pitchLocked        = false; // the pitch lock put the anchor on the template pitch
    uint32_t                      lastLoggedMods     = 0xFFFFFFFFu; // real mods of the last pinned-move diagnostic line
    bool                          isLinearTimebase   = false;
    void*                         state              = nullptr;
    void*                         viewer             = nullptr;
    void*                         anchorNote         = nullptr;
    double                        initAnchorLenTicks = 0.0;
    int32_t                       initAnchorPitch    = 60;
    int32_t                       initAnchorVel      = 100;
    DragThresholdLatch            latch;
    std::vector<StampedExtraLive> extraNotes;
};

// Synchronous per-gesture interactive edit recorder (lives only during verified interactive
// Key / In-Place / List Editor resize & velocity operations — never across frames).
struct InteractiveEditScopeState {
    bool  active        = false;
    void* viewer        = nullptr;
    bool  trackLength   = false;
    bool  trackVelocity = false;
    bool  anyModified   = false;
    void* lastNote      = nullptr;
    void* lastNoteCtx   = nullptr;
};

// Synchronous Undo/Redo scope (lives only while EditStep::undo / EditStep::redo is on the stack).
// Stores opaque viewer key -> latest selection IDs snapshotted while the viewer was live in hkPostSelChange;
// raw viewer pointers are NEVER dereferenced after origFn(step) returns (NEW-M1).
struct UndoScopeState {
    int                                                        depth = 0;
    std::vector<std::pair<uintptr_t, std::vector<uint64_t>>>   viewerSelections;
};

thread_local InsertScopeState          g_scope;
thread_local InteractiveEditScopeState g_editScope;
thread_local UndoScopeState            g_undoScope;

void releaseDroppedExtraNotes();

struct ScopedInsert {
    InsertScopeState prev;
    explicit ScopedInsert(bool active, bool allowGroupStamp, bool isChord, void* state, void* viewer)
        : prev(std::move(g_scope))
    {
        g_scope = InsertScopeState{};
        g_scope.depth = prev.depth + 1;
        g_scope.active = active;
        g_scope.allowGroupStamp = allowGroupStamp;
        g_scope.isChord = isChord;
        g_scope.state = state;
        g_scope.viewer = viewer;
    }
    ~ScopedInsert()
    {
        releaseDroppedExtraNotes();
        g_scope = std::move(prev);
    }
    ScopedInsert(const ScopedInsert&) = delete;
    ScopedInsert& operator=(const ScopedInsert&) = delete;
};

struct ScopedInteractiveEdit {
    InteractiveEditScopeState prev;
    explicit ScopedInteractiveEdit(void* viewer, bool trackLength, bool trackVelocity)
        : prev(g_editScope)
    {
        g_editScope = InteractiveEditScopeState{};
        g_editScope.active        = (viewer != nullptr);
        g_editScope.viewer        = viewer;
        g_editScope.trackLength   = trackLength;
        g_editScope.trackVelocity = trackVelocity;
    }
    ~ScopedInteractiveEdit()
    {
        g_editScope = prev;
    }
    ScopedInteractiveEdit(const ScopedInteractiveEdit&) = delete;
    ScopedInteractiveEdit& operator=(const ScopedInteractiveEdit&) = delete;
};

struct DepthGuard {
    int& depth;
    explicit DepthGuard(int& d) : depth(d) { ++depth; }
    ~DepthGuard() { --depth; }
    DepthGuard(const DepthGuard&) = delete;
    DepthGuard& operator=(const DepthGuard&) = delete;
};

// ---------------------------------------------------------------------------
// Low-level object / vtable helpers
// ---------------------------------------------------------------------------
template <class R, class... Args>
inline R vcall(void* obj, size_t slot, Args... args)
{
    auto vt = *reinterpret_cast<void* const*>(obj);
    auto fn = reinterpret_cast<R(__fastcall*)(void*, Args...)>(reinterpret_cast<void* const*>(vt)[slot]);
    return fn(obj, args...);
}

inline bool isTypeOf(void* obj, const char* cls)
{
    return obj && vcall<uint8_t>(obj, kVslotIsTypeOf, cls, static_cast<uint8_t>(1)) != 0;
}

inline bool isExactClass(void* obj, const char* cls)
{
    return obj && vcall<uint8_t>(obj, kVslotIsTypeOf, cls, static_cast<uint8_t>(0)) != 0;
}

bool isExecutablePtr(const void* p)
{
    if (!p) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(p, &mbi, sizeof mbi)) return false;
    if (mbi.State != MEM_COMMIT) return false;
    constexpr DWORD kExec = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return (mbi.Protect & kExec) != 0 && (mbi.Protect & PAGE_GUARD) == 0;
}

bool checkVtableSlot(const void* vt, size_t slot, const char* what)
{
    if (!vt) {
        g_H->log(g_H, CU_LOG_ERROR, "vtable missing for %s", what);
        return false;
    }
    const void* fn = reinterpret_cast<const void* const*>(vt)[slot];
    if (!isExecutablePtr(fn)) {
        g_H->log(g_H, CU_LOG_ERROR, "vtable %s slot %zu (%p) is not executable", what, slot, fn);
        return false;
    }
    return true;
}

inline bool onUiThread()
{
    return GetCurrentThreadId() == g_uiThreadId;
}

bool refreshAndGetZhUi()
{
    if (onUiThread() && g_H && CU_HOST_HAS_FN(g_H, uiLanguage)) {
        const char* l = g_H->uiLanguage();
        g_isZhUi.store(l && std::strcmp(l, "zh") == 0, std::memory_order_relaxed);
    }
    return g_isZhUi.load(std::memory_order_relaxed);
}

void* globalLengthSnap()
{
    if (!g_midiSetupPtr) return nullptr;
    void* setup = *g_midiSetupPtr;
    if (!setup) return nullptr;
    return *reinterpret_cast<void* const*>(static_cast<const char*>(setup) + kOffSetupLengthSnap);
}

void* viewerLengthSnapObj(void* viewer)
{
    if (!viewer) return nullptr;
    return *reinterpret_cast<void* const*>(static_cast<const char*>(viewer) + kOffViewerLengthSnap);
}

// The viewer's own Length Quantize index (PMidiLengthSnap value); -1 without a snap object.
int32_t viewerSnapIndex(void* viewer)
{
    void* snap = viewerLengthSnapObj(viewer);
    return snap ? *reinterpret_cast<const int16_t*>(static_cast<const char*>(snap) + kOffLengthSnapIdx) : -1;
}

bool viewerSnapIsCuantify(void* viewer)
{
    return viewerSnapIndex(viewer) == kCuantifySnapIndex;
}

// Resolves a viewer or paired PMidiControllerView to a non-drum PMidiViewer*.
void* resolveNonDrumMidiViewer(void* obj)
{
    if (!obj) return nullptr;
    void* viewer = nullptr;
    if (isTypeOf(obj, "PMidiViewer")) {
        viewer = obj;
    } else if (isTypeOf(obj, "PMidiControllerView")) {
        viewer = *reinterpret_cast<void* const*>(static_cast<const char*>(obj) + kOffCtrlViewMidiViewer);
    }
    if (!viewer || !isTypeOf(viewer, "PMidiViewer") || isTypeOf(viewer, "PDrumViewer")) {
        return nullptr;
    }
    return viewer;
}

// Note & part accessors (Cubase 16.0.5.174 verified vslots).
inline void    noteSetStart(void* note, double st)    { vcall<void>(note, kVslotNoteSetStart, st); }
inline double  noteGetStart(void* note)               { return vcall<double>(note, kVslotNoteGetStart); }
inline double  noteGetLength(void* note)              { return vcall<double>(note, kVslotNoteGetLength); }
inline void    noteSetLength(void* note, double len)  { vcall<void>(note, kVslotNoteSetLength, len); }
inline bool    noteIsSelected(void* note)             { return vcall<uint8_t>(note, kVslotNoteIsSelected) != 0; }
inline int32_t noteGetVelocity(void* note)            { return static_cast<int32_t>(vcall<uint8_t>(note, kVslotNoteGetVelocity)); }
inline void    noteSetVelocity(void* note, int32_t v) { vcall<void>(note, kVslotNoteSetVelocity, static_cast<uint8_t>(clampVelocity(v))); }
inline int32_t noteGetPitch(void* note)               { return vcall<int32_t>(static_cast<char*>(note) + kOffNotePitchSubobj, kVslotPitchGet); }
inline void    noteSetPitch(void* note, int32_t p)    { vcall<void>(static_cast<char*>(note) + kOffNotePitchSubobj, kVslotPitchSet, clampPitch(p), static_cast<int32_t>(0)); }

// Mirrors MCommand::doCmd (0x271F660) & MCommand::undoCmd (0x271F6B0) state machine.
inline bool doMCommand(void* cmd)
{
    if (!cmd) return false;
    vcall<void>(cmd, kVslotCmdSetState, static_cast<int32_t>(0));
    uint8_t ok = vcall<uint8_t>(cmd, kVslotCmdDoIt);
    if (ok) vcall<void>(cmd, kVslotCmdSetState, static_cast<int32_t>(1));
    return ok != 0;
}

inline bool undoMCommand(void* cmd)
{
    if (!cmd) return false;
    vcall<void>(cmd, kVslotCmdSetState, static_cast<int32_t>(1));
    uint8_t ok = vcall<uint8_t>(cmd, kVslotCmdUndoIt);
    if (ok) vcall<void>(cmd, kVslotCmdSetState, static_cast<int32_t>(2));
    return ok != 0;
}

void releaseDroppedExtraNotes()
{
    for (auto& en : g_scope.extraNotes) {
        if (!en.inPart && en.insertCmd) {
            // MInsertCommand state == 2 (kUndone), ownsEvent == 1: release() destroys both
            // MInsertCommand and its detached MMidiNote through Cubase's own allocator.
            vcall<uint32_t>(en.insertCmd, kVslotRelease);
            en.insertCmd = nullptr;
            en.note      = nullptr;
        }
    }
}

inline void partNotifyEventChange(void* part, void* ev, uint32_t flag)
{
    if (part && ev) vcall<void>(part, kVslotPartNotifyEvent, ev, flag);
}

inline void partChanged(void* part, int32_t msg)
{
    if (part) vcall<void>(part, kVslotChanged, msg);
}

// Per-note MEditContext lookup via (viewer + 0x138)->vslot 3 (+0x18), falling back to active context.
void* getEventEditContext(void* viewer, void* ev)
{
    if (!viewer) return nullptr;
    void* holder = static_cast<char*>(viewer) + kOffViewerEditCtxHolder;
    void* ctx = ev ? vcall<void*>(holder, kVslotHolderGetEventCtx, ev, static_cast<int32_t>(0)) : nullptr;
    if (!ctx) ctx = g_getActiveCtx(holder);
    return ctx;
}

// ---------------------------------------------------------------------------
// Timebase conversions (musical ticks vs linear seconds via embedded ctx+0xE0)
// ---------------------------------------------------------------------------
bool ctxIsLinear(void* ctx)
{
    if (!ctx) return false;
    return *reinterpret_cast<const int32_t*>(static_cast<const char*>(ctx) + kOffCtxTimebase) != 0;
}

// Converts a part-relative span (partStart, partLen) to musical 480 PPQ ticks.
// Refuses conversion (returns false) if ctx is null, preventing raw linear seconds from
// ever being mistaken for musical ticks.
bool partSpanToTicks(void* ctx, double partStart, double partLen, double& outStartTicks, double& outLenTicks)
{
    if (!ctx || !std::isfinite(partStart) || !std::isfinite(partLen) || partLen <= 0.0) return false;
    if (!ctxIsLinear(ctx)) {
        double originTicks = *reinterpret_cast<const double*>(static_cast<const char*>(ctx) + kOffCtxPartOrigin);
        outStartTicks = (std::isfinite(originTicks) ? originTicks : 0.0) + partStart;
        outLenTicks = partLen;
        return true;
    }
    void* conv = static_cast<char*>(ctx) + kOffCtxTimeConvEmbedded; // embedded subobject!
    double startProjSec = g_partToProject(ctx, partStart);
    double endProjSec   = g_partToProject(ctx, partStart + partLen);
    double startTicks   = vcall<double>(conv, kVslotTimeConvSecToTicks, startProjSec);
    double endTicks     = vcall<double>(conv, kVslotTimeConvSecToTicks, endProjSec);
    double lenTicks     = endTicks - startTicks;
    if (!std::isfinite(startTicks) || !std::isfinite(lenTicks) || lenTicks <= 0.0) return false;
    outStartTicks = startTicks;
    outLenTicks = lenTicks;
    return true;
}

// Converts a musical length in ticks at partStart into part units (ticks or seconds).
bool ticksToPartLength(void* ctx, double partStart, double lenTicks, double& outPartLen)
{
    if (!std::isfinite(partStart) || !std::isfinite(lenTicks) || lenTicks <= 0.0) return false;
    double safeTicks = std::max(kMinStampNoteTicks, lenTicks);
    if (!ctxIsLinear(ctx)) {
        outPartLen = safeTicks;
        return true;
    }
    void* conv = static_cast<char*>(ctx) + kOffCtxTimeConvEmbedded;
    double startProjSec   = g_partToProject(ctx, partStart);
    double startProjTicks = vcall<double>(conv, kVslotTimeConvSecToTicks, startProjSec);
    double endProjSec     = vcall<double>(conv, kVslotTimeConvTicksToSec, startProjTicks + safeTicks);
    double endPart        = g_projectToPart(ctx, endProjSec);
    double partLen        = endPart - partStart;
    if (!std::isfinite(partLen) || partLen <= 0.0) return false;
    outPartLen = std::max(kMinLinearPartSeconds, partLen);
    return true;
}

// Converts a relative offset + length in musical ticks from anchorPartStart into part units.
bool ticksOffsetToPartSpan(void* ctx, double anchorPartStart, double dtTicks, double lenTicks,
                           double& outPartStart, double& outPartLen)
{
    if (!std::isfinite(anchorPartStart) || !std::isfinite(dtTicks) || !std::isfinite(lenTicks) || lenTicks <= 0.0)
        return false;
    double safeDt  = std::max(0.0, dtTicks);
    double safeLen = std::max(kMinStampNoteTicks, lenTicks);
    if (!ctxIsLinear(ctx)) {
        outPartStart = anchorPartStart + safeDt;
        outPartLen = safeLen;
        return true;
    }
    void* conv = static_cast<char*>(ctx) + kOffCtxTimeConvEmbedded;
    double anchorProjSec   = g_partToProject(ctx, anchorPartStart);
    double anchorProjTicks = vcall<double>(conv, kVslotTimeConvSecToTicks, anchorProjSec);
    double startProjSec    = vcall<double>(conv, kVslotTimeConvTicksToSec, anchorProjTicks + safeDt);
    double endProjSec      = vcall<double>(conv, kVslotTimeConvTicksToSec, anchorProjTicks + safeDt + safeLen);
    double pStart          = g_projectToPart(ctx, startProjSec);
    double pEnd            = g_projectToPart(ctx, endProjSec);
    double pLen            = pEnd - pStart;
    if (!std::isfinite(pStart) || !std::isfinite(pLen) || pLen <= 0.0) return false;
    outPartStart = pStart;
    outPartLen = std::max(kMinLinearPartSeconds, pLen);
    return true;
}

// ---------------------------------------------------------------------------
// Template publishing (UI thread only)
// ---------------------------------------------------------------------------
void publishTemplateState(const TemplateState& next)
{
    g_template = next;
    ++g_templateSeq;
}

// ---------------------------------------------------------------------------
// RAII guards for lock-free stock swap & persistence sanitization
// ---------------------------------------------------------------------------

// Temporarily points only this viewer's PMidiLengthSnap* (+0x468) at a stack-local stock
// copy (value = 0 / Quantize Link). Never mutates the shared global PMidiLengthSnap and
// never holds a mutex across calls into Cubase.
struct ScopedViewerSnapSwap {
    void**               slotPtr  = nullptr;
    void*                origSnap = nullptr;
    LocalStockLengthSnap localStock{};
    bool                 swapped  = false;

    ScopedViewerSnapSwap(void* viewer, void* snap)
    {
        if (viewer && snap) {
            slotPtr  = reinterpret_cast<void**>(static_cast<char*>(viewer) + kOffViewerLengthSnap);
            origSnap = *slotPtr;
            if (origSnap == snap) {
                localStock.vptr     = *reinterpret_cast<void* const*>(snap);
                localStock.refCount = 1;
                localStock.pad0C    = 0;
                localStock.value    = static_cast<int16_t>(kQuantizeLinkIndex);
                localStock.pad12    = 0;
                localStock.pad14    = 0;
                *slotPtr            = &localStock;
                swapped             = true;
            }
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

// Temporarily swaps PLengthSnapValue::value (+0x40) from 25 -> 0 -> 25 without firing notifications,
// so index 25 is never written to .cpr projects, Defaults.xml, or binary FArchive streams.
struct ScopedPersistSanitizeGuard {
    int32_t* valPtr  = nullptr;
    bool     swapped = false;

    ScopedPersistSanitizeGuard()
    {
        void* ls = globalLengthSnap();
        if (ls) {
            valPtr = reinterpret_cast<int32_t*>(static_cast<char*>(ls) + kOffSnapValValue);
            if (*valPtr == kCuantifySnapIndex) {
                *valPtr = kQuantizeLinkIndex;
                swapped = true;
            }
        }
    }
    ~ScopedPersistSanitizeGuard()
    {
        if (swapped && valPtr) {
            *valPtr = kCuantifySnapIndex;
        }
    }
    ScopedPersistSanitizeGuard(const ScopedPersistSanitizeGuard&) = delete;
    ScopedPersistSanitizeGuard& operator=(const ScopedPersistSanitizeGuard&) = delete;
};

void setLengthSnapInternal(void* lengthSnap, int32_t val)
{
    if (!lengthSnap) return;
    DepthGuard dg(g_inInternalSetInt);
    if (g_origSetInt) g_origSetInt(lengthSnap, val);
    else vcall<void>(lengthSnap, kVslotValueSetInt, val);
}

void persistSelectedSetting(bool selected)
{
    g_settings.selected = selected;
    if (g_H && g_H->settingSet) {
        g_H->settingSet(g_H, "selected", selected ? "true" : "false");
    }
}

bool readSettingText(const char* key, char* buf, size_t cap)
{
    if (!g_H || !g_H->settingGet) return false;
    buf[0] = '\0';
    return g_H->settingGet(g_H, key, buf, static_cast<int>(cap)) >= 0;
}

void logSettings(const char* what, const Settings& s)
{
    g_H->log(g_H, CU_LOG_INFO, "%s: velocitySource=%s ghost=%s groupTemplate=%s dragThresholdPx=%d doubleClickFollows=%s ghostOtherValues=%s selected=%s",
             what, velocitySourceName(s.velocitySource), s.ghost ? "true" : "false",
             s.groupTemplate ? "true" : "false", s.dragThresholdPx,
             s.doubleClickFollows ? "true" : "false", s.ghostOtherValues ? "true" : "false", s.selected ? "true" : "false");
}

// The five user settings (Settings > Mods > Cuantify) change without telling the mod: settingGet
// reads the file on every call, so they are read at use time. A read happens at most every
// kSettingsTtlMs, which keeps hot paths (mouse move, insert) free of file I/O while a change still
// takes effect within a quarter of a second. `selected` is owned by the mod and never re-read here.
void refreshSettings(bool force)
{
    if (!g_H || !g_H->settingGet || !onUiThread()) return;
    ULONGLONG now = GetTickCount64();
    if (!force && g_settingsStamp != 0 && now - g_settingsStamp < kSettingsTtlMs) return;
    g_settingsStamp = now ? now : 1;

    Settings next = g_settings;
    char vs[64]{}, legacy[64]{}, buf[64]{};
    bool hasVs     = readSettingText("velocitySource", vs, sizeof vs);
    bool hasLegacy = readSettingText("copyVelocity", legacy, sizeof legacy);
    next.velocitySource = resolveVelocitySource(hasVs ? vs : nullptr, hasLegacy ? legacy : nullptr);
    next.ghost          = readSettingText("ghost", buf, sizeof buf) ? parseBoolSetting(buf, true) : true;
    next.dragThresholdPx = readSettingText("dragThresholdPx", buf, sizeof buf)
                               ? parseThresholdSetting(buf, kDefaultDragThreshPx) : kDefaultDragThreshPx;
    next.groupTemplate  = readSettingText("groupTemplate", buf, sizeof buf) ? parseBoolSetting(buf, true) : true;
    next.doubleClickFollows = readSettingText("doubleClickFollows", buf, sizeof buf) ? parseBoolSetting(buf, true) : true;
    next.ghostOtherValues = readSettingText("ghostOtherValues", buf, sizeof buf) ? parseBoolSetting(buf, true) : true;

    bool changed = next.velocitySource != g_settings.velocitySource || next.ghost != g_settings.ghost ||
                   next.dragThresholdPx != g_settings.dragThresholdPx || next.groupTemplate != g_settings.groupTemplate ||
                   next.doubleClickFollows != g_settings.doubleClickFollows ||
                   next.ghostOtherValues != g_settings.ghostOtherValues;
    g_settings = next;
    if (changed && !force) logSettings("settings changed", g_settings);
}

const Settings& liveSettings()
{
    refreshSettings(false);
    return g_settings;
}

void loadSettings()
{
    g_settings = Settings{};
    char buf[64]{};
    if (readSettingText("selected", buf, sizeof buf)) {
        g_settings.selected = parseBoolSetting(buf, false);
    } else if (g_H && g_H->settingSet) {
        g_H->settingSet(g_H, "selected", "false");
    }
    // An old v1 `copyVelocity=false` reads as `toolbar`; the settings page only knows `velocitySource`
    // (an absent key shows "latest" there), so write the resolved value once.
    char vs[64]{}, legacy[64]{};
    if (!readSettingText("velocitySource", vs, sizeof vs) && readSettingText("copyVelocity", legacy, sizeof legacy) &&
        g_H->settingSet) {
        const char* name = velocitySourceName(resolveVelocitySource(nullptr, legacy));
        g_H->settingSet(g_H, "velocitySource", name);
        g_H->log(g_H, CU_LOG_INFO, "settings: old copyVelocity=%s carried over as velocitySource=%s", legacy, name);
    }
    refreshSettings(true);
    logSettings("settings read", g_settings);
}

// True when a new note takes the template's velocity instead of the toolbar Insert Velocity box.
bool templateVelocityWins()
{
    return g_velArbiter.useTemplateVelocity(liveSettings().velocitySource, g_template.hasValue());
}

// ---------------------------------------------------------------------------
// Selection collection & interactive edit capture helpers
// ---------------------------------------------------------------------------

// Collects only opaque note IDs directly from a live MSelection* (bounded by kMaxSelectionScan).
std::vector<uint64_t> collectSelectionNoteIds(void* sel)
{
    std::vector<uint64_t> ids;
    if (!sel) return ids;

    int32_t count = vcall<int32_t>(sel, kVslotSelCount);
    if (count <= 0 || static_cast<size_t>(count) > kMaxSelectionScan) return ids;

    ids.reserve(static_cast<size_t>(count));
    for (int32_t i = 0; i < count; ++i) {
        void* item = vcall<void*>(sel, kVslotSelAt, i);
        if (item && isTypeOf(item, "MMidiNote")) {
            ids.push_back(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(item)));
        }
    }
    return ids;
}

// Collects only opaque note IDs of currently selected MMidiNotes from a live viewer.
std::vector<uint64_t> collectSelectedNoteIds(void* viewer)
{
    if (!viewer) return {};
    void* sel = vcall<void*>(viewer, kVslotViewerGetSel);
    return collectSelectionNoteIds(sel);
}

// Captures raw part-space measurements of selected MMidiNotes for before/after diffing.
bool snapshotSelectedNoteMeasures(void* viewer, std::vector<NoteMeasure>& out)
{
    out.clear();
    if (!viewer) return false;
    void* sel = vcall<void*>(viewer, kVslotViewerGetSel);
    if (!sel) return false;

    int32_t count = vcall<int32_t>(sel, kVslotSelCount);
    if (count <= 0 || static_cast<size_t>(count) > kMaxSelectionScan) return false;

    out.reserve(std::min<size_t>(static_cast<size_t>(count), kMaxGroupTemplateNotes));
    for (int32_t i = 0; i < count; ++i) {
        void* item = vcall<void*>(sel, kVslotSelAt, i);
        if (!item || !isTypeOf(item, "MMidiNote")) continue;
        if (out.size() >= kMaxGroupTemplateNotes) return false; // oversized -> leave template unchanged
        NoteMeasure m;
        m.id        = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(item));
        m.startPart = noteGetStart(item);
        m.lenPart   = noteGetLength(item);
        m.velocity  = noteGetVelocity(item);
        out.push_back(m);
    }
    return !out.empty();
}

bool noteMeasuresChanged(const std::vector<NoteMeasure>& before,
                         const std::vector<NoteMeasure>& after,
                         bool checkLength, bool checkVelocity)
{
    if (before.size() != after.size()) return true;
    for (size_t i = 0; i < before.size(); ++i) {
        if (before[i].id != after[i].id) return true;
        if (checkLength &&
            (std::fabs(before[i].lenPart - after[i].lenPart) > 1e-9 ||
             std::fabs(before[i].startPart - after[i].startPart) > 1e-9)) {
            return true;
        }
        if (checkVelocity && before[i].velocity != after[i].velocity) {
            return true;
        }
    }
    return false;
}

// Collects all selected MMidiNotes from viewer using each note's own MEditContext (L4, H4).
// Sets outExceededCap = true (and returns false) if the selection exceeds kMaxGroupTemplateNotes (M5).
bool collectViewerSelectedNotes(void* viewer,
                                std::vector<RawNote>& outNotes,
                                std::vector<uint64_t>& outIds,
                                bool& outExceededCap)
{
    outNotes.clear();
    outIds.clear();
    outExceededCap = false;
    if (!viewer) return false;

    void* sel = vcall<void*>(viewer, kVslotViewerGetSel);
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

        void* ctx = getEventEditContext(viewer, item);
        double startTicks = 0.0, lenTicks = 0.0;
        if (!partSpanToTicks(ctx, noteGetStart(item), noteGetLength(item), startTicks, lenTicks))
            continue;

        uint64_t id = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(item));
        RawNote rn;
        rn.startTicks  = startTicks;
        rn.lengthTicks = lenTicks;
        rn.pitch       = noteGetPitch(item);
        rn.velocity    = noteGetVelocity(item);
        rn.id          = id;
        outNotes.push_back(rn);
        outIds.push_back(id);
    }

    return !outNotes.empty();
}

// Pitch-only edits (move, transpose) of the template's own notes: the pitch lock follows the stamp anchor of the notes
// last touched (refreshAnchorPitch: the selection must be exactly the template's notes).
bool applyAnchorPitchRefresh(const std::vector<RawNote>& notes)
{
    TemplateState next = g_template;
    int32_t before = next.anchorPitch;
    if (!refreshAnchorPitch(next, notes)) return false;
    publishTemplateState(next);
    g_H->log(g_H, CU_LOG_INFO, "template anchor pitch follows the edited note(s): %d -> %d", before, next.anchorPitch);
    return true;
}

// A pitch-only edit may raise no selection event: re-read the viewer's selection right before the pitch lock is used.
void refreshAnchorPitchFromViewer(void* viewer)
{
    if (!viewer || !g_template.hasAnchorPitch() || g_template.anchorId == 0) return;
    void* sel = vcall<void*>(viewer, kVslotViewerGetSel);
    // The raw count also holds non-note events (CC ...): skip only when there are fewer than the anchor's set.
    if (!sel || static_cast<size_t>(vcall<int32_t>(sel, kVslotSelCount)) < g_template.anchorSetSize) return;

    std::vector<RawNote> notes;
    std::vector<uint64_t> ids;
    bool exceededCap = false;
    if (collectViewerSelectedNotes(viewer, notes, ids, exceededCap)) applyAnchorPitchRefresh(notes);
}

// The pitch lock is a state (toggled by the "Toggle pitch lock" key command, see togglePitchLock), not saved across
// restarts. It counts only while the template has an anchor pitch; otherwise it switches itself off.
bool g_pitchLockOn = false;
bool g_commandSet  = false; // the key command handler is registered with the core

void pitchLockOff(const char* why)
{
    if (!g_pitchLockOn) return;
    g_pitchLockOn = false;
    g_H->log(g_H, CU_LOG_INFO, "pitch lock off (%s)", why);
}

// `viewer` (a Key Editor, may be null) is only for the lazy re-read of the anchor pitch.
bool pitchLockActive(void* viewer)
{
    if (!g_pitchLockOn) return false;
    refreshAnchorPitchFromViewer(viewer);
    if (!g_template.hasAnchorPitch()) { pitchLockOff("no template anchor pitch"); return false; }
    return true;
}

void logOversizedOnce(int32_t rawCount)
{
    if (!g_loggedOversized && g_H && g_H->log) {
        g_loggedOversized = true;
        g_H->log(g_H, CU_LOG_INFO,
                 "selection exceeds %zu-note group cap (count=%d); leaving template unchanged",
                 kMaxGroupTemplateNotes, rawCount);
    }
}

int32_t toolbarVelocityNow()
{
    void* box = g_toolbarVelBox.load(std::memory_order_acquire);
    return box ? *reinterpret_cast<const int32_t*>(static_cast<const char*>(box) + kOffIntValueValue) : -1;
}

// velocityGiven: the user just gave a velocity to the note (v2 "latest change wins": the template side wins).
void captureSingleNoteWithCtx(void* note, void* ctx, bool recordAsCapturedId = false, bool velocityGiven = false)
{
    if (!note || !ctx || !isTypeOf(note, "MMidiNote")) return;
    double st = 0.0, lenTicks = 0.0;
    if (!partSpanToTicks(ctx, noteGetStart(note), noteGetLength(note), st, lenTicks)) return;

    g_selSuppressor.clear();
    g_lastGroupSnapshot.clear();
    if (recordAsCapturedId) {
        g_lastCapturedIds.set({ static_cast<uint64_t>(reinterpret_cast<uintptr_t>(note)) });
    } else {
        g_lastCapturedIds.clear();
    }
    TemplateState next = g_template;
    if (captureSingleNote(next, lenTicks, noteGetVelocity(note), noteGetPitch(note),
                          static_cast<uint64_t>(reinterpret_cast<uintptr_t>(note)))) {
        publishTemplateState(next);
        if (velocityGiven) g_velArbiter.onTemplateVelocityGiven();
    }
}

// Unified commit handler for all verified interactive Key / In-Place / List Editor
// resize and velocity edits. Runs on the UI thread after Cubase commits the batch.
// velocityGiven: the edit gave a velocity to the note(s) (v2 "latest change wins": template side wins).
void finishInteractiveEdit(void* viewer, void* singleHintNote, void* singleHintCtx, bool velocityGiven = false)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread()) return;
    if (g_undoScope.depth > 0 || g_scope.depth > 0) return;
    if (!viewer || isTypeOf(viewer, "PDrumViewer")) return;

    // Unselected note edit (e.g., sweeping an unselected bar in Velocity Lane or trimming
    // an unselected note with the Trim tool) -> capture that note as single-note template.
    if (singleHintNote && isTypeOf(singleHintNote, "MMidiNote") && !noteIsSelected(singleHintNote)) {
        void* ctx = singleHintCtx ? singleHintCtx : getEventEditContext(viewer, singleHintNote);
        captureSingleNoteWithCtx(singleHintNote, ctx, /*recordAsCapturedId=*/false, velocityGiven);
        return;
    }

    // Selected note or multi-note group edit: re-capture atomically from the live selection
    // with per-note MEditContext (handles stamped, moved, transposed, and left-edge-resized
    // groups cleanly in one pass without mid-batch anchor drift).
    std::vector<RawNote> notes;
    std::vector<uint64_t> ids;
    bool exceededCap = false;
    if (!collectViewerSelectedNotes(viewer, notes, ids, exceededCap)) {
        if (exceededCap) {
            g_lastGroupSnapshot.clear();
            g_lastCapturedIds.clear();
            void* sel = vcall<void*>(viewer, kVslotViewerGetSel);
            logOversizedOnce(sel ? vcall<int32_t>(sel, kVslotSelCount) : -1);
            return;
        }
        if (singleHintNote && isTypeOf(singleHintNote, "MMidiNote")) {
            void* ctx = singleHintCtx ? singleHintCtx : getEventEditContext(viewer, singleHintNote);
            captureSingleNoteWithCtx(singleHintNote, ctx, /*recordAsCapturedId=*/false, velocityGiven);
        }
        return;
    }

    g_loggedOversized = false;
    g_selSuppressor.clear();

    TemplateState next = g_template;
    if (captureSelection(next, g_lastGroupSnapshot, notes, liveSettings().groupTemplate)) {
        g_lastCapturedIds.set(ids);
        publishTemplateState(next);
        if (velocityGiven) g_velArbiter.onTemplateVelocityGiven();
    } else {
        g_lastCapturedIds.clear();
    }
}

// Raw Steinberg MSelection::ChangeEvent listener (vptr[0] = onChange(this, const ChangeEvent*)).
struct SelectionListener { void** vt; };

void __fastcall selOnChange(SelectionListener*, const void* ev)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || !ev) return;
    if (g_scope.depth > 0 || g_undoScope.depth > 0) return;

    void* sender = *reinterpret_cast<void* const*>(ev);
    void* viewer = resolveNonDrumMidiViewer(sender);
    if (!viewer) return;

    void* sel = vcall<void*>(viewer, kVslotViewerGetSel);
    if (!sel) return;

    int32_t count = vcall<int32_t>(sel, kVslotSelCount);
    if (count <= 0) {
        g_loggedOversized = false;
        g_selSuppressor.clear();
        g_lastCapturedIds.clear();
        g_lastGroupSnapshot.clear();
        return;
    }

    std::vector<RawNote> notes;
    std::vector<uint64_t> noteIds;
    bool exceededCap = false;
    if (!collectViewerSelectedNotes(viewer, notes, noteIds, exceededCap)) {
        if (exceededCap) {
            g_lastGroupSnapshot.clear();
            g_selSuppressor.clear();
            g_lastCapturedIds.clear();
            logOversizedOnce(count);
        }
        return;
    }

    g_loggedOversized = false;

    // Persistent multi-set filter: keeps suppression armed across repeated ChangeEvents
    // emitted by PKeyEditViewer + paired Velocity Lane / CC lanes / List Editor (H2),
    // Chord tool inserts (M1), and multi-viewer Undo/Redo restores (H3, NEW-M1).
    if (g_selSuppressor.matchesAndMaintain(noteIds)) {
        applyAnchorPitchRefresh(notes); // a stamped group moved / transposed in place
        return;
    }

    // Same-membership refresh filter (NEW-M2): MTimeView::postSelChange and List Editor sync
    // re-emit ChangeEvent without membership changes (e.g., after MIDI Functions or matrix refresh).
    // Interactive length/velocity edits update g_template explicitly via finishInteractiveEdit.
    if (g_lastCapturedIds.matches(noteIds)) {
        applyAnchorPitchRefresh(notes);
        return;
    }

    TemplateState next = g_template;
    if (captureSelection(next, g_lastGroupSnapshot, notes, liveSettings().groupTemplate)) {
        g_lastCapturedIds.set(noteIds);
        publishTemplateState(next);
        // Selecting note(s) puts their velocity(ies) on the template side (v2 "latest change wins") - unless every
        // velocity equals the toolbar box (a note Cubase just inserted and auto-selected): nothing was given then.
        if (templateVelocityDiffers(next, toolbarVelocityNow())) g_velArbiter.onTemplateVelocityGiven();
    } else {
        g_lastCapturedIds.clear();
    }
}

void __fastcall selNoop(SelectionListener*) {}
void* g_selVt[8] = {
    reinterpret_cast<void*>(&selOnChange),
    reinterpret_cast<void*>(&selNoop),
    reinterpret_cast<void*>(&selNoop),
    reinterpret_cast<void*>(&selNoop),
    reinterpret_cast<void*>(&selNoop),
    reinterpret_cast<void*>(&selNoop),
    reinterpret_cast<void*>(&selNoop),
    reinterpret_cast<void*>(&selNoop),
};
SelectionListener g_selListener{ g_selVt };

// ---------------------------------------------------------------------------
// v2 hover ghost: what a Draw click would insert, drawn translucent inside Cubase's own note painting
// ---------------------------------------------------------------------------
constexpr uint16_t kGhostFillAlpha16   = 0x6B00; // ~42 %: the opacity of the approved demo's ghost
constexpr uint16_t kGhostBorderAlpha16 = 0x6B00;
constexpr int32_t  kGhostInvalidatePad = 2;      // px around the ghost that are repainted when it moves
constexpr int32_t  kGhostDirtyPad      = 4;      // MEventViewer::drawEvents widens the dirty rect by event margins
constexpr int      kGhostDiagBudget    = 8;      // geometry cross-checks against Cubase's own getEventRect
constexpr uint8_t  kVkeySteinbergAlt   = 0x38;   // ... and of Alt (Ctrl is 0x37)

// One ghost note as plain values. Geometry is kept in project time + displayed pitch and turned into
// pixels at paint time, so zooming or scrolling while the mouse is still keeps the ghost on the grid.
struct GhostNoteModel {
    double   projStart    = 0.0;   // project time, same unit as MTimePos::value
    double   projEnd      = 0.0;
    int32_t  displayPitch = 60;    // row the note is drawn in (stored pitch + transpose display offset)
    uint16_t body[4]      = { 0, 0, 0, 0 }; // Cubase's note colour {r, g, b, a}, copied at once (the UColor is shared)
};

struct GhostKey {
    double    snapped = 0.0;       // snapped start (project time) of the anchor
    int32_t   pitch   = -1;        // displayed pitch row of the anchor
    uint64_t  tplSeq  = 0;         // template version
    int32_t   velBits = 0;         // velocity decision (template or toolbar) + toolbar value
    uintptr_t ctxKey  = 0;         // identity of the target edit context, never dereferenced
    bool      pitchLock = false;   // anchor pitch locked to the template's (then `pitch` is that stored pitch)
    double    stockLen  = 0.0;     // a stock ghost's insert length (it changes with the Quantize grid within one cell)
    int32_t   snapIdx   = -1;      // the viewer's Length Quantize value (a stock ghost's length depends on it)

    bool operator==(const GhostKey& o) const
    {
        return snapped == o.snapped && pitch == o.pitch && tplSeq == o.tplSeq &&
               velBits == o.velBits && ctxKey == o.ctxKey && pitchLock == o.pitchLock && snapIdx == o.snapIdx &&
               stockLen == o.stockLen;
    }
};

struct GhostState {
    bool                        visible = false;
    void*                       viewer  = nullptr; // identity of the viewer showing the ghost; the dtor hook drops it
    GhostKey                    key;
    std::vector<GhostNoteModel> notes;
};

GhostState g_ghost;
int        g_inMouseDown   = 0;       // depth of Cubase's own onMouseDown (it runs the whole gesture)
bool       g_ghostBroken   = false;   // an exception inside a Cubase call switched the ghost off for this session
void*      g_hoverViewer   = nullptr; // the Key Editor the pointer is over (null after leave / mouse-down / viewer dtor) and the
int32_t    g_hoverPt[2]    = { 0, 0 };// pointer there (view coordinates): a Shift press / release re-evaluates the ghost from here
POINT      g_hoverScreen   = { 0, 0 };// the cursor in screen coordinates at that hover (a different one = the pointer has left)
void*      g_scratchNote   = nullptr; // one MMidiNote that is never inserted anywhere, used for colour and geometry probes
bool       g_scratchFailed = false;
int        g_ghostDiagLeft = kGhostDiagBudget;
int        g_ghostDiagLeftStock = kGhostDiagBudget; // the same cross-check for the stock ghost (other Length Quantize values)
DWORD      g_lastSehCode   = 0;

// MTimePos with a settable value (default ctor = project time base, the one pixelToTime hands out).
struct TimePos {
    alignas(16) unsigned char buf[kTimePosBytes];
    TimePos()
    {
        std::memset(buf, 0, sizeof buf);
        g_timePosCtor(buf);
    }
    explicit TimePos(double v) : TimePos() { value() = v; }
    ~TimePos() { g_timePosDtor(buf); }
    double& value() { return *reinterpret_cast<double*>(buf + kOffTimePosValue); }
    TimePos(const TimePos&) = delete;
    TimePos& operator=(const TimePos&) = delete;
};

inline bool anyMouseButtonDown()
{
    return ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0;
}

inline bool altKeyDown()
{
    return (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
}

// A click here would start the note-insert gesture: the Draw tool, or the Object Selection tool with Alt held
// (toolInsertsOnClick). The caller tests "pointer over a note" separately.
inline bool viewerToolInserts(void* viewer, bool altHeld)
{
    void* tool = vcall<void*>(viewer, kVslotViewerGetTool);
    return tool && toolInsertsOnClick(isTypeOf(tool, "GDrawTool"), isTypeOf(tool, "GSelectTool"), altHeld);
}

double viewerVZoom(void* viewer)
{
    void* z = vcall<void*>(viewer, kVslotViewerVZoom);
    return z ? vcall<double>(z, kVslotZoomGetValue) : 1.0;
}

bool viewerKeyboardFolded(void* viewer)
{
    void* fold = *reinterpret_cast<void* const*>(static_cast<const char*>(viewer) + kOffViewerFoldModel);
    return fold && *reinterpret_cast<const int32_t*>(static_cast<const char*>(fold) + kOffFoldModelActive) != 0;
}

// Same test as MidiViewerAdapter (0x2164060): the viewer shows transposed pitches.
bool transposeDisplayActive(void* viewer)
{
    uint32_t flags = *reinterpret_cast<const uint32_t*>(static_cast<const char*>(viewer) + kOffViewerFlags);
    if ((flags & 0x200000u) != 0) return true;
    return g_transposeFlagPtr && (*g_transposeFlagPtr & 1u) != 0;
}

// Number of edit contexts (parts) the viewer shows. The list is an embedded member object at viewer + 0x140
// (not a base class, so no RTTI vtable to verify at start): its slot is checked once, on first use.
int32_t viewerContextCount(void* viewer)
{
    static int checked = 0; // 0 = not yet, 1 = usable, -1 = not usable
    void* list = static_cast<char*>(viewer) + kOffViewerCtxList;
    if (checked == 0) {
        const void* vt = *reinterpret_cast<const void* const*>(list);
        checked = (vt && isExecutablePtr(reinterpret_cast<const void* const*>(vt)[kVslotCtxListCount])) ? 1 : -1;
        if (checked < 0) g_H->log(g_H, CU_LOG_WARN, "ghost: viewer context list at +0x%zX looks wrong; assuming one part", kOffViewerCtxList);
    }
    return checked > 0 ? vcall<int32_t>(list, kVslotCtxListCount) : 1;
}

// Pixel rectangle of every ghost note at the viewer's current zoom / scroll (view coordinates, as invalidRect).
bool ghostRects(void* viewer, const std::vector<GhostNoteModel>& notes, std::vector<PxRect>& out)
{
    out.clear();
    void* scale = vcall<void*>(viewer, kVslotViewerTimeScale);
    if (!scale) return false;
    int32_t rowH = keyRowHeight(viewerVZoom(viewer));
    out.reserve(notes.size());
    for (const auto& n : notes) {
        TimePos a(n.projStart);
        TimePos b(n.projEnd);
        int32_t l = 0, r = 0;
        g_timeToPixel(scale, a.buf, &l);
        g_timeToPixel(scale, b.buf, &r);
        int32_t bottom = vcall<int32_t>(viewer, kVslotViewerPitchBottomY, n.displayPitch);
        out.push_back(ghostRect(l, r, bottom, rowH));
    }
    return !out.empty();
}

void ghostInvalidate(void* viewer, const std::vector<GhostNoteModel>& notes)
{
    std::vector<PxRect> rc;
    if (!viewer || !ghostRects(viewer, notes, rc)) return;
    PxRect u = rc[0];
    for (size_t i = 1; i < rc.size(); ++i) u = unionRect(u, rc[i]);
    u = inflateRect(u, kGhostInvalidatePad);
    int32_t r[4] = { u.l, u.t, u.r, u.b };
    vcall<void>(viewer, kVslotViewerInvalidRect, static_cast<const int32_t*>(r));
}

// Drops the ghost without touching the viewer (viewer is being destroyed, or the mod shuts down).
void ghostForget()
{
    g_ghost.visible = false;
    g_ghost.viewer  = nullptr;
    g_ghost.key     = GhostKey{};
    g_ghost.notes.clear();
}

void ghostHide(const char* why)
{
    if (!g_ghost.visible) return;
    void* viewer = g_ghost.viewer;
    std::vector<GhostNoteModel> old;
    old.swap(g_ghost.notes);
    ghostForget(); // state first: the repaint requested below must see no ghost
    if (viewer) ghostInvalidate(viewer, old);
    g_H->log(g_H, CU_LOG_INFO, "ghost hidden: %s", why);
}

// --- scratch note and Cubase probes (each Cubase call that could fault on a detached note is wrapped in SEH) ---
struct NoteProbe {
    void*    viewer   = nullptr;
    void*    ctx      = nullptr;
    int32_t  pitch    = 60;
    int32_t  velocity = 100;
    double   start    = 0.0;  // part units
    double   length   = 1.0;
    uint16_t color[4] = { 0, 0, 0, 0 };
    int32_t  rect[4]  = { 0, 0, 0, 0 };
};

bool createScratchNoteImpl(void* mem)
{
    g_noteCtor(mem, 60, 100); // same arguments pattern as MidiNoteInsertionManipulator::insertNote
    return isTypeOf(mem, "MMidiNote") && noteGetPitch(mem) == 60;
}

bool createScratchNoteSeh(void* mem)
{
    __try {
        return createScratchNoteImpl(mem);
    } __except (g_lastSehCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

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
        g_H->log(g_H, CU_LOG_ERROR, "ghost off: scratch note allocation failed");
        return false;
    }
    std::memset(mem, 0, kScratchNoteBytes);
    if (!createScratchNoteSeh(mem)) {
        g_scratchFailed = true;
        g_H->log(g_H, CU_LOG_ERROR, "ghost off: scratch MMidiNote construction failed (exception 0x%08lX)",
                 static_cast<unsigned long>(g_lastSehCode));
        return false;
    }
    g_scratchNote = mem;
    g_H->log(g_H, CU_LOG_INFO, "ghost: scratch MMidiNote ready (%p, pitch=%d velocity=%d)",
             mem, noteGetPitch(mem), noteGetVelocity(mem));
    return true;
}

void prepareScratchNote(const NoteProbe& p)
{
    noteSetPitch(g_scratchNote, p.pitch);
    noteSetVelocity(g_scratchNote, p.velocity);
    noteSetStart(g_scratchNote, p.start);
    noteSetLength(g_scratchNote, p.length);
}

// Start-up proof (no viewer needed): the scratch note builds, and the setters the ghost relies on round-trip.
struct ScratchReadback {
    int32_t pitch = -1;
    int32_t velocity = -1;
    double  start = 0.0;
    double  length = 0.0;
};

bool scratchReadbackImpl(ScratchReadback& r)
{
    NoteProbe p;
    p.pitch    = 72;
    p.velocity = 33;
    p.start    = 123.5;
    p.length   = 7.25;
    prepareScratchNote(p);
    r.pitch    = noteGetPitch(g_scratchNote);
    r.velocity = noteGetVelocity(g_scratchNote);
    r.start    = noteGetStart(g_scratchNote);
    r.length   = noteGetLength(g_scratchNote);
    return true;
}

bool scratchReadbackSeh(ScratchReadback& r)
{
    __try {
        return scratchReadbackImpl(r);
    } __except (g_lastSehCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Start-up proof for the velocity hook: the toolbar Insert Velocity box exists and is the Binding::IntValue it must be.
void logToolbarVelocityBox()
{
    void* setup = g_midiSetupPtr ? *g_midiSetupPtr : nullptr;
    void* box = setup ? *reinterpret_cast<void* const*>(static_cast<const char*>(setup) + kOffSetupInsertVelocity) : nullptr;
    int32_t v = box ? *reinterpret_cast<const int32_t*>(static_cast<const char*>(box) + kOffIntValueValue) : -1;
    g_lastToolbarVel = v;
    g_toolbarVelBox.store(box, std::memory_order_release);
    g_H->log(g_H, CU_LOG_INFO, "toolbar Insert Velocity box: IntValue %p (%s), value %d, latest-wins starts on the toolbar",
             box, box && isTypeOf(box, "Binding::IntValue") ? "Binding::IntValue" : "UNEXPECTED class", v);
}

void ghostSelfCheck()
{
    if (!ensureScratchNote()) {
        g_ghostBroken = true;
        return;
    }
    ScratchReadback r;
    if (!scratchReadbackSeh(r)) {
        g_ghostBroken = true;
        g_H->log(g_H, CU_LOG_ERROR, "ghost off: scratch note setters raised exception 0x%08lX",
                 static_cast<unsigned long>(g_lastSehCode));
        return;
    }
    bool ok = r.pitch == 72 && r.velocity == 33 && std::fabs(r.start - 123.5) < 1e-9 && std::fabs(r.length - 7.25) < 1e-9;
    g_H->log(g_H, ok ? CU_LOG_INFO : CU_LOG_WARN,
             "ghost self-check: scratch note pitch=%d velocity=%d start=%.2f length=%.2f (set 72 33 123.50 7.25) %s; transpose display flag=%d",
             r.pitch, r.velocity, r.start, r.length, ok ? "round-trips" : "DOES NOT round-trip",
             g_transposeFlagPtr ? static_cast<int>(*g_transposeFlagPtr & 1u) : -1);
    if (r.pitch != 72) g_ghostBroken = true;
}

// Cubase's own colour for this note in the viewer's current Event Color mode (copied at once: the
// returned UColor is a shared static that the next call overwrites).
bool noteColorImpl(NoteProbe& p)
{
    prepareScratchNote(p);
    const void* uc = g_getEventColor(p.viewer, g_scratchNote, p.ctx);
    if (!uc) return false;
    std::memcpy(p.color, static_cast<const char*>(uc) + kOffUColorValue, sizeof p.color);
    return true;
}

bool noteColorSeh(NoteProbe& p)
{
    __try {
        return noteColorImpl(p);
    } __except (g_lastSehCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Diagnostic only: the rectangle Cubase itself would give the note (PKeyEditViewer::getEventRect).
bool cubaseRectImpl(NoteProbe& p)
{
    prepareScratchNote(p);
    return vcall<uint8_t>(p.viewer, kVslotViewerGetEventRect, g_scratchNote, p.ctx, static_cast<int32_t*>(p.rect)) != 0;
}

bool cubaseRectSeh(NoteProbe& p)
{
    __try {
        return cubaseRectImpl(p);
    } __except (g_lastSehCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// A ghost removed from inside the paint hook cannot ask the view to repaint there (invalidRect from paint is
// unsafe): the state goes at once and the repaint request is posted to run after the paint.
struct DeferredInvalidate {
    void*                       viewer = nullptr;
    std::vector<GhostNoteModel> notes;
};
DeferredInvalidate g_deferredInv;

void __cdecl runDeferredInvalidate(void*)
{
    void* viewer = g_deferredInv.viewer;
    std::vector<GhostNoteModel> notes;
    notes.swap(g_deferredInv.notes);
    g_deferredInv.viewer = nullptr;
    if (viewer && g_active.load(std::memory_order_acquire) && onUiThread()) ghostInvalidate(viewer, notes);
}

void ghostDropFromPaint(const char* why)
{
    if (!g_ghost.visible) return;
    g_deferredInv.viewer = g_ghost.viewer;
    g_deferredInv.notes.swap(g_ghost.notes);
    ghostForget();
    g_H->log(g_H, CU_LOG_INFO, "ghost hidden: %s", why);
    if (g_H->postToUi) g_H->postToUi(g_H, &runDeferredInvalidate, nullptr);
}

void ghostBreak(const char* what, bool fromPaint = false)
{
    g_ghostBroken = true;
    g_H->log(g_H, CU_LOG_ERROR, "ghost off for this session: exception 0x%08lX in %s",
             static_cast<unsigned long>(g_lastSehCode), what);
    if (fromPaint) ghostDropFromPaint("exception in a Cubase call");
    else           ghostHide("exception in a Cubase call");
}

// Cubase's own insert length for a click at `partStart` (part-relative, in `ctx` units), in `ctx` units. getInsertLength
// reads the viewer's ACTIVE part, which is not the hovered one when several parts show: it is asked with the active part's
// start and the length is carried over through project time (parts with another time base: no answer). False = no
// active part (the stock code would dereference it) or no usable length.
bool stockInsertLength(void* viewer, void* ctx, double partStart, int32_t pitch, double& outLen)
{
    void* active = g_getActiveCtx(static_cast<char*>(viewer) + kOffViewerEditCtxHolder);
    if (!active || !ctx) return false;
    double aStart = partStart;
    if (active != ctx) {
        if (ctxIsLinear(active) != ctxIsLinear(ctx)) return false;
        aStart = g_projectToPart(active, g_partToProject(ctx, partStart));
        if (!std::isfinite(aStart)) return false;
    }
    double stock = vcall<double>(viewer, kVslotViewerGetInsLen, aStart, 0.0, pitch);
    if (!(std::isfinite(stock) && stock > 0.0)) stock = ctxIsLinear(active) ? kMinLinearPartSeconds : kMinStampNoteTicks;
    if (active == ctx) { outLen = stock; return true; }
    double here = g_projectToPart(ctx, g_partToProject(active, aStart + stock)) - partStart;
    if (!(std::isfinite(here) && here > 0.0)) return false;
    outLen = here;
    return true;
}

// Builds the ghost notes for a Draw click at (snapped, displayedPitch). False when nothing would be
// inserted (out of range, hidden by a folded keyboard, no usable length). lockedStoredPitch != kNoAnchorPitch
// (pitch lock) puts the anchor on that stored pitch instead of the pointer's row.
bool buildGhostModel(void* viewer, void* ctx, const TemplateState& tpl, double snapped, int32_t displayedPitch,
                     int32_t lockedStoredPitch, bool useTemplateVelocity, int32_t toolbarVelocity,
                     std::vector<GhostNoteModel>& out, int32_t& storedAnchorPitch)
{
    out.clear();
    bool transposed = transposeDisplayActive(viewer);
    int32_t anchorOffset = 0;
    if (transposed) {
        TimePos tp(snapped);
        anchorOffset = vcall<int32_t>(viewer, kVslotViewerTransposeOffset, static_cast<const void*>(tp.buf), ctx);
    }
    storedAnchorPitch = lockedStoredPitch != kNoAnchorPitch ? lockedStoredPitch : displayedPitch - anchorOffset;

    GhostPlan plan = buildGhostPlan(tpl, storedAnchorPitch, useTemplateVelocity, toolbarVelocity);
    if (plan.notes.empty()) return false;

    double anchorPartStart = g_projectToPart(ctx, snapped);
    if (!std::isfinite(anchorPartStart)) return false;

    bool folded = viewerKeyboardFolded(viewer);
    int32_t rowH = keyRowHeight(viewerVZoom(viewer));
    out.reserve(plan.notes.size());

    for (const auto& n : plan.notes) {
        double pStart = anchorPartStart, pLen = 0.0;
        if (n.lengthTicks <= 0.0) {
            // No template (or another Length Quantize value): the stock length from the viewer (scope inactive -> stock path).
            if (!stockInsertLength(viewer, ctx, anchorPartStart, n.pitch, pLen)) return false;
        } else if (!ticksOffsetToPartSpan(ctx, anchorPartStart, n.dtTicks, n.lengthTicks, pStart, pLen)) {
            continue;
        }

        GhostNoteModel m;
        m.projStart = g_partToProject(ctx, pStart);
        m.projEnd   = g_partToProject(ctx, pStart + pLen);
        if (!std::isfinite(m.projStart) || !std::isfinite(m.projEnd)) continue;

        int32_t offset = 0;
        if (transposed) {
            TimePos tp(m.projStart);
            offset = vcall<int32_t>(viewer, kVslotViewerTransposeOffset, static_cast<const void*>(tp.buf), ctx);
        }
        m.displayPitch = n.pitch + offset;
        if (m.displayPitch < kMinPitch || m.displayPitch > kMaxPitch) continue;
        if (folded) {
            // A pitch the folded keyboard hides is drawn in the bottom row by Cubase: not shown.
            int32_t bottom = vcall<int32_t>(viewer, kVslotViewerPitchBottomY, m.displayPitch);
            int32_t back = vcall<int32_t>(viewer, kVslotViewerYToPitchRaw, bottom - rowH / 2);
            if (back != m.displayPitch) continue;
        }

        NoteProbe probe;
        probe.viewer   = viewer;
        probe.ctx      = ctx;
        probe.pitch    = n.pitch;
        probe.velocity = n.velocity;
        probe.start    = pStart;
        probe.length   = pLen;
        if (!noteColorSeh(probe)) {
            ghostBreak("PMidiViewer::getEventColor");
            out.clear();
            return false;
        }
        std::memcpy(m.body, probe.color, sizeof m.body);
        out.push_back(m);
    }
    return !out.empty();
}

// Hover handler: runs after Cubase's own onMouseMove of a PMidiViewer (every mouse move; cheap exits first).
void ghostOnMove(void* viewer, const int32_t* pt)
{
    if (g_ghostBroken || !viewer || !pt || !onUiThread()) return;

    if (!isTypeOf(viewer, "PKeyEditViewer")) return;  // Drum / List editors share the slot
    g_hoverViewer = viewer;
    g_hoverPt[0]  = pt[0];
    g_hoverPt[1]  = pt[1];
    GetCursorPos(&g_hoverScreen);
    // Settings are read whatever Length Quantize is selected (liveSettings: a file read at most every 250 ms).
    const bool cuantifyOn = viewerSnapIsCuantify(viewer);
    const int32_t snapIdx = viewerSnapIndex(viewer);
    if (!liveSettings().ghost) { ghostHide("setting off"); return; }
    if (!ghostAllowedForSnap(true, liveSettings().ghostOtherValues, cuantifyOn)) { ghostHide("Length Quantize is not Cuantify"); return; }
    if (g_inMouseDown > 0) return;                    // Cubase's onMouseDown is on the stack
    if (anyMouseButtonDown()) { ghostHide("mouse button down"); return; }

    void* sna = *reinterpret_cast<void* const*>(static_cast<const char*>(viewer) + kOffViewerSnaLayer);
    if (sna && vcall<uint8_t>(sna, kVslotSnaIsActive) != 0) { ghostHide("Note Expression layer active"); return; }
    if (!viewerToolInserts(viewer, altKeyDown())) { ghostHide("a click would not insert (tool / Alt)"); return; }

    // A click on an existing note edits that note instead of inserting.
    void* hitEvent = nullptr;
    void* hitCtx   = nullptr;
    if (vcall<uint8_t>(viewer, kVslotViewerHitTestEvent, pt, &hitEvent, &hitCtx) != 0) { ghostHide("pointer is over a note"); return; }

    if (!ensureScratchNote()) { ghostHide("scratch note unavailable"); return; }
    void* scale = vcall<void*>(viewer, kVslotViewerTimeScale);
    if (!scale) { ghostHide("no time scale"); return; }

    TimePos raw;
    if (!g_pixelToTime(scale, pt[0], raw.buf)) { ghostHide("no time at pointer"); return; }
    double rawTime = raw.value();
    if (!(rawTime > 0.0)) { ghostHide("before project start"); return; }

    // The part under the pointer receives the note (MEventViewer::onMouseDown re-targets it when several parts show).
    void* ctx = g_getActiveCtx(static_cast<char*>(viewer) + kOffViewerEditCtxHolder);
    if (viewerContextCount(viewer) > 1) {
        int32_t rowPitch = vcall<int32_t>(viewer, kVslotViewerYToPitchRaw, pt[1]);
        void* target = vcall<void*>(viewer, kVslotViewerCtxAtPoint, static_cast<void*>(nullptr), rawTime, rowPitch,
                                    static_cast<uint8_t>(1));
        if (target) ctx = target;
    }
    if (!ctx) { ghostHide("no edit context"); return; }

    double snapped = vcall<double>(viewer, kVslotViewerSnapPos, rawTime, static_cast<int32_t>(pt[1]), viewer,
                                   static_cast<uint32_t>(1));
    if (!(snapped > 0.0)) { ghostHide("before project start"); return; }
    int32_t displayed = vcall<int32_t>(viewer, kVslotViewerYToPitchSnap, static_cast<int32_t>(pt[1]), snapped);

    // Another Length Quantize value: one stock note (Cubase's own insert length at this position for that value, the
    // toolbar Insert Velocity). No template, no group, no pitch lock: those stay Cuantify-only.
    const TemplateState noTemplate;
    const TemplateState& tpl = cuantifyOn ? g_template : noTemplate;
    bool useTplVel = cuantifyOn && templateVelocityWins();
    int32_t toolbarVel = g_origGetInsVel ? g_origGetInsVel(viewer, displayed) : 100;

    // The pitch lock keeps the template anchor's pitch: the ghost sits on that row while the lock is on (pitchLockActive
    // re-reads the anchor on every call: a keyboard pitch edit moves the notes without a mouse move).
    bool lockOn = cuantifyOn && pitchLockActive(viewer);
    int32_t lockedPitch = lockedAnchorPitch(tpl, lockOn);

    // A stock ghost's length changes with the Quantize grid even within one cell: it is part of the key.
    double stockLen = 0.0;
    if (!tpl.hasValue() && !stockInsertLength(viewer, ctx, g_projectToPart(ctx, snapped), displayed, stockLen)) {
        ghostHide("no stock insert length (no active part, or another time base)");
        return;
    }

    GhostKey key;
    key.snapped   = snapped;
    key.pitch     = lockedPitch != kNoAnchorPitch ? lockedPitch : displayed;
    key.tplSeq    = cuantifyOn ? g_templateSeq : 0;
    key.snapIdx   = snapIdx;
    key.velBits   = (useTplVel ? 0x10000 : 0) | clampVelocity(toolbarVel);
    key.ctxKey    = reinterpret_cast<uintptr_t>(ctx);
    key.pitchLock = lockedPitch != kNoAnchorPitch;
    key.stockLen  = stockLen;
    if (g_ghost.visible && g_ghost.viewer == viewer && g_ghost.key == key) return; // nothing changed

    std::vector<GhostNoteModel> model;
    int32_t storedAnchor = displayed;
    if (!buildGhostModel(viewer, ctx, tpl, snapped, displayed, lockedPitch, useTplVel, toolbarVel, model, storedAnchor)) {
        ghostHide(g_ghostBroken ? "exception in a Cubase call" : "nothing would be inserted here");
        return;
    }

    bool wasVisible = g_ghost.visible;
    if (wasVisible && g_ghost.viewer != viewer) {
        ghostHide("pointer moved to another editor");
        wasVisible = false;
    }
    std::vector<GhostNoteModel> old;
    old.swap(g_ghost.notes);
    g_ghost.viewer  = viewer;
    g_ghost.key     = key;
    g_ghost.notes   = std::move(model);
    g_ghost.visible = true;
    if (!old.empty()) ghostInvalidate(viewer, old);
    ghostInvalidate(viewer, g_ghost.notes);

    if (!wasVisible) {
        g_H->log(g_H, CU_LOG_INFO,
                 "ghost shown: %zu note(s) at project time %.3f, row %d (stored pitch %d%s), %s, velocity from %s (toolbar %d), %zu part(s), Length Quantize %d%s",
                 g_ghost.notes.size(), snapped, displayed, storedAnchor, key.pitchLock ? ", pitch lock" : "",
                 tpl.isGroup() ? "group template" : (tpl.hasValue() ? "single template" : "no template (stock length)"),
                 useTplVel ? "template" : "toolbar", clampVelocity(toolbarVel),
                 static_cast<size_t>(viewerContextCount(viewer)), snapIdx, cuantifyOn ? " (Cuantify)" : " (stock ghost)");
    }

    int& diagLeft = cuantifyOn ? g_ghostDiagLeft : g_ghostDiagLeftStock;
    if (diagLeft > 0 && !wasVisible) {
        // Cross-check our rectangle of the anchor against Cubase's own getEventRect for the same note.
        --diagLeft;
        std::vector<PxRect> mine;
        NoteProbe probe;
        probe.viewer   = viewer;
        probe.ctx      = ctx;
        probe.pitch    = storedAnchor;
        probe.velocity = clampVelocity(toolbarVel);
        double anchorPart = g_projectToPart(ctx, snapped);
        probe.start    = anchorPart;
        probe.length   = std::max(0.0, g_projectToPart(ctx, g_ghost.notes[0].projEnd) - anchorPart);
        if (ghostRects(viewer, g_ghost.notes, mine) && cubaseRectSeh(probe)) {
            bool match = mine[0].l == probe.rect[0] && mine[0].t == probe.rect[1] &&
                         mine[0].r == probe.rect[2] && mine[0].b == probe.rect[3];
            g_H->log(g_H, match ? CU_LOG_INFO : CU_LOG_WARN,
                     "ghost geometry check: ours=[%d,%d,%d,%d] cubase=[%d,%d,%d,%d] %s",
                     mine[0].l, mine[0].t, mine[0].r, mine[0].b,
                     probe.rect[0], probe.rect[1], probe.rect[2], probe.rect[3], match ? "match" : "MISMATCH (anchor row/width differ)");
        } else {
            g_H->log(g_H, CU_LOG_WARN, "ghost geometry check skipped (getEventRect on the scratch note failed, 0x%08lX)",
                     static_cast<unsigned long>(g_lastSehCode));
        }
    }
}

// Paint: after Cubase drew the real notes, before the playhead and part borders (drawForeground).
void paintGhostImpl(void* viewer, void* port, const int32_t* dirty)
{
    std::vector<PxRect> rc;
    if (!ghostRects(viewer, g_ghost.notes, rc)) return;
    PxRect dirtyR{ dirty[0], dirty[1], dirty[2], dirty[3] };

    // PortDevice -> PhysicalDevice (virtual base) that owns setFillBrush / setPen, as KeyAndDrumViewerEventImage does.
    uint8_t* phys = *reinterpret_cast<uint8_t* const*>(static_cast<uint8_t*>(port) + kOffPortDevPhysical);
    if (!phys) return;
    int32_t vbOff = *reinterpret_cast<const int32_t*>(*reinterpret_cast<uint8_t* const*>(phys + 8) + 8);
    void* dev     = phys + 8 + vbOff;
    void* drawSub = static_cast<uint8_t*>(port) + kOffPortDevDraw;

    void* image = *reinterpret_cast<void* const*>(static_cast<const char*>(viewer) + kOffViewerEventImage);
    if (!image || *reinterpret_cast<const uint32_t*>(static_cast<const char*>(image) + kOffEventImageStyle) >= 2) {
        return; // not rectangular notes: Cubase paints those through a shape path; no home-made look
    }

    for (size_t i = 0; i < rc.size() && i < g_ghost.notes.size(); ++i) {
        if (!rectsIntersect(rc[i], dirtyR, kGhostDirtyPad)) continue;
        int32_t rect[4] = { rc[i].l, rc[i].t, rc[i].r, rc[i].b };
        const GhostNoteModel& m = g_ghost.notes[i];

        uint16_t fill[4] = { m.body[0], m.body[1], m.body[2], kGhostFillAlpha16 };
        alignas(16) unsigned char brush[0x20] = {};
        g_brushCtor(brush, fill, 0);
        vcall<void>(dev, kVslotDevSetFillBrush, static_cast<const void*>(brush));
        g_fillRect(drawSub, rect);

        // Border exactly as KeyAndDrumViewerEventImage::drawBorder (0x212D860, rectangular style): clip to the
        // note, widen the frame by 5 px each side when the note is under 3 px wide, 1 px pen, frame, restore clip.
        {
            int32_t savedClip[4] = { 0, 0, 0, 0 };
            g_getClipRect(drawSub, savedClip);
            g_setClipRect(drawSub, rect);
            int32_t frame[4] = { rect[0], rect[1], rect[2], rect[3] };
            if (frame[2] - frame[0] < 3) {
                frame[0] -= kThinNoteBorderPad;
                frame[2] += kThinNoteBorderPad;
            }
            uint16_t border[4] = { 0, 0, 0, kGhostBorderAlpha16 }; // unselected active note border: palette colour 0 = black
            alignas(16) unsigned char pen[0x40] = {};
            g_penCtor(pen, border, 1, 0);
            vcall<void>(dev, kVslotDevSetPen, static_cast<const void*>(pen));
            g_frameRect(drawSub, frame);
            g_setClipRect(drawSub, savedClip);
        }
    }
}

bool paintGhostSeh(void* viewer, void* port, const int32_t* dirty)
{
    __try {
        paintGhostImpl(viewer, port, dirty);
        return true;
    } __except (g_lastSehCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------------------
// Detours
// ---------------------------------------------------------------------------

// 1. PLengthSnapValue::toString (0x2281E10)
void __fastcall hkToString(void* self, void* fstrOut)
{
    if (g_active.load(std::memory_order_acquire) && self && fstrOut && self == globalLengthSnap()) {
        int32_t val = *reinterpret_cast<const int32_t*>(static_cast<const char*>(self) + kOffSnapValValue);
        if (val == kCuantifySnapIndex) {
            uint32_t flags = *reinterpret_cast<const uint32_t*>(static_cast<const char*>(self) + kOffSnapValFlags);
            bool isMenuEnum = (flags & 0x800u) != 0;
            std::u16string label = formatLengthSnapLabelU16(isMenuEnum, refreshAndGetZhUi());
            g_fstringAssign(fstrOut, label.c_str(), -1, 1);
            return;
        }
    }
    g_origToString(self, fstrOut);
}

// 2. PLengthSnapValue::setInt (0x22810B0)
void __fastcall hkSetInt(void* self, int32_t value)
{
    g_origSetInt(self, value);
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || !self) return;
    if (self != globalLengthSnap()) return;

    // A new Length Quantize value changes what a click inserts: the next hover move rebuilds the ghost.
    if (g_ghost.visible) {
        uint32_t gflags = *reinterpret_cast<const uint32_t*>(static_cast<const char*>(self) + kOffSnapValFlags);
        if ((gflags & 0x800u) == 0) ghostHide("Length Quantize changed");
    }

    ++g_setIntSeq;
    if (g_inPersistenceRead > 0 || g_inInternalSetInt > 0) return;

    uint32_t flags = *reinterpret_cast<const uint32_t*>(static_cast<const char*>(self) + kOffSnapValFlags);
    if ((flags & 0x800u) != 0) return; // menu enumeration temp swap

    int32_t curVal = *reinterpret_cast<const int32_t*>(static_cast<const char*>(self) + kOffSnapValValue);
    bool isSelected = (curVal == kCuantifySnapIndex);
    if (isSelected != g_settings.selected) {
        persistSelectedSetting(isSelected);
        g_H->log(g_H, CU_LOG_INFO, "Length Quantize %s (value=%d)", isSelected ? "-> Cuantify" : "left Cuantify", curVal);
    }
}

// 3. PLengthSnapValue::fromString (0x227C3F0, IValue* at PLengthSnapValue + 0x10) — L1
// "Set Insert Length ..." key commands while Cuantify is selected behave as if Quantize Link (0) was selected.
void __fastcall hkFromString(void* ifaceSelf, const void* strArg)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || !ifaceSelf) {
        g_origFromString(ifaceSelf, strArg);
        return;
    }
    void* owner = static_cast<char*>(ifaceSelf) - kOffSnapValIValueSubobj;
    if (owner != globalLengthSnap()) {
        g_origFromString(ifaceSelf, strArg);
        return;
    }

    int32_t* valPtr = reinterpret_cast<int32_t*>(static_cast<char*>(owner) + kOffSnapValValue);
    if (*valPtr != kCuantifySnapIndex) {
        g_origFromString(ifaceSelf, strArg);
        return;
    }

    uint64_t seqBefore = g_setIntSeq;
    *valPtr = kQuantizeLinkIndex;
    g_origFromString(ifaceSelf, strArg);

    // If fromString left value untouched without calling setInt, restore index 25.
    if (*valPtr == kQuantizeLinkIndex && g_setIntSeq == seqBefore) {
        *valPtr = kCuantifySnapIndex;
    }
}

// 4. PMidiViewer::getInsertLength (0x21DB1C0, vslot 270, 4 args) — H5 & L2
double __fastcall hkGetInsertLength(void* viewer, double partStart, double draggedLen, int32_t pitch)
{
    if (!g_active.load(std::memory_order_acquire) || !viewer) {
        return g_origGetInsLen(viewer, partStart, draggedLen, pitch);
    }
    void* snap = viewerLengthSnapObj(viewer);
    if (!snap) {
        return g_origGetInsLen(viewer, partStart, draggedLen, pitch);
    }

    int16_t idx = *reinterpret_cast<const int16_t*>(static_cast<const char*>(snap) + kOffLengthSnapIdx);
    if (idx != kCuantifySnapIndex) {
        return g_origGetInsLen(viewer, partStart, draggedLen, pitch);
    }

    void* ctx = g_getActiveCtx(static_cast<char*>(viewer) + kOffViewerEditCtxHolder);

    // Apply Cuantify template ONLY inside active note-insert gestures, before drag unlock,
    // on initial click (draggedLen <= 0.0), when a template exists.
    // CC-lane curves, Note-Expression curves, List drags, and post-threshold drags fall
    // through to stock Quantize Link (index 0) and can never hang.
    if (g_scope.active && !g_scope.latch.unlocked && draggedLen <= 0.0 && g_template.hasValue()) {
        double outLen = 0.0;
        if (ticksToPartLength(ctx, partStart, g_template.anchorLengthTicks, outLen) && outLen > 0.0) {
            return outLen;
        }
    }

    // Lock-free per-viewer pointer swap to stack-local stock PMidiLengthSnap (value = 0).
    ScopedViewerSnapSwap swapGuard(viewer, snap);
    double stock = g_origGetInsLen(viewer, partStart, draggedLen, pitch);
    double minFallback = ctxIsLinear(ctx) ? kMinLinearPartSeconds : kMinStampNoteTicks;
    return (std::isfinite(stock) && stock > 0.0) ? stock : minFallback;
}

// 5. PMidiLengthSnap::resolve (0x2281730) — lock-free safety guard for all non-viewer consumers (H5)
double __fastcall hkResolve(void* snap, double start, void* tempoMap, double draggedLen, void** ioQuant)
{
    if (g_active.load(std::memory_order_acquire) && snap) {
        int16_t idx = *reinterpret_cast<const int16_t*>(static_cast<const char*>(snap) + kOffLengthSnapIdx);
        if (idx == kCuantifySnapIndex) {
            // Stack-local 24-byte stock copy (value = 0 / Quantize Link): zero locks, zero mutation.
            // Honours *ioQuant release semantics automatically via g_origResolve.
            LocalStockLengthSnap localStock{
                *reinterpret_cast<void* const*>(snap),
                1, 0,
                static_cast<int16_t>(kQuantizeLinkIndex),
                0, 0
            };
            return g_origResolve(&localStock, start, tempoMap, draggedLen, ioQuant);
        }
    }
    return g_origResolve(snap, start, tempoMap, draggedLen, ioQuant);
}

// 6. PMidiViewer::getInsertVelocity (0x21D3CA0, 2 args, 22 bytes — 5-byte MinHook detour only)
int32_t __fastcall hkGetInsertVelocity(void* viewer, int32_t pitch)
{
    if (g_active.load(std::memory_order_acquire) &&
        g_scope.active &&
        g_template.hasValue() &&
        viewerSnapIsCuantify(viewer) &&
        templateVelocityWins()) {
        return clampVelocity(g_template.anchorVelocity);
    }
    return g_origGetInsVel(viewer, pitch);
}

// 7. MidiNoteInsertionManipulator::Adapter::run (0x214BDA0)
uint8_t __fastcall hkAdapterRun(void* adapter)
{
    if (!g_active.load(std::memory_order_acquire) || !adapter) {
        return g_origAdapterRun(adapter);
    }

    void* state         = *reinterpret_cast<void* const*>(static_cast<const char*>(adapter) + kOffAdapterState);
    void* viewerAdapter = state ? *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateViewerAdapter) : nullptr;
    void* viewer        = viewerAdapter ? *reinterpret_cast<void* const*>(static_cast<const char*>(viewerAdapter) + kOffViewerAdapterViewer) : nullptr;

    bool isKeyEditor = viewer && isTypeOf(viewer, "PKeyEditViewer");
    bool active = isKeyEditor && viewerSnapIsCuantify(viewer);

    // A double-click insert (Object Selection tool, no Alt: 0x23F1BB0 reaches this same insert gesture through its
    // 0xA0 branch) follows Cuantify only when the setting says so; off = fully stock (length, velocity, no stamp, no
    // pitch lock, no chord audition).
    if (active && state && !liveSettings().doubleClickFollows) {
        void* tool = vcall<void*>(viewer, kVslotViewerGetTool);
        // The Alt counter (set once at mouse-down) tells Select + Alt (1) from a double-click (0); the modifier mask is
        // read again after the double-click wait and could have changed in between.
        int32_t altCounter = *reinterpret_cast<const int32_t*>(static_cast<const char*>(state) + kOffStateAltCounter);
        if (!insertGestureFollowsCuantify(false, tool && isTypeOf(tool, "GSelectTool"), altCounter)) {
            active = false;
            g_H->log(g_H, CU_LOG_INFO, "double-click insert: stock (setting off), alt counter %d", altCounter);
        }
    }

    ScopedInsert scope(active, /*allowGroupStamp=*/active, /*isChord=*/false, state, viewer);
    uint8_t committed = g_origAdapterRun(adapter);

    if (committed && isKeyEditor && state) {
        if (g_scope.groupStamped) {
            // Re-arm persistent set-equality filter for surviving in-part stamped notes across
            // deferred MSelection::ChangeEvents from PKeyEditViewer + paired controller views (H2, NEW-L1).
            std::vector<uint64_t> stampedIds;
            stampedIds.reserve(1 + g_scope.extraNotes.size());
            if (g_scope.anchorNote) {
                stampedIds.push_back(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(g_scope.anchorNote)));
            }
            for (const auto& en : g_scope.extraNotes) {
                if (en.inPart && en.note) {
                    stampedIds.push_back(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(en.note)));
                }
            }
            g_selSuppressor.arm(stampedIds);
            g_lastCapturedIds.clear();
            g_lastGroupSnapshot.clear();
            releaseDroppedExtraNotes();
            // The stamped anchor (its final pitch, after an Alt drag) is the note last touched: the pitch lock follows it
            // (the set is the stamped notes that stayed in the part, fewer than the template when some were dropped).
            void* anchor = *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateAnchorNote);
            if (anchor) {
                TemplateState next = g_template;
                if (setAnchorNote(next, noteGetPitch(anchor), static_cast<uint64_t>(reinterpret_cast<uintptr_t>(anchor)),
                                  stampedIds.size())) {
                    publishTemplateState(next);
                }
            }
        } else {
            // Single-note insert (or Cuantify before first note touched, or stock mode):
            // capture the final drawn note's length & velocity as the single-note template.
            void* note = *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateAnchorNote);
            void* ctx  = *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateEditCtx);
            captureSingleNoteWithCtx(note, ctx, /*recordAsCapturedId=*/true);
        }
    }
    return committed;
}

// Helpers to drop and restore out-of-range extra notes cleanly during Alt-pitch drag (NEW-L1).
void eraseStateInsertedNote(void* state, void* note)
{
    if (!state || !note) return;
    void** begin = *reinterpret_cast<void***>(static_cast<char*>(state) + kOffStateInsertedBegin);
    void**& end  = *reinterpret_cast<void***>(static_cast<char*>(state) + kOffStateInsertedEnd);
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
    void** begin = *reinterpret_cast<void***>(static_cast<char*>(state) + kOffStateInsertedBegin);
    void**& end  = *reinterpret_cast<void***>(static_cast<char*>(state) + kOffStateInsertedEnd);
    void** cap   = *reinterpret_cast<void***>(static_cast<char*>(state) + kOffStateInsertedCap);
    if (!begin || !end || end >= cap) return;
    for (void** p = begin; p < end; ++p) {
        if (*p == note) return;
    }
    *end = note;
    ++end;
}

bool dropStampedExtraNote(void* state, void* sel, StampedExtraLive& en)
{
    if (!en.inPart || !en.note || !en.insertCmd || !state) return false;
    void* macroCmd = *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateMacroCmd);
    if (!macroCmd) return false;
    void* macroList = static_cast<char*>(macroCmd) + kOffMacroCmdList;

    if (sel && vcall<int32_t>(sel, kVslotSelMode) == 1) {
        vcall<uint8_t>(sel, kVslotSelRemove, en.note);
    }
    eraseStateInsertedNote(state, en.note);

    // Hold a reference across CmDLinkedList::removePointer (which releases the list's reference).
    vcall<uint32_t>(en.insertCmd, kVslotAddRef);
    uint8_t removed = vcall<uint8_t>(macroList, kVslotSelRemove, en.insertCmd);
    if (!removed) {
        // Not in macroList — balance our addRef and abort drop cleanly.
        vcall<uint32_t>(en.insertCmd, kVslotRelease);
        pushStateInsertedNote(state, en.note);
        if (sel && vcall<int32_t>(sel, kVslotSelMode) == 1) {
            vcall<uint8_t>(sel, kVslotSelAdd, en.note);
        }
        return false;
    }

    undoMCommand(en.insertCmd);
    en.inPart = false;
    return true;
}

bool restoreStampedExtraNote(void* state, void* ctx, void* sel, StampedExtraLive& en,
                             int32_t targetPitch, int32_t anchorVelAfter)
{
    if (en.inPart || !en.note || !en.insertCmd || !state || !ctx || !g_scope.anchorNote) return false;
    void* macroCmd = *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateMacroCmd);
    if (!macroCmd) return false;
    void* macroList = static_cast<char*>(macroCmd) + kOffMacroCmdList;

    // Synchronize pitch, velocity, start (in case of Shift-move), and length (in case of drag-length).
    noteSetPitch(en.note, targetPitch);
    noteSetVelocity(en.note, computeRelativeVelocity(en.initVel, anchorVelAfter, g_scope.initAnchorVel));

    double anchorPartStart = noteGetStart(g_scope.anchorNote);
    double anchorStartTicks = 0.0, curAnchorLenTicks = 0.0;
    double targetLenTicks = en.initLenTicks;
    if (g_scope.latch.unlocked &&
        partSpanToTicks(ctx, anchorPartStart, noteGetLength(g_scope.anchorNote), anchorStartTicks, curAnchorLenTicks)) {
        double deltaTicks = computeGroupResizeDelta(curAnchorLenTicks, g_scope.initAnchorLenTicks);
        targetLenTicks = applyGroupLengthDelta(en.initLenTicks, deltaTicks);
    }
    double newPartStart = 0.0, newPartLen = 0.0;
    if (ticksOffsetToPartSpan(ctx, anchorPartStart, en.dtTicks, targetLenTicks, newPartStart, newPartLen)) {
        noteSetStart(en.note, newPartStart);
        noteSetLength(en.note, newPartLen);
    }

    if (!doMCommand(en.insertCmd)) return false;

    uint16_t ownMode = *reinterpret_cast<const uint16_t*>(static_cast<const char*>(macroList) + kOffListOwnMode);
    vcall<uint8_t>(macroList, kVslotSelAdd, en.insertCmd);
    if (ownMode == 2) {
        // Mode 2 (kRefCounted) called addRef inside add(); release our temporary detached ref.
        vcall<uint32_t>(en.insertCmd, kVslotRelease);
    }
    // Mode 1 (kOwned, verified on MMacroCommand::ctor @ 0x27164A6): macroList took ownership of our 1 ref.

    pushStateInsertedNote(state, en.note);
    if (sel && vcall<int32_t>(sel, kVslotSelMode) == 1) {
        vcall<uint8_t>(sel, kVslotSelAdd, en.note);
    }
    en.inPart = true;
    return true;
}

// 7b. MidiNoteInsertionManipulator::computePitch (0x214C240): the stored pitch a click puts on the anchor note.
// Callers are onStart (the click) and onMove's Alt branch (pitch drag); only the click is overridden here (hkOnMove
// pins the pitch afterwards when the lock took effect). Everything that follows (note, undo item, audition, crosshair, Info line) reads the note's pitch.
int32_t __fastcall hkComputePitch(void* state, int32_t mouseY, double projTime)
{
    if (g_active.load(std::memory_order_acquire) && g_scope.active && g_scope.inOnStart && state &&
        g_scope.state == state && onUiThread() && pitchLockActive(g_scope.viewer)) {
        // Inside an insert scope the gesture already is a click-insert (any tool, double-click included).
        int32_t locked = lockedAnchorPitch(g_template, true);
        if (locked != kNoAnchorPitch) {
            g_scope.pitchLocked = true; // hkOnMove keeps the pitch pinned for the rest of the gesture
            uint32_t mods = *reinterpret_cast<const uint32_t*>(static_cast<const char*>(state) + kOffStateMods);
            g_H->log(g_H, CU_LOG_INFO, "pitch lock: engaged at the click, pitch %d (click mods 0x%X, live alt %d, alt counter %d)",
                     locked, mods, altKeyDown(),
                     *reinterpret_cast<const int32_t*>(static_cast<const char*>(state) + kOffStateAltCounter));
            return locked;
        }
    }
    return g_origComputePitch(state, mouseY, projTime);
}

// PMidiViewer::chainAudition for the length of one scope: set while held, always put back.
struct ScopedChainAudition {
    uint8_t* flag;
    uint8_t  saved;
    ScopedChainAudition(void* viewer, bool held)
        : flag(reinterpret_cast<uint8_t*>(static_cast<char*>(viewer) + kOffViewerChainAudition)), saved(*flag)
    {
        if (held) *flag = 1;
    }
    ~ScopedChainAudition() { *flag = saved; }
    ScopedChainAudition(const ScopedChainAudition&) = delete;
    ScopedChainAudition& operator=(const ScopedChainAudition&) = delete;
};

// Sounds the stamped notes that start together with the anchor through Cubase's own PMidiViewer::audition, the way
// Ctrl+click on a note sounds a chord. held: they join the viewer's held list (chainAudition byte), which the stock
// end of the gesture (Adapter::run, event 2) stops with the anchor; otherwise one-shot, forced, length-clamped by
// Cubase. audition() does not test Acoustic Feedback itself, the adapter's switch is asked here. Rules: never stop one
// extra with audition(0, note) (a non-zero velocity stops the global anchor note instead); call after the stock code
// that retriggers the anchor (events 7 / 4 / 3 clear the list) and before Adapter::run returns.
void auditionStampedChord(void* viewerAdapter, void* ctx, bool held)
{
    void* viewer = viewerAdapter ? *reinterpret_cast<void* const*>(static_cast<const char*>(viewerAdapter) + kOffViewerAdapterViewer)
                                 : nullptr;
    if (!viewer || !ctx || !g_scope.anchorNote || vcall<uint8_t>(viewerAdapter, kVslotAdapterFeedbackOn) == 0) return;

    ScopedChainAudition chain(viewer, held);
    const int32_t anchorPitch = noteGetPitch(g_scope.anchorNote);
    for (const auto& en : g_scope.extraNotes) {
        if (!en.inPart || !en.note || en.dtTicks > 0.0) continue;
        // A drop that failed (dropStampedExtraNote) leaves the note on the anchor's absolute pitch: not part of the chord.
        int32_t wantPitch = 0;
        if (!resolveRelativePitch(anchorPitch, en.dp, wantPitch) || noteGetPitch(en.note) != wantPitch) continue;
        vcall<void>(viewer, kVslotViewerAudition, static_cast<uint8_t>(1), en.note, ctx, static_cast<uint8_t>(1),
                    static_cast<uint8_t>(held ? 0 : 1));
    }
}

// 8. MidiNoteInsertionManipulator::onStart (0x214C760)
void __fastcall hkOnStart(void* state)
{
    bool inScope = g_active.load(std::memory_order_acquire) && g_scope.active && state && g_scope.state == state;
    if (inScope) {
        int32_t downX = *reinterpret_cast<const int32_t*>(static_cast<const char*>(state) + kOffStateDownX);
        g_scope.latch.reset(downX);
        g_scope.inOnStart = true; // hkComputePitch may lock the anchor pitch now
    }

    g_origOnStart(state);
    if (!inScope) return;
    g_scope.inOnStart = false;

    void* anchorNote    = *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateAnchorNote);
    void* ctx           = *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateEditCtx);
    void* viewerAdapter = *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateViewerAdapter);
    void* macroCmd      = *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateMacroCmd);
    void* macroList     = macroCmd ? (static_cast<char*>(macroCmd) + kOffMacroCmdList) : nullptr;
    if (!anchorNote || !ctx || !viewerAdapter) return;

    double anchorPartStart = noteGetStart(anchorNote);
    double anchorPartLen   = noteGetLength(anchorNote);
    double anchorStartTicks = 0.0, anchorLenTicks = 0.0;
    if (!partSpanToTicks(ctx, anchorPartStart, anchorPartLen, anchorStartTicks, anchorLenTicks)) return;

    g_scope.anchorNote         = anchorNote;
    g_scope.isLinearTimebase   = ctxIsLinear(ctx);
    g_scope.initAnchorLenTicks = anchorLenTicks;
    g_scope.initAnchorPitch    = noteGetPitch(anchorNote);
    g_scope.initAnchorVel      = noteGetVelocity(anchorNote);

    if (!g_scope.allowGroupStamp || !g_template.isGroup()) return;

    int32_t stockVel = static_cast<int32_t>(
        *reinterpret_cast<const uint32_t*>(static_cast<const char*>(state) + kOffStateBaseVelocity));

    GroupStampResult stamp = buildGroupStamp(g_template, anchorStartTicks, g_scope.initAnchorPitch,
                                             templateVelocityWins(), stockVel);

    g_scope.extraNotes.clear();
    g_scope.extraNotes.reserve(stamp.notes.size());

    for (const auto& spec : stamp.notes) {
        if (spec.isAnchor) continue; // anchor was already inserted by g_origOnStart

        double dtTicks = spec.startTicks - anchorStartTicks;
        double extraPartStart = 0.0, extraPartLen = 0.0;
        if (!ticksOffsetToPartSpan(ctx, anchorPartStart, dtTicks, spec.lengthTicks, extraPartStart, extraPartLen))
            continue;

        void* extraNote = g_insertNote(state, extraPartStart, extraPartLen, spec.pitch, spec.velocity);
        if (extraNote) {
            void* insertCmd = nullptr;
            if (macroList) {
                int32_t cmdCount = vcall<int32_t>(macroList, kVslotSelListCount);
                if (cmdCount > 0) {
                    void* lastCmd = vcall<void*>(macroList, kVslotSelAt, cmdCount - 1);
                    if (lastCmd && isTypeOf(lastCmd, "MInsertCommand") &&
                        *reinterpret_cast<void* const*>(static_cast<const char*>(lastCmd) + kOffInsertCmdEvent) == extraNote) {
                        insertCmd = lastCmd;
                    }
                }
            }
            g_scope.extraNotes.push_back(StampedExtraLive{
                extraNote, insertCmd, dtTicks, spec.dp, spec.lengthTicks, spec.velocity, true
            });
        }
    }

    g_scope.groupStamped = true;

    // Arm persistent suppression before postSelChange in case MSelection::ChangeEvent fires synchronously.
    std::vector<uint64_t> stampedIds;
    stampedIds.reserve(1 + g_scope.extraNotes.size());
    stampedIds.push_back(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(anchorNote)));
    for (const auto& en : g_scope.extraNotes) {
        if (en.inPart && en.note) {
            stampedIds.push_back(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(en.note)));
        }
    }
    g_selSuppressor.arm(stampedIds);
    g_lastCapturedIds.clear();

    // Select every stamped note in the viewer (matching MidiViewerAdapter::selectInsertedNote 0x2140C20).
    void* view = *reinterpret_cast<void* const*>(static_cast<const char*>(viewerAdapter) + kOffViewerAdapterTimeVw);
    if (!view) view = *reinterpret_cast<void* const*>(static_cast<const char*>(viewerAdapter) + kOffViewerAdapterViewer);
    void* sel = view ? vcall<void*>(view, kVslotViewerGetSel) : nullptr;
    if (sel && vcall<int32_t>(sel, kVslotSelMode) == 1) {
        for (const auto& en : g_scope.extraNotes) {
            if (en.inPart && en.note) {
                vcall<uint8_t>(sel, kVslotSelAdd, en.note);
            }
        }
        vcall<void>(view, kVslotViewerPostSelChg, sel);
    }

    // The anchor's own start audition (event 7) ran inside g_origOnStart and cleared the held list: the extras that
    // start with the anchor join it now.
    auditionStampedChord(viewerAdapter, ctx, /*held=*/true);
}

// 9. MidiNoteInsertionManipulator::onDragLength (0x214CE80)
void __fastcall hkOnDragLength(void* state, int32_t curX, uint32_t mods)
{
    bool inScope = g_active.load(std::memory_order_acquire) && g_scope.active && state &&
                   g_scope.state == state && g_template.hasValue();
    if (!inScope) {
        g_origOnDragLen(state, curX, mods);
        return;
    }

    // Horizontal pixel deadzone: suppress sub-threshold jitter / Select+Alt release / Ctrl bypass.
    if (!g_scope.latch.allowDrag(curX, liveSettings().dragThresholdPx)) {
        return;
    }

    g_origOnDragLen(state, curX, mods);

    if (!g_scope.groupStamped || g_scope.extraNotes.empty() || !g_scope.anchorNote) return;

    void* ctx  = *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateEditCtx);
    void* part = ctx ? vcall<void*>(ctx, kVslotCtxGetPart) : nullptr;
    if (!ctx || !part) return;

    double anchorStartTicks = 0.0, curAnchorLenTicks = 0.0;
    if (!partSpanToTicks(ctx, noteGetStart(g_scope.anchorNote), noteGetLength(g_scope.anchorNote),
                         anchorStartTicks, curAnchorLenTicks)) {
        return;
    }

    double deltaTicks = computeGroupResizeDelta(curAnchorLenTicks, g_scope.initAnchorLenTicks);
    bool anyChanged = false;
    for (const auto& en : g_scope.extraNotes) {
        if (!en.inPart || !en.note) continue;
        double targetTicks = applyGroupLengthDelta(en.initLenTicks, deltaTicks);
        double targetPartLen = 0.0;
        if (!ticksToPartLength(ctx, noteGetStart(en.note), targetTicks, targetPartLen)) continue;

        if (std::fabs(targetPartLen - noteGetLength(en.note)) >= 1e-6) {
            partNotifyEventChange(part, en.note, 1);
            noteSetLength(en.note, targetPartLen);
            partNotifyEventChange(part, en.note, 1);
            anyChanged = true;
        }
    }
    if (anyChanged) {
        partChanged(part, 1);
    }
}

// Diagnostic while the pitch lock holds (kept until the cause of an unexplained pitch loss is settled): one INFO line
// when the anchor pitch changed across the stock onMove, or when the real modifier mask changed since the last line.
void logPinnedMove(uint32_t realMods, uint32_t passedMods, int32_t pitchBefore, int32_t pitchAfter)
{
    if (pitchBefore == pitchAfter && realMods == g_scope.lastLoggedMods) return;
    g_scope.lastLoggedMods = realMods;
    g_H->log(g_H, CU_LOG_INFO, "pitch lock: onMove real mods 0x%X, passed 0x%X, anchor pitch %d -> %d%s",
             realMods, passedMods, pitchBefore, pitchAfter, pitchBefore != pitchAfter ? " (CHANGED)" : "");
}

// 10. MidiNoteInsertionManipulator::onMove (0x214B830)
void __fastcall hkOnMove(void* state, const int32_t* ptXY, uint32_t mods)
{
    bool inScope = g_active.load(std::memory_order_acquire) && g_scope.active && state &&
                   g_scope.state == state && ptXY != nullptr;
    if (!inScope) {
        g_origOnMove(state, ptXY, mods);
        return;
    }

    // The only stock code that writes a pitch after the click is onMove's Alt branch (0x214B830: Alt held and the
    // gesture's Alt counter at 0 -> computePitch from the pointer row, every inserted note set to it). While the
    // pitch lock holds the pitch stays pinned: Alt is hidden from onMove; Shift and the rest stay stock (a drag sets
    // length, a vertical drag changes velocity, a held Shift moves the notes in time without touching pitch).
    const uint32_t realMods = mods;
    if (g_scope.pitchLocked) mods = pitchLockedGestureMods(mods);

    // Shift-drag repositions note start before drag-length unlocks; keep threshold refX aligned.
    if ((mods & kModShift) != 0) {
        g_scope.latch.onShiftMove(ptXY[0]);
    }

    if (!g_scope.groupStamped || g_scope.extraNotes.empty() || !g_scope.anchorNote) {
        int32_t pinnedBefore = (g_scope.pitchLocked && g_scope.anchorNote) ? noteGetPitch(g_scope.anchorNote) : kNoAnchorPitch;
        g_origOnMove(state, ptXY, mods);
        if (pinnedBefore != kNoAnchorPitch) logPinnedMove(realMods, mods, pinnedBefore, noteGetPitch(g_scope.anchorNote));
        return;
    }

    int32_t anchorPitchBefore = noteGetPitch(g_scope.anchorNote);
    int32_t anchorVelBefore   = noteGetVelocity(g_scope.anchorNote);

    g_origOnMove(state, ptXY, mods);

    int32_t anchorPitchAfter = noteGetPitch(g_scope.anchorNote);
    int32_t anchorVelAfter   = noteGetVelocity(g_scope.anchorNote);
    if (g_scope.pitchLocked) logPinnedMove(realMods, mods, anchorPitchBefore, anchorPitchAfter);

    // Cubase's stock onMove loops state->insertedNotes (+0xB8..+0xC0) and sets every note's
    // pitch/velocity to the anchor's absolute value. Restore relative intervals & velocities,
    // and cleanly drop/restore notes whose target pitch leaves/re-enters 0..127 (NEW-L1).
    if (anchorPitchAfter != anchorPitchBefore || anchorVelAfter != anchorVelBefore) {
        void* ctx           = *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateEditCtx);
        void* part          = ctx ? vcall<void*>(ctx, kVslotCtxGetPart) : nullptr;
        void* viewerAdapter = *reinterpret_cast<void* const*>(static_cast<const char*>(state) + kOffStateViewerAdapter);
        void* view          = viewerAdapter ? *reinterpret_cast<void* const*>(static_cast<const char*>(viewerAdapter) + kOffViewerAdapterTimeVw) : nullptr;
        if (!view && viewerAdapter) {
            view = *reinterpret_cast<void* const*>(static_cast<const char*>(viewerAdapter) + kOffViewerAdapterViewer);
        }
        void* sel = view ? vcall<void*>(view, kVslotViewerGetSel) : nullptr;

        bool membershipChanged = false;
        for (auto& en : g_scope.extraNotes) {
            if (!en.note) continue;
            if (anchorPitchAfter != anchorPitchBefore) {
                int32_t targetPitch = 0;
                if (!resolveRelativePitch(anchorPitchAfter, en.dp, targetPitch)) {
                    if (en.inPart) {
                        if (dropStampedExtraNote(state, sel, en)) {
                            membershipChanged = true;
                        }
                    }
                    continue;
                }
                if (!en.inPart) {
                    if (restoreStampedExtraNote(state, ctx, sel, en, targetPitch, anchorVelAfter)) {
                        membershipChanged = true;
                    }
                    continue;
                }
                noteSetPitch(en.note, targetPitch);
                if (part) partNotifyEventChange(part, en.note, 1);
            }
            if (en.inPart && anchorVelAfter != anchorVelBefore) {
                noteSetVelocity(en.note, computeRelativeVelocity(en.initVel, anchorVelAfter, g_scope.initAnchorVel));
                if (part) partNotifyEventChange(part, en.note, 1);
            }
        }
        if (part) partChanged(part, 1);
        if (membershipChanged && view && sel && vcall<int32_t>(sel, kVslotSelMode) == 1) {
            vcall<void>(view, kVslotViewerPostSelChg, sel);
        }

        // Cubase's own retrigger of the anchor (event 4 after a pitch change, event 3 after a velocity change, both
        // inside g_origOnMove) stopped every held extra and knows nothing of their corrected pitch / velocity.
        // Pitch drag: held again, like the anchor. Velocity drag: one-shot, like the anchor's.
        auditionStampedChord(viewerAdapter, ctx, /*held=*/anchorPitchAfter != anchorPitchBefore);
    }
}

// 11. PKeyEditViewer::onPaintMove (0x23F57D0) — Paint tool (anchor length + velocity only; M2 guarded)
uint8_t __fastcall hkPaintMove(void* viewer, void* tool, const int32_t* ptXY)
{
    if (!g_active.load(std::memory_order_acquire) || !viewer) {
        return g_origPaintMove(viewer, tool, ptXY);
    }

    // Mirror 0x23F57D0:193-204 before arming ScopedInsert:
    // 1) Never arm while Note Expression overlay (ISNAEditLayer at viewer+0x458) is active.
    // 2) Only arm when active tool (viewer+0x50) is exact PCurveTool in Paint mode (+0x50 == 1).
    void* sna = *reinterpret_cast<void* const*>(static_cast<const char*>(viewer) + kOffViewerSnaLayer);
    if (sna && vcall<uint8_t>(sna, kVslotSnaIsActive) != 0) {
        return g_origPaintMove(viewer, tool, ptXY);
    }
    void* activeTool = *reinterpret_cast<void* const*>(static_cast<const char*>(viewer) + kOffViewerActiveTool);
    if (!activeTool ||
        !isExactClass(activeTool, "PCurveTool") ||
        *reinterpret_cast<const int32_t*>(static_cast<const char*>(activeTool) + kOffCurveToolMode) != 1) {
        return g_origPaintMove(viewer, tool, ptXY);
    }
    if (!viewerSnapIsCuantify(viewer)) {
        return g_origPaintMove(viewer, tool, ptXY);
    }

    ScopedInsert scope(/*active=*/true, /*allowGroupStamp=*/false, /*isChord=*/false, nullptr, viewer);
    return g_origPaintMove(viewer, tool, ptXY);
}

// 12. PKeyEditViewer::doCurveManipulation (0x23F2510) — Line / Parabola / Sine / Triangle / Square
int32_t __fastcall hkDoCurve(void* viewer, void* action)
{
    if (!g_active.load(std::memory_order_acquire) || !viewer || !viewerSnapIsCuantify(viewer)) {
        return g_origDoCurve(viewer, action);
    }
    ScopedInsert scope(/*active=*/true, /*allowGroupStamp=*/false, /*isChord=*/false, nullptr, viewer);
    return g_origDoCurve(viewer, action);
}

// 13. PChordToolManipulator::run (0x199BBD0) — Chord tool uses template, never replaces it (M1)
uint8_t __fastcall hkChordRun(void* manip)
{
    if (!g_active.load(std::memory_order_acquire) || !manip) {
        return g_origChordRun(manip);
    }

    void* rawViewer = *reinterpret_cast<void* const*>(static_cast<const char*>(manip) + kOffManipViewer);
    void* viewer    = resolveNonDrumMidiViewer(rawViewer);
    if (!viewer) {
        return g_origChordRun(manip);
    }

    bool active = viewerSnapIsCuantify(viewer);
    uint8_t committed = 0;

    if (active) {
        ScopedInsert scope(/*active=*/true, /*allowGroupStamp=*/false, /*isChord=*/true, manip, viewer);
        int32_t downX = *reinterpret_cast<const int32_t*>(static_cast<const char*>(manip) + kOffChordDownX);
        g_scope.latch.reset(downX);

        // PChordTool reads velocity at construction time via PMidiSetup::getInsertVeloInt (0x21AD330),
        // bypassing PMidiViewer::getInsertVelocity. Apply template anchor velocity before run().
        if (templateVelocityWins()) {
            int32_t v = clampVelocity(g_template.anchorVelocity);
            *reinterpret_cast<int32_t*>(static_cast<char*>(manip) + kOffChordVel) = v;
            void* helper = *reinterpret_cast<void* const*>(static_cast<const char*>(manip) + kOffChordHelper);
            if (helper) {
                *reinterpret_cast<int32_t*>(static_cast<char*>(helper) + kOffChordHelperVel) = v;
            }
        }
        committed = g_origChordRun(manip);
    } else {
        committed = g_origChordRun(manip);
    }

    // M1: PChordToolManipulator::run selects the newly inserted chord notes and queues a
    // deferred MSelection::ChangeEvent. Arm persistent suppression so the Chord tool's own
    // inserted chord never overwrites g_template.
    if (committed) {
        std::vector<uint64_t> chordIds = collectSelectedNoteIds(viewer);
        if (!chordIds.empty()) {
            g_selSuppressor.arm(chordIds);
            g_lastCapturedIds.clear();
        }
        // A Chord insert is a click-insert too: its stamp anchor (earliest, lowest on a tie) is the note last touched.
        if (active && g_template.hasValue()) {
            std::vector<RawNote> chordNotes;
            std::vector<uint64_t> ids;
            bool exceededCap = false;
            if (collectViewerSelectedNotes(viewer, chordNotes, ids, exceededCap)) {
                TemplateState next = g_template;
                if (setAnchorFromSelection(next, chordNotes)) publishTemplateState(next);
            }
        }
    }
    return committed;
}

// 14. PChordToolManipulator::onDragLength (0x199B290)
void __fastcall hkChordDragLength(void* manip, void* viewer, void* ctx, int32_t curX)
{
    if (g_active.load(std::memory_order_acquire) && g_scope.active && g_scope.isChord &&
        manip && g_scope.state == manip && g_template.hasValue() && viewerSnapIsCuantify(viewer)) {
        if (!g_scope.latch.allowDrag(curX, liveSettings().dragThresholdPx)) {
            return;
        }
    }
    g_origChordDrag(manip, viewer, ctx, curX);
}

// 15-17. Persistence writers: never serialize index 25 to .cpr, Defaults.xml, or binary archives.
void __fastcall hkWriteProject(void* setup, void* project)
{
    if (!g_active.load(std::memory_order_acquire)) { g_origWriteProj(setup, project); return; }
    ScopedPersistSanitizeGuard guard;
    g_origWriteProj(setup, project);
}

uint8_t __fastcall hkWritePrefs(void* setup, void* attrs)
{
    if (!g_active.load(std::memory_order_acquire)) return g_origWritePrefs(setup, attrs);
    ScopedPersistSanitizeGuard guard;
    return g_origWritePrefs(setup, attrs);
}

uint8_t __fastcall hkWriteArchive(void* setup, void* archive)
{
    if (!g_active.load(std::memory_order_acquire)) return g_origWriteArch(setup, archive);
    ScopedPersistSanitizeGuard guard;
    return g_origWriteArch(setup, archive);
}

// 18-21. Persistence readers: re-apply Cuantify after project switch, prefs load, binary read, or legacy read (M4).
void reapplySelectedAfterRead(const char* source)
{
    if (!g_settings.selected) return;
    void* ls = globalLengthSnap();
    if (!ls) return;
    int32_t cur = *reinterpret_cast<const int32_t*>(static_cast<const char*>(ls) + kOffSnapValValue);
    if (cur != kCuantifySnapIndex) {
        setLengthSnapInternal(ls, kCuantifySnapIndex);
        g_H->log(g_H, CU_LOG_INFO, "re-applied Cuantify (25) after %s", source);
    }
}

void __fastcall hkReadProject(void* setup, void* project)
{
    if (!g_active.load(std::memory_order_acquire)) { g_origReadProj(setup, project); return; }
    DepthGuard dg(g_inPersistenceRead);
    g_origReadProj(setup, project);
    reapplySelectedAfterRead("readProject");
}

uint8_t __fastcall hkReadPrefs(void* setup, void* attrs)
{
    if (!g_active.load(std::memory_order_acquire)) return g_origReadPrefs(setup, attrs);
    if (!g_loggedReadPrefs) {
        g_loggedReadPrefs = true;
        g_H->log(g_H, CU_LOG_INFO, "PMidiSetup::readPrefs ran after CubaysModMain");
    }
    DepthGuard dg(g_inPersistenceRead);
    uint8_t r = g_origReadPrefs(setup, attrs);
    reapplySelectedAfterRead("readPrefs");
    return r;
}

uint8_t __fastcall hkReadArchive(void* setup, void* archive)
{
    if (!g_active.load(std::memory_order_acquire)) return g_origReadArch(setup, archive);
    DepthGuard dg(g_inPersistenceRead);
    uint8_t r = g_origReadArch(setup, archive);
    reapplySelectedAfterRead("readArchive");
    return r;
}

uint8_t __fastcall hkReadEditSettings(void* self, void* archive)
{
    if (!g_active.load(std::memory_order_acquire)) return g_origReadEditSet(self, archive);
    DepthGuard dg(g_inPersistenceRead);
    uint8_t r = g_origReadEditSet(self, archive);
    reapplySelectedAfterRead("readEditSettings");
    return r;
}

// 22-24. Undo / Redo scoping (H3, NEW-M1, NEW-L3): block template mutation and deferred Undo/Redo selection changes.
uint8_t runUndoOrRedoStep(EditStepFn origFn, void* step)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread()) {
        return origFn(step);
    }
    bool outermost = (g_undoScope.depth == 0);
    if (outermost) {
        g_undoScope.viewerSelections.clear();
        // Clear any prior armed IDs before undo/redo can free & reuse note addresses (NEW-L3).
        g_selSuppressor.clear();
    }
    ++g_undoScope.depth;

    uint8_t ok = origFn(step);

    --g_undoScope.depth;
    if (outermost) {
        // Arm suppression for EVERY dirtied viewer using the IDs snapshotted while live inside
        // hkPostSelChange — never dereference any viewer pointer after origFn(step) returns (NEW-M1).
        for (const auto& entry : g_undoScope.viewerSelections) {
            if (!entry.second.empty()) {
                g_selSuppressor.armAdditional(entry.second);
            }
        }
        g_undoScope.viewerSelections.clear();
    }
    return ok;
}

uint8_t __fastcall hkEditStepUndo(void* step) { return runUndoOrRedoStep(g_origStepUndo, step); }
uint8_t __fastcall hkEditStepRedo(void* step) { return runUndoOrRedoStep(g_origStepRedo, step); }

uint8_t __fastcall hkPostSelChange(void* view, void* sel)
{
    uint8_t r = g_origPostSelChg(view, sel);
    if (g_active.load(std::memory_order_acquire) && onUiThread() && g_undoScope.depth > 0 && view) {
        void* viewer = resolveNonDrumMidiViewer(view);
        if (viewer) {
            // Snapshot IDs right now while view/viewer/sel are guaranteed live (NEW-M1).
            std::vector<uint64_t> ids = (view == viewer && sel)
                ? collectSelectionNoteIds(sel)
                : collectSelectedNoteIds(viewer);
            uintptr_t key = reinterpret_cast<uintptr_t>(viewer);
            bool updated = false;
            for (auto& entry : g_undoScope.viewerSelections) {
                if (entry.first == key) {
                    entry.second = std::move(ids);
                    updated = true;
                    break;
                }
            }
            if (!updated) {
                g_undoScope.viewerSelections.emplace_back(key, std::move(ids));
            }
        }
    }
    return r;
}

// 25-36. Strictly scoped interactive Key / In-Place / List Editor resize & velocity tracking (H3, H4, M3).

// 25. GSizeManipulator::endManipulation (0x36844F0) — Key/In-Place/List edge-drag resize commit
uint8_t __fastcall hkSizeEndManip(void* manip)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.depth > 0 || !manip) {
        return g_origSizeEnd(manip);
    }
    void* rawViewer = *reinterpret_cast<void* const*>(static_cast<const char*>(manip) + kOffManipViewer);
    void* viewer    = resolveNonDrumMidiViewer(rawViewer);
    if (!viewer) {
        return g_origSizeEnd(manip);
    }

    ScopedInteractiveEdit edit(viewer, /*trackLength=*/true, /*trackVelocity=*/false);
    uint8_t ok = g_origSizeEnd(manip);
    if (ok && g_editScope.anyModified) {
        finishInteractiveEdit(viewer, g_editScope.lastNote, g_editScope.lastNoteCtx);
    }
    return ok;
}

// 26. PDirectSizeEventManipulator::onDirectManipulation (0x2F22350) — direct-mode edge-drag resize (NEW-M3)
uint8_t __fastcall hkDirectSizeManip(void* manip, const int32_t* ptXY)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.depth > 0 || !manip) {
        return g_origDirectSize(manip, ptXY);
    }
    void* rawViewer = *reinterpret_cast<void* const*>(static_cast<const char*>(manip) + kOffManipViewer);
    void* viewer    = resolveNonDrumMidiViewer(rawViewer);
    if (!viewer) {
        return g_origDirectSize(manip, ptXY);
    }

    int32_t phase = vcall<int32_t>(manip, kVslotManipPhase);
    if (phase == 1) {
        // Mouse-down: snapshot pre-drag note measures before live edits begin during phase 1/2.
        g_directSize.clear();
        g_directSize.manip     = manip;
        g_directSize.hasBefore = snapshotSelectedNoteMeasures(viewer, g_directSize.before);
        ScopedInteractiveEdit edit(viewer, /*trackLength=*/true, /*trackVelocity=*/false);
        uint8_t ok = g_origDirectSize(manip, ptXY);
        if (g_editScope.anyModified) {
            g_directSize.sawRealCmdChange = true;
            g_directSize.lastNote         = g_editScope.lastNote;
        }
        return ok;
    }
    if (phase == 2) {
        ScopedInteractiveEdit edit(viewer, /*trackLength=*/true, /*trackVelocity=*/false);
        uint8_t ok = g_origDirectSize(manip, ptXY);
        if (g_directSize.manip == manip && g_editScope.anyModified) {
            g_directSize.sawRealCmdChange = true;
            g_directSize.lastNote         = g_editScope.lastNote;
        }
        return ok;
    }

    // Mouse-up commit / cancel: only capture if the gesture actually modified note length/start (NEW-M3).
    void*   macroCmd   = *reinterpret_cast<void* const*>(static_cast<const char*>(manip) + kOffDirectSizeMacroCmd);
    uint8_t cancelled  = *reinterpret_cast<const uint8_t*>(static_cast<const char*>(manip) + kOffDirectSizeCancelled);
    bool    committing = (macroCmd != nullptr && cancelled == 0);

    uint8_t ok = g_origDirectSize(manip, ptXY);
    if (ok && committing && g_directSize.manip == manip) {
        if (g_directSize.hasBefore) {
            std::vector<NoteMeasure> after;
            if (snapshotSelectedNoteMeasures(viewer, after) &&
                noteMeasuresChanged(g_directSize.before, after, /*checkLength=*/true, /*checkVelocity=*/false)) {
                finishInteractiveEdit(viewer, nullptr, nullptr);
            }
        } else if (g_directSize.sawRealCmdChange) {
            finishInteractiveEdit(viewer, g_directSize.lastNote, nullptr);
        }
    }
    if (g_directSize.manip == manip) {
        g_directSize.clear();
    }
    return ok;
}

// 27. PTrimTool::applyTrim (0x2F30360) — Trim tool slicing note starts/ends in Key Editor
uint8_t __fastcall hkTrimApply(void* trimTool)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.depth > 0 || !trimTool) {
        return g_origTrimApply(trimTool);
    }
    void* rawViewer = *reinterpret_cast<void* const*>(static_cast<const char*>(trimTool) + kOffTrimViewer);
    void* viewer    = resolveNonDrumMidiViewer(rawViewer);
    if (!viewer) {
        return g_origTrimApply(trimTool);
    }

    ScopedInteractiveEdit edit(viewer, /*trackLength=*/true, /*trackVelocity=*/false);
    uint8_t ok = g_origTrimApply(trimTool);
    if (ok && g_editScope.anyModified) {
        finishInteractiveEdit(viewer, g_editScope.lastNote, g_editScope.lastNoteCtx);
    }
    return ok;
}

// 28. PVelocityManipulator::run (0x21E1CA0) — Ctrl+Shift vertical velocity drag on notes (NEW-M3)
uint8_t __fastcall hkVelManipRun(void* manip)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.depth > 0 || !manip) {
        return g_origVelManipRun(manip);
    }
    void* rawViewer = *reinterpret_cast<void* const*>(static_cast<const char*>(manip) + kOffManipViewer);
    void* viewer    = resolveNonDrumMidiViewer(rawViewer);
    if (!viewer) {
        return g_origVelManipRun(manip);
    }

    // Snapshot pre-drag selected measures AND the hit-tested note (for unselected Ctrl+Shift drag;
    // mirrors 0x21E1920 line 18: viewer->vslot 133(manip + 0x30)) so no-op clicks never recapture.
    std::vector<NoteMeasure> before;
    bool hadBefore = snapshotSelectedNoteMeasures(viewer, before);
    void*   beforeClickedNote = nullptr;
    int32_t beforeClickedVel  = -1;
    void* hitObj = vcall<void*>(viewer, kVslotViewerHitTest, static_cast<char*>(manip) + kOffVelManipPoint);
    if (hitObj && isTypeOf(hitObj, "MMidiNote")) {
        beforeClickedNote = hitObj;
        beforeClickedVel  = noteGetVelocity(hitObj);
    }

    uint8_t ok = g_origVelManipRun(manip);
    if (ok) {
        void* hintNote = nullptr;
        void* hintCtx  = nullptr;
        void* items    = static_cast<char*>(manip) + kOffVelManipItems;
        int32_t n = vcall<int32_t>(items, kVslotSelListCount);
        if (n > 0) {
            void* entry = vcall<void*>(items, kVslotSelAt, static_cast<int32_t>(0));
            if (entry) {
                void* candNote = *reinterpret_cast<void* const*>(static_cast<const char*>(entry) + kOffVelManipItemNote);
                void* candCtx  = *reinterpret_cast<void* const*>(static_cast<const char*>(entry) + kOffVelManipItemCtx);
                if (isTypeOf(candNote, "MMidiNote")) {
                    hintNote = candNote;
                    if (isTypeOf(candCtx, "MEditContext")) hintCtx = candCtx;
                }
            }
        }

        if (hintNote && !noteIsSelected(hintNote)) {
            if (hintNote == beforeClickedNote && noteGetVelocity(hintNote) != beforeClickedVel) {
                finishInteractiveEdit(viewer, hintNote, hintCtx, true);
            }
        } else if (hadBefore) {
            std::vector<NoteMeasure> after;
            if (snapshotSelectedNoteMeasures(viewer, after) &&
                noteMeasuresChanged(before, after, /*checkLength=*/false, /*checkVelocity=*/true)) {
                finishInteractiveEdit(viewer, hintNote, hintCtx, true);
            }
        }
    }
    return ok;
}

// 29. PMidiControllerView::onPaintMove (0x2178AC0) — Velocity Lane Draw / Paint / bar drag
uint8_t __fastcall hkCtrlPaintMove(void* ctrlView, void* tool, const int32_t* ptXY)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.depth > 0 || !ctrlView) {
        return g_origCtrlPaintMove(ctrlView, tool, ptXY);
    }
    // Only mode == 0 is Velocity (modes 7/8/9 are Note Expression; others are CC/Pitchbend).
    int32_t mode = *reinterpret_cast<const int32_t*>(static_cast<const char*>(ctrlView) + kOffCtrlViewMode);
    if (mode != 0) {
        return g_origCtrlPaintMove(ctrlView, tool, ptXY);
    }
    void* viewer = resolveNonDrumMidiViewer(ctrlView);
    if (!viewer) {
        return g_origCtrlPaintMove(ctrlView, tool, ptXY);
    }

    ScopedInteractiveEdit edit(viewer, /*trackLength=*/false, /*trackVelocity=*/true);
    uint8_t ok = g_origCtrlPaintMove(ctrlView, tool, ptXY);
    if (g_editScope.anyModified) {
        finishInteractiveEdit(viewer, g_editScope.lastNote, g_editScope.lastNoteCtx, true);
    }
    return ok;
}

// 30. VelocityLane::setNoteVelocity (0x217F1C0) — passive recorder active only inside hkCtrlPaintMove (NEW-L2)
void __fastcall hkVelLaneSetNote(void* note, void* ctx, void* editData, double hrVel)
{
    bool track = g_active.load(std::memory_order_acquire) && onUiThread() &&
                 g_editScope.active && g_editScope.trackVelocity &&
                 note && isTypeOf(note, "MMidiNote");
    int32_t velBefore = track ? noteGetVelocity(note) : -1;

    g_origVelLaneSet(note, ctx, editData, hrVel);

    if (track && noteGetVelocity(note) != velBefore) {
        g_editScope.anyModified = true;
        g_editScope.lastNote    = note;
        g_editScope.lastNoteCtx = ctx;
    }
}

// 31. PMidiControllerView::doCurveManipulation (0x2173CF0) — Velocity Lane Line / Parabola / Sine / Triangle / Square
int32_t __fastcall hkCtrlDoCurve(void* ctrlView, void* action)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.depth > 0 || !ctrlView) {
        return g_origCtrlDoCurve(ctrlView, action);
    }
    int32_t mode = *reinterpret_cast<const int32_t*>(static_cast<const char*>(ctrlView) + kOffCtrlViewMode);
    if (mode != 0) {
        return g_origCtrlDoCurve(ctrlView, action);
    }
    void* viewer = resolveNonDrumMidiViewer(ctrlView);
    if (!viewer) {
        return g_origCtrlDoCurve(ctrlView, action);
    }

    ScopedInteractiveEdit edit(viewer, /*trackLength=*/false, /*trackVelocity=*/true);
    int32_t r = g_origCtrlDoCurve(ctrlView, action);
    if (g_editScope.anyModified) {
        finishInteractiveEdit(viewer, g_editScope.lastNote, nullptr, true);
    }
    return r;
}

// 32. PScaleCurveManipulator::run (0x2E32A90) — Velocity Lane Tilt / Scale / Compress / Shift handles
uint8_t __fastcall hkScaleCurveRun(void* manip)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.depth > 0 || !manip) {
        return g_origScaleCurveRun(manip);
    }
    void* ctrlView = *reinterpret_cast<void* const*>(static_cast<const char*>(manip) + kOffManipViewer);
    if (!ctrlView || !isTypeOf(ctrlView, "PMidiControllerView")) {
        return g_origScaleCurveRun(manip);
    }
    int32_t mode = *reinterpret_cast<const int32_t*>(static_cast<const char*>(ctrlView) + kOffCtrlViewMode);
    if (mode != 0) {
        return g_origScaleCurveRun(manip);
    }
    void* viewer = resolveNonDrumMidiViewer(ctrlView);
    if (!viewer) {
        return g_origScaleCurveRun(manip);
    }

    std::vector<NoteMeasure> before;
    bool hadBefore = snapshotSelectedNoteMeasures(viewer, before);

    uint8_t committed = g_origScaleCurveRun(manip);
    if (committed && hadBefore) {
        std::vector<NoteMeasure> after;
        if (snapshotSelectedNoteMeasures(viewer, after) &&
            noteMeasuresChanged(before, after, /*checkLength=*/false, /*checkVelocity=*/true)) {
            finishInteractiveEdit(viewer, nullptr, nullptr, true);
        }
    }
    return committed;
}

// 33. MEventInfoController::update (0x2747F10) — Key / In-Place / List Editor Info Line
void __fastcall hkInfoCtrlUpdate(void* ctrl, void* sender, int32_t msg)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.depth > 0 || !ctrl || !sender) {
        g_origInfoUpdate(ctrl, sender, msg);
        return;
    }
    if (!isTypeOf(ctrl, "MMidiNoteController") || !isTypeOf(sender, "Binding::Value")) {
        g_origInfoUpdate(ctrl, sender, msg);
        return;
    }

    uint32_t tag = *reinterpret_cast<const uint32_t*>(static_cast<const char*>(sender) + kOffBindingValueTag);
    uint8_t  ctrlFlags = *reinterpret_cast<const uint8_t*>(static_cast<const char*>(ctrl) + kOffInfoCtrlFlags);
    bool isLenTag = (tag == kInfoTagEnd || tag == kInfoTagLength ||
                     (tag == kInfoTagStart && (ctrlFlags & 2u) != 0));
    bool isVelTag = (tag == kInfoTagVelocity);
    if (!isLenTag && !isVelTag) {
        // Ignore Move (Start without trim bit), Pitch, Transpose, Mute, Channel, Color, Off-Velo, Note Expression.
        g_origInfoUpdate(ctrl, sender, msg);
        return;
    }

    void* hostObj = *reinterpret_cast<void* const*>(static_cast<const char*>(ctrl) + kOffInfoCtrlHost);
    void* rawView = hostObj ? vcall<void*>(hostObj, kVslotInfoHostGetView) : nullptr;
    void* viewer  = resolveNonDrumMidiViewer(rawView);
    if (!viewer) {
        g_origInfoUpdate(ctrl, sender, msg);
        return;
    }

    std::vector<NoteMeasure> before;
    bool hadBefore = snapshotSelectedNoteMeasures(viewer, before);

    g_origInfoUpdate(ctrl, sender, msg);

    if (hadBefore) {
        std::vector<NoteMeasure> after;
        if (snapshotSelectedNoteMeasures(viewer, after) &&
            noteMeasuresChanged(before, after, isLenTag, isVelTag)) {
            finishInteractiveEdit(viewer, nullptr, nullptr, isVelTag);
        }
    }
}

// 34. PListMatrixDef::update (0x1BA5100, slot 17 of Steinberg::PListMatrixDef) — List Editor cell edits (NEW-L4)
void __fastcall hkListValUpdate(void* self, void* sender, int32_t msg)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.depth > 0 ||
        !self || !sender || msg != 1) {
        g_origListUpdate(self, sender, msg);
        return;
    }
    if (!isTypeOf(sender, "Binding::Value")) {
        g_origListUpdate(self, sender, msg);
        return;
    }

    uint32_t tag = *reinterpret_cast<const uint32_t*>(static_cast<const char*>(sender) + kOffBindingValueTag);
    bool isLenTag = (tag == kListTagEnd || tag == kListTagLength);
    bool isVelTag = (tag == kListTagValue2Velocity);
    if (!isLenTag && !isVelTag) {
        g_origListUpdate(self, sender, msg);
        return;
    }

    void* listCtrl = *reinterpret_cast<void* const*>(static_cast<const char*>(self) + kOffListMatCtrl);
    void* rawView  = listCtrl ? *reinterpret_cast<void* const*>(static_cast<const char*>(listCtrl) + kOffListCtrlViewer) : nullptr;
    void* viewer   = resolveNonDrumMidiViewer(rawView);
    if (!viewer) {
        g_origListUpdate(self, sender, msg);
        return;
    }

    std::vector<NoteMeasure> before;
    bool hadBefore = snapshotSelectedNoteMeasures(viewer, before);

    g_origListUpdate(self, sender, msg);

    if (hadBefore) {
        std::vector<NoteMeasure> after;
        if (snapshotSelectedNoteMeasures(viewer, after) &&
            noteMeasuresChanged(before, after, isLenTag, isVelTag)) {
            finishInteractiveEdit(viewer, nullptr, nullptr, isVelTag);
        }
    }
}

// 35. MLengthCommand::doIt (0x271C5D0) — passive recorder active ONLY inside interactive resize scopes (NEW-L2)
uint8_t __fastcall hkLengthCmdDoIt(void* cmd)
{
    bool track = g_active.load(std::memory_order_acquire) && onUiThread() &&
                 g_editScope.active && g_editScope.trackLength && g_undoScope.depth == 0 && cmd;
    void* ev = nullptr;
    double startBefore = 0.0, lenBefore = 0.0;
    if (track) {
        uint16_t flags = *reinterpret_cast<const uint16_t*>(static_cast<const char*>(cmd) + kOffLenCmdFlags);
        void* candEv   = *reinterpret_cast<void* const*>(static_cast<const char*>(cmd) + kOffLenCmdEvent);
        void* part     = *reinterpret_cast<void* const*>(static_cast<const char*>(cmd) + kOffLenCmdPart);
        if ((flags & 4u) != 0 && candEv && part &&
            isTypeOf(part, "MMidiPart") && isTypeOf(candEv, "MMidiNote")) {
            ev          = candEv;
            startBefore = noteGetStart(ev);
            lenBefore   = noteGetLength(ev);
        }
    }

    uint8_t ok = g_origLenCmdDoIt(cmd);

    if (ok && ev) {
        if (std::fabs(noteGetStart(ev) - startBefore) > 1e-9 ||
            std::fabs(noteGetLength(ev) - lenBefore) > 1e-9) {
            g_editScope.anyModified = true;
            g_editScope.lastNote    = ev;
        }
    }
    return ok;
}

// 36. MMidiCVerticalCommand::doIt (0x2213FF0) — passive recorder active ONLY inside Velocity Lane Curve scope (NEW-L2)
uint8_t __fastcall hkVertCmdDoIt(void* cmd)
{
    bool track = g_active.load(std::memory_order_acquire) && onUiThread() &&
                 g_editScope.active && g_editScope.trackVelocity && g_undoScope.depth == 0 && cmd;
    void* note = nullptr;
    int32_t velBefore = -1;
    if (track) {
        void* candNote = *reinterpret_cast<void* const*>(static_cast<const char*>(cmd) + kOffVertCmdNote);
        void* part     = *reinterpret_cast<void* const*>(static_cast<const char*>(cmd) + kOffVertCmdPart);
        if (candNote && part && isTypeOf(part, "MMidiPart") && isTypeOf(candNote, "MMidiNote")) {
            note      = candNote;
            velBefore = noteGetVelocity(note);
        }
    }

    uint8_t ok = g_origVertCmdDoIt(cmd);

    if (ok && note && noteGetVelocity(note) != velBefore) {
        g_editScope.anyModified = true;
        g_editScope.lastNote    = note;
    }
    return ok;
}

// 37-43. v2: hover ghost and toolbar Insert Velocity tracking.

// 37. PMidiViewer::onMouseMove (0x21D7560): hover ghost follows the pointer (shared slot: Key, In-Place, Drum, List)
uint8_t __fastcall hkMouseMove(void* viewer, const int32_t* ptXY)
{
    uint8_t r = g_origMouseMove(viewer, ptXY);
    if (g_active.load(std::memory_order_acquire)) ghostOnMove(viewer, ptXY);
    return r;
}

// 38. PMidiViewer::onMouseLeave (0x21D7420)
uint8_t __fastcall hkMouseLeave(void* viewer, void* arg)
{
    // Cubase's onMouseLeave takes a second argument (forwarded to the tool's leave handler) and returns true.
    uint8_t r = g_origMouseLeave(viewer, arg);
    if (viewer && viewer == g_hoverViewer) g_hoverViewer = nullptr;
    if (g_active.load(std::memory_order_acquire) && viewer && viewer == g_ghost.viewer) ghostHide("mouse left the editor");
    return r;
}

// 39. PMidiViewer::onMouseDown (0x21D73C0): the real notes take over; Cubase runs the whole gesture inside this call
uint8_t __fastcall hkMouseDown(void* viewer, const int32_t* ptXY)
{
    if (viewer && viewer == g_hoverViewer) g_hoverViewer = nullptr; // the gesture is modal: the pointer position is stale after it
    if (!g_active.load(std::memory_order_acquire)) return g_origMouseDown(viewer, ptXY);
    if (viewer && viewer == g_ghost.viewer) ghostHide("mouse down");
    DepthGuard dg(g_inMouseDown);
    return g_origMouseDown(viewer, ptXY);
}

void __cdecl recheckGhostTool(void*)
{
    if (g_active.load(std::memory_order_acquire) && g_ghost.visible && g_ghost.viewer && onUiThread() &&
        !viewerToolInserts(g_ghost.viewer, altKeyDown())) {
        ghostHide("tool changed");
    }
}

// 40. GViewer::setTool (0x36512B0): any tool switch (toolbar, number keys, toolbox), own or inherited tool
void __fastcall hkSetTool(void* viewer, void* tool)
{
    g_origSetTool(viewer, tool);
    // getTool walks parent views that may be mid-teardown inside this call: look later, on the UI loop.
    // (A paint in between re-checks the tool itself.)
    if (g_active.load(std::memory_order_acquire) && g_ghost.visible && g_H->postToUi) {
        g_H->postToUi(g_H, &recheckGhostTool, nullptr);
    }
}

// 41. PKeyEditViewer::dtor (0x23F0700): never keep a pointer to a dying viewer
void* __fastcall hkViewerDtor(void* viewer, uint32_t flags)
{
    if (viewer && viewer == g_hoverViewer) g_hoverViewer = nullptr;
    if (viewer && viewer == g_ghost.viewer) ghostForget();
    if (viewer && viewer == g_deferredInv.viewer) { g_deferredInv.viewer = nullptr; g_deferredInv.notes.clear(); }
    return g_origViewerDtor(viewer, flags);
}

// 42. PKeyEditViewer::drawEvents (0x23F36F0): runs after the real notes, before the playhead / part borders
void __fastcall hkDrawEvents(void* viewer, void* portDevice, const int32_t* dirtyRect)
{
    g_origDrawEvents(viewer, portDevice, dirtyRect);
    if (!g_ghost.visible || viewer != g_ghost.viewer || !portDevice || !dirtyRect ||
        g_ghostBroken || !g_active.load(std::memory_order_acquire) || !onUiThread()) {
        return;
    }
    // Paint only what is still true; the hover / tool hooks remove the state, this is the last guard.
    if (!liveSettings().ghost) { ghostDropFromPaint("setting off"); return; }
    if (!ghostAllowedForSnap(true, g_settings.ghostOtherValues, viewerSnapIsCuantify(viewer))) {
        ghostDropFromPaint("Length Quantize is not shown");
        return;
    }
    // Select tool: Alt gone (key-up lost, Alt+Tab) -> a click would not insert any more: drop the ghost, not just skip it.
    if (!viewerToolInserts(viewer, altKeyDown())) { ghostDropFromPaint("a click would not insert (tool / Alt) at paint time"); return; }
    if (!paintGhostSeh(viewer, portDevice, dirtyRect)) ghostBreak("ghost painting", /*fromPaint=*/true);
}

// 43. Binding::IntValue::setInt (0x2DEB1F0): the single write path of the toolbar Insert Velocity box. Shared with
// every other IntValue in Cubase: compare the pointer first, no allocation, no logging before it.
void __fastcall hkIntValueSetInt(void* self, int32_t value)
{
    g_origIntSetInt(self, value);
    // One load and one compare for every other IntValue in the process, on any thread.
    if (self != g_toolbarVelBox.load(std::memory_order_acquire) || !g_active.load(std::memory_order_acquire)) return;
    // Only the user's own edits count: project / prefs loads (readers hooked above) and other threads do not.
    if (!onUiThread() || g_inPersistenceRead > 0) return;

    int32_t v = *reinterpret_cast<const int32_t*>(static_cast<const char*>(self) + kOffIntValueValue);
    bool flipped = g_velArbiter.winner != VelocityArbiter::Winner::Toolbar;
    g_velArbiter.onToolbarChanged();
    if (flipped || v != g_lastToolbarVel) {
        g_H->log(g_H, CU_LOG_INFO, "Insert Velocity box set to %d by the user (latest wins: toolbar)", v);
    }
    g_lastToolbarVel = v;
}

// 44-45. v3: GViewer::onKeyDown (0x36506E0) / onKeyUp (0x36507E0), run after the stock code (which holds for any view).
// (1) Alt press / release re-evaluates the hover ghost at the last pointer position over a Key Editor (also when the ghost
// is hidden: it can bring it back, and with the Select tool Alt decides whether a click inserts at all). The stock
// functions synthesize a mouse move for that only when the view has its own tool (and, for a press, matching keyboard
// focus), which the In-Place Editor may not satisfy. The ghost's key makes a repeated call a no-op. If onMouseLeave was
// skipped, the cursor no longer sits where the last hover left it: the hover is dropped instead of reviving the ghost elsewhere.
// The hovered Key Editor, or null when none is hovered or the cursor no longer sits where the last hover left it (the stale
// hover is dropped).
void* freshHoverViewer()
{
    if (!g_hoverViewer) return nullptr;
    POINT cur{};
    if (!GetCursorPos(&cur) || cur.x != g_hoverScreen.x || cur.y != g_hoverScreen.y) { g_hoverViewer = nullptr; return nullptr; }
    return g_hoverViewer;
}

void ghostReevaluateAtPointer()
{
    if (!onUiThread() || g_ghostBroken || !freshHoverViewer()) return;
    ghostOnMove(g_hoverViewer, g_hoverPt);
}

void ghostFollowModifier(const int16_t* keyEvent)
{
    if (!keyEvent || keyEvent[0] != 0) return;
    if (static_cast<uint8_t>(keyEvent[1]) != kVkeySteinbergAlt) return;
    ghostReevaluateAtPointer();
}

// The "Toggle pitch lock" key command (mod.json `commands`, bound by Him in Cubase's Key Commands). Turning it on needs
// Cuantify as Length Quantize (the Key Editor under the pointer, if the hover is fresh; without one, the global value) and a template anchor
// pitch; turning it off always works. Every toggle logs one line.
void togglePitchLock()
{
    if (g_pitchLockOn) {
        pitchLockOff("key command");
        ghostReevaluateAtPointer();
        return;
    }
    void* editor = freshHoverViewer();
    bool  cuantify = false;
    if (editor) {
        cuantify = viewerSnapIsCuantify(editor);
    } else if (void* ls = globalLengthSnap()) {
        cuantify = *reinterpret_cast<const int32_t*>(static_cast<const char*>(ls) + kOffSnapValValue) == kCuantifySnapIndex;
    }
    if (!cuantify) {
        g_H->log(g_H, CU_LOG_INFO, "pitch lock: not turned on (Length Quantize is not Cuantify)");
        return;
    }
    refreshAnchorPitchFromViewer(editor);
    if (!g_template.hasAnchorPitch()) {
        g_H->log(g_H, CU_LOG_INFO, "pitch lock: not turned on (no template anchor pitch)");
        return;
    }
    g_pitchLockOn = true;
    g_H->log(g_H, CU_LOG_INFO, "pitch lock on (pitch %d)", g_template.anchorPitch);
    ghostReevaluateAtPointer();
}

void onPitchLockCommand(void*, const char*)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread()) return;
    togglePitchLock();
}

uint64_t __fastcall hkViewerKeyDown(void* view, const int16_t* keyEvent)
{
    uint64_t r = g_origKeyDown(view, keyEvent);
    if (g_active.load(std::memory_order_acquire)) ghostFollowModifier(keyEvent);
    return r;
}

uint64_t __fastcall hkViewerKeyUp(void* view, const int16_t* keyEvent)
{
    uint64_t r = g_origKeyUp(view, keyEvent);
    if (g_active.load(std::memory_order_acquire)) ghostFollowModifier(keyEvent);
    return r;
}

// ---------------------------------------------------------------------------
// Lifecycle (Cubays events + clean unload)
// ---------------------------------------------------------------------------
void deactivate()
{
    if (g_deactivated) return;
    g_deactivated = true;
    g_active.store(false, std::memory_order_release);

    if (g_commandSet && g_H && CU_HOST_HAS_FN(g_H, commandSetHandler)) g_H->commandSetHandler(g_H, "togglePitchLock", nullptr, nullptr);
    g_commandSet = false;

    if (g_selAdded && g_selListeners && g_listenerRemove) {
        void* list = g_selListeners();
        if (list) g_listenerRemove(list, &g_selListener);
        g_selAdded = false;
    }

    if (g_eventToken && g_H && g_H->unsubscribe) {
        g_H->unsubscribe(g_eventToken);
        g_eventToken = 0;
    }

    // Restore stock Length Quantize value (if 25 -> 0 Quantize Link) and max (25 -> 24).
    if (void* ls = globalLengthSnap()) {
        int32_t curVal = *reinterpret_cast<const int32_t*>(static_cast<const char*>(ls) + kOffSnapValValue);
        if (curVal == kCuantifySnapIndex) {
            setLengthSnapInternal(ls, kQuantizeLinkIndex);
        }
        int32_t* maxPtr = reinterpret_cast<int32_t*>(static_cast<char*>(ls) + kOffSnapValMax);
        if (*maxPtr == kCuantifySnapIndex) {
            *maxPtr = kStockMaxSnapIndex;
        }
        if (g_H && g_H->log) {
            g_H->log(g_H, CU_LOG_INFO, "restored PLengthSnapValue stock max=%d value=%d",
                     *maxPtr, *reinterpret_cast<const int32_t*>(static_cast<const char*>(ls) + kOffSnapValValue));
        }
    }

    ghostForget();
    g_selSuppressor.clear();
    g_lastCapturedIds.clear();
    g_lastGroupSnapshot.clear();
    g_directSize.clear();
    g_loggedOversized = false;
}

void onHostEvent(void*, CuEvent ev)
{
    if (ev == CU_EVENT_PROJECT_CHANGED) {
        g_selSuppressor.clear();
        g_lastCapturedIds.clear();
        g_lastGroupSnapshot.clear();
        g_directSize.clear();
        g_loggedOversized = false;
    } else if (ev == CU_EVENT_SHUTDOWN) {
        deactivate();
    }
}

// The viewer vtable slots the v2 ghost calls, with the function each one must hold in 16.0.5.174 (read from the
// exe's own PKeyEditViewer vtable). Checked before any hook goes in, so a drifted layout leaves the mod inactive.
struct ExpectedSlot { size_t slot; uint32_t rva; const char* what; };
constexpr ExpectedSlot kViewerSlotRvas[] = {
    { 4,                         0x23F0700, "dtor" },
    { 33,                        0x35D0410, "UView::invalidRect" },
    { 44,                        0x21D73C0, "onMouseDown" },
    { 48,                        0x21D7560, "onMouseMove" },
    { 52,                        0x21D7420, "onMouseLeave" },
    { kVslotViewerGetTool,       0x364FDB0, "GViewer::getTool" },
    { kVslotViewerVZoom,         0x167FEB0, "getVZoom" },
    { kVslotViewerTimeScale,     0x2240650, "getTimeScale" },
    { kVslotViewerCtxAtPoint,    0x2DA8430, "contextAtPoint" },
    { 225,                       0x23F36F0, "drawEvents" },
    { kVslotViewerGetEventRect,  0x23F1020, "getEventRect" },
    { kVslotViewerHitTestEvent,  0x2DE0D20, "hitTestEvent" },
    { kVslotViewerSnapPos,       0x2DECBC0, "snapPos" },
    { kVslotViewerTransposeOffset, 0x2DE3E60, "transposeOffset" },
    { kVslotViewerGetInsLen,     0x21DB1C0, "getInsertLength" },
    { kVslotViewerYToPitchRaw,   0x23F6D10, "yToPitch" },
    { kVslotViewerYToPitchSnap,  0x23F6E30, "yToPitchSnapped" },
    { kVslotViewerPitchBottomY,  0x23F6C20, "pitchToBottomY" },
    { kVslotViewerAudition,      0x21D7E10, "audition" },
};

bool checkViewerSlotRvas(const void* vt, uintptr_t moduleBase)
{
    if (!vt || !moduleBase) return false;
    bool ok = true;
    for (const auto& e : kViewerSlotRvas) {
        uintptr_t fn = reinterpret_cast<uintptr_t>(reinterpret_cast<const void* const*>(vt)[e.slot]);
        if (fn != moduleBase + e.rva) {
            g_H->log(g_H, CU_LOG_ERROR, "PKeyEditViewer slot %zu (%s) is %p, expected RVA 0x%X", e.slot, e.what,
                     reinterpret_cast<void*>(fn), e.rva);
            ok = false;
        }
    }
    return ok;
}

// v3: MidiViewerAdapter (vt 0x43acd48) slot 14 must be the Acoustic Feedback test (thunk into 0x21D4980).
bool checkAdapterFeedbackSlot(const void* vt, uintptr_t moduleBase)
{
    if (!vt || !moduleBase) return false;
    uintptr_t fn = reinterpret_cast<uintptr_t>(reinterpret_cast<const void* const*>(vt)[kVslotAdapterFeedbackOn]);
    if (fn != moduleBase + 0x2164050u) {
        g_H->log(g_H, CU_LOG_ERROR, "MidiViewerAdapter slot %zu (editFeedback) is %p, expected RVA 0x2164050",
                 kVslotAdapterFeedbackOn, reinterpret_cast<void*>(fn));
        return false;
    }
    return true;
}

bool installHook(const char* symName, void* detour, void** orig)
{
    if (g_H->hookSymbol(g_H, symName, detour, orig) != 0) {
        g_H->log(g_H, CU_LOG_ERROR, "inactive: failed to hook %s", symName);
        return false;
    }
    return true;
}

} // namespace

extern "C" CU_EXPORT int CubaysModMain(const CuHost* host)
{
    if (!host || host->apiVersion < 1 ||
        host->structSize < offsetof(CuHost, hookSymbol) + sizeof(host->hookSymbol)) {
        return 1;
    }
    g_H = host;
    g_uiThreadId = GetCurrentThreadId();
    g_deactivated = false;
    refreshAndGetZhUi();

    // Refuse to patch any Cubase build whose struct offsets/vslots have not been verified.
    if (!host->hostVersion || std::strcmp(host->hostVersion, kVerifiedBuild) != 0) {
        g_H->log(g_H, CU_LOG_WARN,
                 "inactive: Cubase %s is not verified for cuantify (expected %s)",
                 host->hostVersion ? host->hostVersion : "(unknown)", kVerifiedBuild);
        return 1;
    }

    if (!host->resolve || !host->vtable || !host->hookSymbol) {
        g_H->log(g_H, CU_LOG_ERROR, "inactive: layer-3 internals API unavailable");
        return 1;
    }

    // 1. Resolve every required symbol before touching any state or installing hooks.
    static constexpr const char* kRequiredSyms[] = {
        "gMidiSetup",
        "PLengthSnapValue::toString",
        "PLengthSnapValue::setInt",
        "PLengthSnapValue::fromString",
        "PMidiViewer::getInsertLength",
        "PMidiLengthSnap::resolve",
        "PMidiViewer::getInsertVelocity",
        "MidiNoteInsertionManipulator::Adapter::run",
        "MidiNoteInsertionManipulator::onStart",
        "MidiNoteInsertionManipulator::onMove",
        "MidiNoteInsertionManipulator::onDragLength",
        "MidiNoteInsertionManipulator::insertNote",
        "PKeyEditViewer::onPaintMove",
        "PKeyEditViewer::doCurveManipulation",
        "PChordToolManipulator::run",
        "PChordToolManipulator::onDragLength",
        "PMidiSetup::writeProject",
        "PMidiSetup::writePrefs",
        "PMidiSetup::write",
        "PMidiSetup::readProject",
        "PMidiSetup::readPrefs",
        "PMidiSetup::read",
        "PMidiEditSettings::read",
        "EditStep::undo",
        "EditStep::redo",
        "MTimeView::postSelChange",
        "GSizeManipulator::endManipulation",
        "PDirectSizeEventManipulator::onDirectManipulation",
        "PTrimTool::applyTrim",
        "PVelocityManipulator::run",
        "PMidiControllerView::onPaintMove",
        "VelocityLane::setNoteVelocity",
        "PMidiControllerView::doCurveManipulation",
        "PScaleCurveManipulator::run",
        "MEventInfoController::update",
        "PListMatrixDef::update",
        "MLengthCommand::doIt",
        "MMidiCVerticalCommand::doIt",
        "FString::assign",
        "MEditContext::getActive",
        "MEditContext::partToProject",
        "MEditContext::projectToPart",
        "MSelection::listeners",
        "ListenerList::add",
        "ListenerList::remove",
        // v2 hover ghost + velocity source
        "PMidiViewer::onMouseMove",
        "PMidiViewer::onMouseLeave",
        "PMidiViewer::onMouseDown",
        "GViewer::setTool",
        "PKeyEditViewer::dtor",
        "PKeyEditViewer::drawEvents",
        "Binding::IntValue::setInt",
        "MTimeScale::pixelToTime",
        "MTimeScale::timeToPixel",
        "MTimePos::ctor",
        "MTimePos::dtor",
        "PMidiViewer::getEventColor",
        "MMidiNote::ctor",
        "GTK::Brush::ctor",
        "GTK::Pen::ctor",
        "GTK::PortDevice::fillRect",
        "GTK::PortDevice::frameRect",
        "GTK::PortDevice::getClip",
        "GTK::PortDevice::setClip",
        "gTransposeDisplayFlag",
        // v3 pitch lock + Alt ghost refresh
        "MidiNoteInsertionManipulator::computePitch",
        "GViewer::onKeyDown",
        "GViewer::onKeyUp",
    };

    size_t resolvedCount = 0;
    std::string missing;
    for (const char* name : kRequiredSyms) {
        if (host->resolve(name) != nullptr) {
            ++resolvedCount;
        } else {
            if (!missing.empty()) missing += ", ";
            missing += name;
        }
    }
    if (!missing.empty()) {
        g_H->log(g_H, CU_LOG_ERROR, "inactive: %zu/%zu symbols resolved; missing: %s",
                 resolvedCount, std::size(kRequiredSyms), missing.c_str());
        return 1;
    }
    g_H->log(g_H, CU_LOG_INFO, "symbols resolved: %zu/%zu", resolvedCount, std::size(kRequiredSyms));

    g_midiSetupPtr   = reinterpret_cast<void* const*>(host->resolve("gMidiSetup"));
    g_insertNote     = reinterpret_cast<InsertNoteFn>(host->resolve("MidiNoteInsertionManipulator::insertNote"));
    g_fstringAssign  = reinterpret_cast<FStringAssignFn>(host->resolve("FString::assign"));
    g_getActiveCtx   = reinterpret_cast<GetActiveCtxFn>(host->resolve("MEditContext::getActive"));
    g_partToProject  = reinterpret_cast<TimeConvCtxFn>(host->resolve("MEditContext::partToProject"));
    g_projectToPart  = reinterpret_cast<TimeConvCtxFn>(host->resolve("MEditContext::projectToPart"));
    g_selListeners   = reinterpret_cast<SelListenersFn>(host->resolve("MSelection::listeners"));
    g_listenerAdd    = reinterpret_cast<ListenerListFn>(host->resolve("ListenerList::add"));
    g_listenerRemove = reinterpret_cast<ListenerListFn>(host->resolve("ListenerList::remove"));
    g_pixelToTime    = reinterpret_cast<PixelToTimeFn>(host->resolve("MTimeScale::pixelToTime"));
    g_timeToPixel    = reinterpret_cast<TimeToPixelFn>(host->resolve("MTimeScale::timeToPixel"));
    g_timePosCtor    = reinterpret_cast<TimePosCtorFn>(host->resolve("MTimePos::ctor"));
    g_timePosDtor    = reinterpret_cast<TimePosDtorFn>(host->resolve("MTimePos::dtor"));
    g_getEventColor  = reinterpret_cast<GetEventColorFn>(host->resolve("PMidiViewer::getEventColor"));
    g_noteCtor       = reinterpret_cast<NoteCtorFn>(host->resolve("MMidiNote::ctor"));
    g_brushCtor      = reinterpret_cast<BrushCtorFn>(host->resolve("GTK::Brush::ctor"));
    g_penCtor        = reinterpret_cast<PenCtorFn>(host->resolve("GTK::Pen::ctor"));
    g_fillRect       = reinterpret_cast<DrawRectFn>(host->resolve("GTK::PortDevice::fillRect"));
    g_frameRect      = reinterpret_cast<DrawRectFn>(host->resolve("GTK::PortDevice::frameRect"));
    g_getClipRect    = reinterpret_cast<DrawRectFn>(host->resolve("GTK::PortDevice::getClip"));
    g_setClipRect    = reinterpret_cast<DrawRectFn>(host->resolve("GTK::PortDevice::setClip"));
    g_transposeFlagPtr = static_cast<const uint8_t*>(host->resolve("gTransposeDisplayFlag"));

    // 2. Verify RTTI vtables and every vtable slot invoked by this mod (L5).
    const void* vtSnapVal    = host->vtable(".?AVPLengthSnapValue@Steinberg@@", 0);
    const void* vtKeyViewer  = host->vtable(".?AVPKeyEditViewer@Steinberg@@", 0);
    const void* vtKeyHolder  = host->vtable(".?AVPKeyEditViewer@Steinberg@@", static_cast<uint32_t>(kOffViewerEditCtxHolder));
    const void* vtListHolder = host->vtable(".?AVPNewListViewer@Steinberg@@", static_cast<uint32_t>(kOffViewerEditCtxHolder));
    const void* vtMidiView   = host->vtable(".?AVPMidiViewer@Steinberg@@", 0);
    const void* vtCtrlView   = host->vtable(".?AVPMidiControllerView@Steinberg@@", 0);
    const void* vtCurveTool  = host->vtable(".?AVPCurveTool@Steinberg@@", 0);
    const void* vtSnaLayer   = host->vtable(".?AVPSNAEditLayer@Steinberg@@", 0x18);
    const void* vtDirectSize = host->vtable(".?AVPDirectSizeEventManipulator@Steinberg@@", 0);
    const void* vtNote       = host->vtable(".?AVMMidiNote@Steinberg@@", 0);
    const void* vtNotePitch  = host->vtable(".?AVMMidiNote@Steinberg@@", static_cast<uint32_t>(kOffNotePitchSubobj));
    const void* vtPart       = host->vtable(".?AVMMidiPart@Steinberg@@", 0);
    const void* vtSel        = host->vtable(".?AVMMidiEventSelection@Steinberg@@", 0);
    const void* vtInsertCmd  = host->vtable(".?AVMInsertCommand@Steinberg@@", 0);
    const void* vtDList      = host->vtable(".?AVCmDLinkedList@Steinberg@@", 0);
    const void* vtCtx        = host->vtable(".?AVMEditContext@Steinberg@@", 0);
    const void* vtCtxConv    = host->vtable(".?AVMEditContext@Steinberg@@", static_cast<uint32_t>(kOffCtxTimeConvEmbedded));
    const void* vtViewAdapter = host->vtable(".?AVMidiViewerAdapter@Steinberg@@", 0);

    if (!checkVtableSlot(vtSnapVal,    kVslotIsTypeOf,          "PLengthSnapValue") ||
        !checkVtableSlot(vtSnapVal,    kVslotChanged,           "PLengthSnapValue") ||
        !checkVtableSlot(vtSnapVal,    kVslotValueSetInt,       "PLengthSnapValue") ||
        !checkVtableSlot(vtSnapVal,    kVslotValueGetInt,       "PLengthSnapValue") ||
        !checkVtableSlot(vtSnapVal,    kVslotValueGetMin,       "PLengthSnapValue") ||
        !checkVtableSlot(vtSnapVal,    kVslotValueGetMax,       "PLengthSnapValue") ||
        !checkVtableSlot(vtKeyViewer,  kVslotViewerGetSel,      "PKeyEditViewer") ||
        !checkVtableSlot(vtKeyViewer,  kVslotViewerPostSelChg,  "PKeyEditViewer") ||
        !checkVtableSlot(vtKeyViewer,  kVslotViewerHitTest,     "PKeyEditViewer") ||
        !checkVtableSlot(vtKeyViewer,  kVslotViewerGetInsLen,   "PKeyEditViewer") ||
        !checkVtableSlot(vtKeyHolder,  kVslotHolderGetEventCtx, "PKeyEditViewer+0x138") ||
        !checkVtableSlot(vtListHolder, kVslotHolderGetEventCtx, "PNewListViewer+0x138") ||
        !checkVtableSlot(vtMidiView,   kVslotIsTypeOf,          "PMidiViewer") ||
        !checkVtableSlot(vtMidiView,   kVslotViewerHitTest,     "PMidiViewer") ||
        !checkVtableSlot(vtCtrlView,   kVslotIsTypeOf,          "PMidiControllerView") ||
        !checkVtableSlot(vtCurveTool,  kVslotIsTypeOf,          "PCurveTool") ||
        !checkVtableSlot(vtSnaLayer,   kVslotSnaIsActive,       "PSNAEditLayer+0x18") ||
        !checkVtableSlot(vtDirectSize, kVslotManipPhase,        "PDirectSizeEventManipulator") ||
        !checkVtableSlot(vtNote,       kVslotNoteSetStart,      "MMidiNote") ||
        !checkVtableSlot(vtNote,       kVslotNoteGetStart,      "MMidiNote") ||
        !checkVtableSlot(vtNote,       kVslotNoteSetLength,     "MMidiNote") ||
        !checkVtableSlot(vtNote,       kVslotNoteGetLength,     "MMidiNote") ||
        !checkVtableSlot(vtNote,       kVslotNoteIsSelected,    "MMidiNote") ||
        !checkVtableSlot(vtNote,       kVslotNoteGetVelocity,   "MMidiNote") ||
        !checkVtableSlot(vtNote,       kVslotNoteSetVelocity,   "MMidiNote") ||
        !checkVtableSlot(vtNotePitch,  kVslotPitchGet,          "MMidiNote+0xA0") ||
        !checkVtableSlot(vtNotePitch,  kVslotPitchSet,          "MMidiNote+0xA0") ||
        !checkVtableSlot(vtPart,       kVslotChanged,           "MMidiPart") ||
        !checkVtableSlot(vtPart,       kVslotPartNotifyEvent,   "MMidiPart") ||
        !checkVtableSlot(vtPart,       kVslotPartGetTimebase,   "MMidiPart") ||
        !checkVtableSlot(vtSel,        kVslotSelCount,          "MMidiEventSelection") ||
        !checkVtableSlot(vtSel,        kVslotSelListCount,      "MMidiEventSelection") ||
        !checkVtableSlot(vtSel,        kVslotSelAdd,            "MMidiEventSelection") ||
        !checkVtableSlot(vtSel,        kVslotSelRemove,         "MMidiEventSelection") ||
        !checkVtableSlot(vtSel,        kVslotSelAt,             "MMidiEventSelection") ||
        !checkVtableSlot(vtSel,        kVslotSelMode,           "MMidiEventSelection") ||
        !checkVtableSlot(vtInsertCmd,  kVslotAddRef,            "MInsertCommand") ||
        !checkVtableSlot(vtInsertCmd,  kVslotRelease,           "MInsertCommand") ||
        !checkVtableSlot(vtInsertCmd,  kVslotCmdDoIt,           "MInsertCommand") ||
        !checkVtableSlot(vtInsertCmd,  kVslotCmdUndoIt,         "MInsertCommand") ||
        !checkVtableSlot(vtInsertCmd,  kVslotCmdSetState,       "MInsertCommand") ||
        !checkVtableSlot(vtDList,      kVslotSelListCount,      "CmDLinkedList") ||
        !checkVtableSlot(vtDList,      kVslotSelAdd,            "CmDLinkedList") ||
        !checkVtableSlot(vtDList,      kVslotSelRemove,         "CmDLinkedList") ||
        !checkVtableSlot(vtDList,      kVslotSelAt,             "CmDLinkedList") ||
        !checkVtableSlot(vtCtx,        kVslotCtxGetPart,        "MEditContext") ||
        !checkVtableSlot(vtCtxConv,    kVslotTimeConvSecToTicks,"MEditContext+0xE0") ||
        !checkVtableSlot(vtCtxConv,    kVslotTimeConvTicksToSec,"MEditContext+0xE0") ||
        !checkVtableSlot(vtViewAdapter, kVslotAdapterFeedbackOn, "MidiViewerAdapter")) {
        g_H->log(g_H, CU_LOG_ERROR, "inactive: vtable layout check failed");
        return 1;
    }

    // 2b. v2: the viewer slots the ghost calls hold exactly the functions the RE was done on.
    //     Module base = a resolved function address minus its known RVA (this build is pinned above).
    uintptr_t moduleBase = reinterpret_cast<uintptr_t>(host->resolve("PMidiViewer::getInsertLength")) - 0x21DB1C0u;
    if (!checkViewerSlotRvas(vtKeyViewer, moduleBase)) {
        g_H->log(g_H, CU_LOG_ERROR, "inactive: viewer slot layout check failed");
        return 1;
    }
    if (!checkAdapterFeedbackSlot(vtViewAdapter, moduleBase)) {
        g_H->log(g_H, CU_LOG_ERROR, "inactive: adapter slot layout check failed");
        return 1;
    }
    g_H->log(g_H, CU_LOG_INFO,
             "chord audition slots verified: PKeyEditViewer slot %zu = audition (RVA 0x21D7E10), MidiViewerAdapter slot %zu = Acoustic Feedback (RVA 0x2164050)",
             kVslotViewerAudition, kVslotAdapterFeedbackOn);

    // 3. Verify PMidiSetup and its global PLengthSnapValue exist (guaranteed after FInit(99)).
    void* lengthSnap = globalLengthSnap();
    if (!lengthSnap || !isTypeOf(lengthSnap, "PLengthSnapValue")) {
        g_H->log(g_H, CU_LOG_ERROR, "inactive: global PMidiSetup->lengthSnap unavailable (%p)", lengthSnap);
        return 1;
    }
    int32_t curMax = *reinterpret_cast<const int32_t*>(static_cast<const char*>(lengthSnap) + kOffSnapValMax);
    if (curMax != kStockMaxSnapIndex && curMax != kCuantifySnapIndex) {
        g_H->log(g_H, CU_LOG_ERROR, "inactive: unexpected PLengthSnapValue max=%d (expected 24)", curMax);
        return 1;
    }

    // 4. Read the user settings (declared in mod.json; re-read at use time afterwards).
    loadSettings();

    // 4b. v2: build the scratch note once and prove its setters round-trip (a failure only switches the ghost off).
    ghostSelfCheck();

    // 5. Install all 46 hooks (inactive until g_active is set).
    if (!installHook("PLengthSnapValue::toString",                        reinterpret_cast<void*>(&hkToString),          reinterpret_cast<void**>(&g_origToString))      ||
        !installHook("PLengthSnapValue::setInt",                          reinterpret_cast<void*>(&hkSetInt),            reinterpret_cast<void**>(&g_origSetInt))        ||
        !installHook("PLengthSnapValue::fromString",                      reinterpret_cast<void*>(&hkFromString),        reinterpret_cast<void**>(&g_origFromString))    ||
        !installHook("PMidiViewer::getInsertLength",                      reinterpret_cast<void*>(&hkGetInsertLength),   reinterpret_cast<void**>(&g_origGetInsLen))     ||
        !installHook("PMidiLengthSnap::resolve",                          reinterpret_cast<void*>(&hkResolve),           reinterpret_cast<void**>(&g_origResolve))       ||
        !installHook("PMidiViewer::getInsertVelocity",                    reinterpret_cast<void*>(&hkGetInsertVelocity), reinterpret_cast<void**>(&g_origGetInsVel))     ||
        !installHook("MidiNoteInsertionManipulator::Adapter::run",        reinterpret_cast<void*>(&hkAdapterRun),        reinterpret_cast<void**>(&g_origAdapterRun))    ||
        !installHook("MidiNoteInsertionManipulator::onStart",             reinterpret_cast<void*>(&hkOnStart),           reinterpret_cast<void**>(&g_origOnStart))       ||
        !installHook("MidiNoteInsertionManipulator::onMove",              reinterpret_cast<void*>(&hkOnMove),            reinterpret_cast<void**>(&g_origOnMove))        ||
        !installHook("MidiNoteInsertionManipulator::onDragLength",        reinterpret_cast<void*>(&hkOnDragLength),      reinterpret_cast<void**>(&g_origOnDragLen))     ||
        !installHook("PKeyEditViewer::onPaintMove",                       reinterpret_cast<void*>(&hkPaintMove),         reinterpret_cast<void**>(&g_origPaintMove))     ||
        !installHook("PKeyEditViewer::doCurveManipulation",               reinterpret_cast<void*>(&hkDoCurve),           reinterpret_cast<void**>(&g_origDoCurve))       ||
        !installHook("PChordToolManipulator::run",                        reinterpret_cast<void*>(&hkChordRun),          reinterpret_cast<void**>(&g_origChordRun))      ||
        !installHook("PChordToolManipulator::onDragLength",               reinterpret_cast<void*>(&hkChordDragLength),   reinterpret_cast<void**>(&g_origChordDrag))     ||
        !installHook("PMidiSetup::writeProject",                          reinterpret_cast<void*>(&hkWriteProject),      reinterpret_cast<void**>(&g_origWriteProj))     ||
        !installHook("PMidiSetup::writePrefs",                            reinterpret_cast<void*>(&hkWritePrefs),        reinterpret_cast<void**>(&g_origWritePrefs))    ||
        !installHook("PMidiSetup::write",                                 reinterpret_cast<void*>(&hkWriteArchive),      reinterpret_cast<void**>(&g_origWriteArch))     ||
        !installHook("PMidiSetup::readProject",                           reinterpret_cast<void*>(&hkReadProject),       reinterpret_cast<void**>(&g_origReadProj))      ||
        !installHook("PMidiSetup::readPrefs",                             reinterpret_cast<void*>(&hkReadPrefs),         reinterpret_cast<void**>(&g_origReadPrefs))     ||
        !installHook("PMidiSetup::read",                                  reinterpret_cast<void*>(&hkReadArchive),       reinterpret_cast<void**>(&g_origReadArch))      ||
        !installHook("PMidiEditSettings::read",                           reinterpret_cast<void*>(&hkReadEditSettings),  reinterpret_cast<void**>(&g_origReadEditSet))   ||
        !installHook("EditStep::undo",                                    reinterpret_cast<void*>(&hkEditStepUndo),      reinterpret_cast<void**>(&g_origStepUndo))      ||
        !installHook("EditStep::redo",                                    reinterpret_cast<void*>(&hkEditStepRedo),      reinterpret_cast<void**>(&g_origStepRedo))      ||
        !installHook("MTimeView::postSelChange",                          reinterpret_cast<void*>(&hkPostSelChange),     reinterpret_cast<void**>(&g_origPostSelChg))    ||
        !installHook("GSizeManipulator::endManipulation",                 reinterpret_cast<void*>(&hkSizeEndManip),      reinterpret_cast<void**>(&g_origSizeEnd))       ||
        !installHook("PDirectSizeEventManipulator::onDirectManipulation", reinterpret_cast<void*>(&hkDirectSizeManip),   reinterpret_cast<void**>(&g_origDirectSize))    ||
        !installHook("PTrimTool::applyTrim",                              reinterpret_cast<void*>(&hkTrimApply),         reinterpret_cast<void**>(&g_origTrimApply))     ||
        !installHook("PVelocityManipulator::run",                         reinterpret_cast<void*>(&hkVelManipRun),       reinterpret_cast<void**>(&g_origVelManipRun))   ||
        !installHook("PMidiControllerView::onPaintMove",                  reinterpret_cast<void*>(&hkCtrlPaintMove),     reinterpret_cast<void**>(&g_origCtrlPaintMove)) ||
        !installHook("VelocityLane::setNoteVelocity",                     reinterpret_cast<void*>(&hkVelLaneSetNote),    reinterpret_cast<void**>(&g_origVelLaneSet))    ||
        !installHook("PMidiControllerView::doCurveManipulation",          reinterpret_cast<void*>(&hkCtrlDoCurve),       reinterpret_cast<void**>(&g_origCtrlDoCurve))   ||
        !installHook("PScaleCurveManipulator::run",                       reinterpret_cast<void*>(&hkScaleCurveRun),     reinterpret_cast<void**>(&g_origScaleCurveRun)) ||
        !installHook("MEventInfoController::update",                      reinterpret_cast<void*>(&hkInfoCtrlUpdate),    reinterpret_cast<void**>(&g_origInfoUpdate))    ||
        !installHook("PListMatrixDef::update",                            reinterpret_cast<void*>(&hkListValUpdate),     reinterpret_cast<void**>(&g_origListUpdate))    ||
        !installHook("MLengthCommand::doIt",                              reinterpret_cast<void*>(&hkLengthCmdDoIt),     reinterpret_cast<void**>(&g_origLenCmdDoIt))    ||
        !installHook("MMidiCVerticalCommand::doIt",                       reinterpret_cast<void*>(&hkVertCmdDoIt),       reinterpret_cast<void**>(&g_origVertCmdDoIt))   ||
        !installHook("PMidiViewer::onMouseMove",                          reinterpret_cast<void*>(&hkMouseMove),         reinterpret_cast<void**>(&g_origMouseMove))     ||
        !installHook("PMidiViewer::onMouseLeave",                         reinterpret_cast<void*>(&hkMouseLeave),        reinterpret_cast<void**>(&g_origMouseLeave))    ||
        !installHook("PMidiViewer::onMouseDown",                          reinterpret_cast<void*>(&hkMouseDown),         reinterpret_cast<void**>(&g_origMouseDown))     ||
        !installHook("GViewer::setTool",                                  reinterpret_cast<void*>(&hkSetTool),           reinterpret_cast<void**>(&g_origSetTool))       ||
        !installHook("PKeyEditViewer::dtor",                              reinterpret_cast<void*>(&hkViewerDtor),        reinterpret_cast<void**>(&g_origViewerDtor))    ||
        !installHook("PKeyEditViewer::drawEvents",                        reinterpret_cast<void*>(&hkDrawEvents),        reinterpret_cast<void**>(&g_origDrawEvents))    ||
        !installHook("Binding::IntValue::setInt",                         reinterpret_cast<void*>(&hkIntValueSetInt),    reinterpret_cast<void**>(&g_origIntSetInt))    ||
        !installHook("MidiNoteInsertionManipulator::computePitch",        reinterpret_cast<void*>(&hkComputePitch),      reinterpret_cast<void**>(&g_origComputePitch))  ||
        !installHook("GViewer::onKeyDown",                                reinterpret_cast<void*>(&hkViewerKeyDown),     reinterpret_cast<void**>(&g_origKeyDown))       ||
        !installHook("GViewer::onKeyUp",                                  reinterpret_cast<void*>(&hkViewerKeyUp),       reinterpret_cast<void**>(&g_origKeyUp))) {
        return 1;
    }
    g_H->log(g_H, CU_LOG_INFO, "hooks installed: 46/46");

    // 6. Subscribe to MSelection::ChangeEvent and Cubays lifecycle events.
    if (void* list = g_selListeners()) {
        g_selAdded = g_listenerAdd(list, &g_selListener) != 0;
    }
    if (!g_selAdded) {
        g_H->log(g_H, CU_LOG_WARN, "MSelection::ChangeEvent listener registration failed");
    }
    if (host->subscribe) {
        g_eventToken = host->subscribe(host, &onHostEvent, nullptr);
    }

    // 7. Activate and raise global PLengthSnapValue max 24 -> 25 (Drum Editor untouched).
    g_active.store(true, std::memory_order_release);
    int32_t* maxPtr = reinterpret_cast<int32_t*>(static_cast<char*>(lengthSnap) + kOffSnapValMax);
    *maxPtr = kCuantifySnapIndex;
    g_H->log(g_H, CU_LOG_INFO, "raised global PLengthSnapValue max %d -> %d (lengthSnap=%p, curVal=%d)",
             curMax, *maxPtr, lengthSnap,
             *reinterpret_cast<const int32_t*>(static_cast<const char*>(lengthSnap) + kOffSnapValValue));

    logToolbarVelocityBox();

    // The pitch lock's key command (declared in mod.json). An older core has no commandSetHandler: the lock is then unavailable.
    if (!CU_HOST_HAS_FN(host, commandSetHandler)) {
        g_H->log(g_H, CU_LOG_WARN, "key command unavailable: this core has no commandSetHandler; the pitch lock cannot be toggled");
    } else if (host->commandSetHandler(host, "togglePitchLock", &onPitchLockCommand, nullptr) == 0) {
        g_H->log(g_H, CU_LOG_WARN, "key command togglePitchLock is not declared in mod.json; the pitch lock cannot be toggled");
    } else {
        g_commandSet = true;
        g_H->log(g_H, CU_LOG_INFO, "key command registered: togglePitchLock");
    }

    // 8. Restore saved Cuantify selection if enabled in settings.
    if (g_settings.selected) {
        setLengthSnapInternal(lengthSnap, kCuantifySnapIndex);
        g_H->log(g_H, CU_LOG_INFO, "restored saved Cuantify selection (index 25)");
    }

    g_H->log(g_H, CU_LOG_INFO,
             "active on Cubase %s (velocitySource=%s, ghost=%s, dragThresholdPx=%d, groupTemplate=%s, doubleClickFollows=%s, ghostOtherValues=%s, selected=%s)",
             host->hostVersion,
             velocitySourceName(g_settings.velocitySource),
             g_settings.ghost ? "true" : "false",
             g_settings.dragThresholdPx,
             g_settings.groupTemplate ? "true" : "false",
             g_settings.doubleClickFollows ? "true" : "false",
             g_settings.ghostOtherValues ? "true" : "false",
             g_settings.selected ? "true" : "false");
    return 0;
}

extern "C" CU_EXPORT void CubaysModExit(void)
{
    deactivate();
}
