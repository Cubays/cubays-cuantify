// Cuantify's Cubase touchpoints (adapter-internal): the values the adapter units use and the table that lists them.
//
// Only files in src/cubase/ include this header. Every number below is one row of kTouchpoints (touchpoints.cpp), which
// gives its id, kind, anchor rung, the adapter function that uses it and the build it was verified on. The values are
// for Cubase Pro 16.0.10.208 (the only build in mod.json "cubase"); init() refuses any other build before it reads one.
#pragma once

#include <cstddef>
#include <cstdint>

namespace cuantify::cubase::tp {

constexpr const char* kVerifiedBuild = "16.0.10.208";
// The one-line reason of MODS.md's private-touchpoint exception, carried by every row.
constexpr const char* kReason = "coarse split, batch 2 (owner 2026-12-18); core service later if shared";

// --- vtable slots (Cubase Pro 16.0.10.208) ---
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
constexpr size_t kVslotHolderGetSel          = 20;   // +0xA0  MEditUnit (view + 0x138, the Score's controller + 0x20): the view's selection or null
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

// 1.2.1 note names on the ghost
constexpr size_t kVslotStringText            = 3;    // +0x18  FString: const char16_t* of its text
constexpr size_t kVslotSchemeFont            = 29;   // +0xE8  UScheme::font(int32_t index) -> UFont* (borrowed)

// 1.2.2 group stamp follows Snap Pitch Editing: PKeyEditViewer slots (checked against their RVAs at start; a miss switches only this off)
constexpr size_t kVslotViewerScaleSnapOn     = 274;  // +0x890 () -> uint8: Snap Pitch Editing of the project's Scale Assistant is on
constexpr size_t kVslotViewerScaleSnapPitch  = 275;  // +0x898 (int32* pitch already moved, double project time, int32 delta, uint8 prefer down) -> uint8

// 1.2.2 Range Selection tool limited to pitches (range_tool.cpp; checked by its own start(), a miss switches only that part off)
constexpr size_t kVslotRangeStale            = 45;   // +0x168 PRangeSelection: the events it holds must be counted again
constexpr size_t kVslotListClear             = 32;   // +0x100 CmLinkedList::removeAll() (releases owned items)
constexpr size_t kVslotFilterDelete          = 0;    // +0x00  MEventFilter: deleting destructor (flags)
constexpr size_t kVslotFilterAccept          = 1;    // +0x08  MEventFilter: accept(MEvent*) -> uint8_t
constexpr size_t kVslotRangeEvents           = 39;   // +0x138 PRangeSelection: new iterator over the events it holds
constexpr size_t kVslotViewerSnapManip       = 188;  // +0x5E0 view: snaps a time for a drag (MTimePos*, int32 y, manipulator, int32 0) -> uint8_t
constexpr size_t kVslotListIterDelete        = 0;    // +0x00  iterator of a linked list: deleting destructor (flags)
constexpr size_t kVslotListIterDone          = 1;    // +0x08  () -> uint8_t
constexpr size_t kVslotListIterNext          = 2;    // +0x10  () -> the item, and one step on
constexpr size_t kVslotFilterCount           = 2;    // +0x10  (MEventMacroOrFilter + 8)::count() -> int32_t
constexpr size_t kVslotFilterAt              = 10;   // +0x50  (MEventMacroOrFilter + 8)::at(int32_t) -> MEventFilter**
constexpr size_t kVslotIteratorFilter        = 40;   // +0x140 event iterator of an edit: getFilter()
constexpr size_t kVslotArgsObject            = 1;    // +0x08  (message + 0x18)::getObject(const char* name)

// PKeyEditViewer slots of the ghost hooks that are checked against their RVAs only (not called by slot).
constexpr size_t kVslotViewerDtor            = 4;
constexpr size_t kVslotViewerOnMouseDown     = 44;
constexpr size_t kVslotViewerOnMouseMove     = 48;
constexpr size_t kVslotViewerOnMouseLeave    = 52;
constexpr size_t kVslotViewerDrawEvents      = 225;

// --- field offsets (Cubase Pro 16.0.10.208) ---
constexpr size_t kOffSetupLengthSnap         = 0xC8;  // PMidiSetup -> PLengthSnapValue*
constexpr size_t kOffSnapValIValueSubobj     = 0x10;  // PLengthSnapValue -> IValue subobject (fromString self)
constexpr size_t kOffSnapValFlags            = 0x20;  // PLengthSnapValue::flags (bit 0x800 = suppress notify / menu enum)
constexpr size_t kOffSnapValValue            = 0x40;  // PLengthSnapValue::value (int32_t)
constexpr size_t kOffSnapValMax              = 0x48;  // PLengthSnapValue::max (int32_t)
constexpr size_t kOffLengthSnapIdx           = 0x10;  // PMidiLengthSnap::value (int16_t)

constexpr size_t kOffViewerActiveTool        = 0x50;  // PKeyEditViewer::activeTool (GTool*)
constexpr size_t kOffViewerFlags             = 0x60;  // PMidiViewer::flags (uint32; 0x200000 = transpose display)
constexpr uint32_t kViewerFlagInPlace        = 0x100000u; // PMidiViewer::flags bit: the range is painted through the view around it (In-Place Editor)
constexpr uint32_t kViewerFlagTranspose      = 0x200000u; // PMidiViewer::flags bit: the viewer shows transposed pitches
constexpr size_t kOffViewerEditCtxHolder     = 0x138; // PMidiViewer + 0x138 -> embedded MEditContext holder subobject
constexpr size_t kOffViewerCtxList           = 0x140; // PMidiViewer + 0x140 -> embedded edit-context list subobject (count = vslot 26)
constexpr size_t kOffViewerChainAudition     = 0x454; // PMidiViewer::chainAudition (uint8_t): 1 = audition() adds to the held list (stopped by gesture end)
constexpr size_t kOffViewerFoldModel         = 0x5B8; // PKeyEditViewer::foldedKeyboardModel (nullable)
constexpr size_t kOffFoldModelActive         = 0x18;  // FoldedKeyboardModel::activeFlag (int32, != 0 = folded)
constexpr size_t kOffPortDevPhysical         = 0x30;  // GTK::PortDevice -> PhysicalDevice* (virtual base at +8 + vbtable[2])
constexpr size_t kOffPhysVbtable             = 0x08;  // PhysicalDevice -> vbtable*; the virtual base sits at +8 + vbtable[+8]
constexpr size_t kOffVbtableBase             = 0x08;  // vbtable entry 2: offset of the virtual base from the vbtable pointer
constexpr size_t kOffPortDevDraw             = 0x88;  // GTK::PortDevice + 0x88 -> drawing subobject (fillRect / frameRect)
constexpr size_t kOffViewerEventImage        = 0x1A8; // MEventViewer -> KeyAndDrumViewerEventImage* (Cubase's own note painter)
constexpr size_t kOffEventImageStyle         = 0x144; // KeyAndDrumViewerEventImage::noteStyle (uint32; < 2 = rectangular notes, vslot 97)
constexpr uint32_t kEventImageRectStyles     = 2;     // noteStyle values below this draw rectangular notes
constexpr uint32_t kEventImageNamedStyle     = 1;     // the one noteStyle whose notes carry their name (0x2130220)
constexpr size_t kStringBytes                = 0x18;  // sizeof(FString)
constexpr size_t kUFontBytes                 = 0x48;  // sizeof(UFont)
constexpr size_t kOffUFontDrawFont           = 0x10;  // UFont -> draw font: the this of setFont's font / measureText / destroyFont; float size at its +0
constexpr size_t kOffUFontOwnColor           = 0x18;  // UFont: int32 Cubase sets to 1 with the colour (meaning not read)
constexpr size_t kOffUFontColor              = 0x1C;  // UFont: GtkColor16 of the text
constexpr int32_t kNoteNameFontIndex         = 2;     // UScheme font of the note names
constexpr uint32_t kDrawTextLeft             = 1;     // drawText alignment: left, vertically centred
constexpr size_t kOffUColorValue             = 0x10;  // UColor -> GtkColor16 {r, g, b, a} (4 x uint16)
constexpr size_t kOffTimePosValue            = 0x10;  // MTimePos -> double value
constexpr size_t kOffSetupInsertVelocity     = 0xC0;  // PMidiSetup -> Binding::IntValue* (toolbar Insert Velocity box)
constexpr size_t kOffIntValueValue           = 0x40;  // Binding::IntValue::value (int32)
constexpr size_t kScratchNoteBytes           = 0x108; // sizeof(MMidiNote) (MidiNoteInsertionManipulator::insertNote allocates 0x108)
constexpr size_t kTimePosBytes               = 0x60;  // room for a MTimePos (Cubase uses 0x40-0x48)
constexpr size_t kBrushBytes                 = 0x20;  // room for a GTK::Brush on the stack
constexpr size_t kPenBytes                   = 0x40;  // room for a GTK::Pen on the stack
constexpr size_t kOffViewerSnaLayer          = 0x458; // PKeyEditViewer::snaEditLayer (ISNAEditLayer*)
constexpr size_t kOffViewerLengthSnap        = 0x468; // PMidiViewer -> PMidiLengthSnap*
constexpr size_t kOffCurveToolMode           = 0x50;  // PCurveTool::mode (int32_t: 1 = Paint)

constexpr size_t kOffCtrlViewMidiViewer      = 0x3C8; // PMidiControllerView -> paired PMidiViewer*
constexpr size_t kOffCtrlViewMode            = 0x480; // PMidiControllerView::mode (int32_t: 0 = Velocity)

constexpr size_t kOffCtxTimebase             = 0x58;  // MEditContext::timebase (int32_t: 0 musical, != 0 linear)
constexpr size_t kOffCtxPartOrigin           = 0x80;  // MEditContext::partOrigin (double in ctx timebase; 0x2730F30)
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
constexpr uint16_t kListOwnRefCounted        = 2;     // CmDLinkedList ownership mode: add() takes its own reference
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

constexpr size_t kOffViewerRangeFilter       = 0x3C0; // PMidiViewer -> MEventMacroOrFilter*: the events of its range
constexpr size_t kOffFilterList              = 0x08;  // MEventMacroOrFilter -> embedded array of MEventFilter*
constexpr size_t kOffClassFilterName         = 0x08;  // MEventClassFilter -> const char* class name
constexpr size_t kOffScoreEventType          = 0xA8;  // MScoreEvent: uint8, its kind
constexpr uint8_t kScoreEventLyric           = 0x3E;  // MScoreEvent kind: a lyric
constexpr size_t kOffRangeState              = 0x10;  // PRangeSelection: int32, 1 = empty, 2 = a span
constexpr size_t kOffRangeView               = 0x20;  // PRangeSelection -> its view, as the sub-object at view + 0x38
constexpr size_t kOffViewSubobj              = 0x38;  // see kOffRangeView
constexpr size_t kOffRangeStart              = 0x38;  // PRangeSelection: start (MTimePos at 0x28, its value)
constexpr size_t kOffRangeEnd                = 0x68;  // PRangeSelection: end (MTimePos at 0x58, its value)
constexpr size_t kOffRangeRowProvider        = 0x88;  // PRangeSelection -> track rows (null in a MIDI editor)
constexpr size_t kOffManipPhase              = 0x60;  // GManipulator: int32, 1 = down, 2 = the button is held, 3 = up
constexpr int32_t kManipPhaseUp              = 3;     // see kOffManipPhase
constexpr size_t kOffManipFrom               = 0xA8;  // PRangeSelectManipulator: pressed time, snapped (MTimePos)
constexpr size_t kOffManipTo                 = 0xD8;  // PRangeSelectManipulator: time of the pointer (MTimePos); free while start and end are held
constexpr size_t kOffDisplaysNotes           = 0x08;  // MidiRangeDisplays: uint8, the note display is in the range (0x10: the lanes, by index)
constexpr size_t kOffManipMode               = 0x110; // PRangeSelectManipulator: mode bits
constexpr uint32_t kManipExtend              = 1;     // mode bit: the range that is there is changed, not replaced
constexpr uint32_t kManipKeepSpan            = 3;     // extend, and leave start and end alone
constexpr size_t kRangeManipBytes            = 0x120; // sizeof(PRangeSelectManipulator)
constexpr size_t kOffToolOptions             = 0x28;  // GTool -> embedded CmLinkedList of its options
constexpr size_t kOffToolValue               = 0x50;  // GTool: int32, value of the chosen option
constexpr size_t kOffToolHover               = 0x68;  // PRangeSelectTool: uint32, what the pointer is over
constexpr uint32_t kToolHoverEdge            = 8;     // hover bit: the start or end of the range
constexpr size_t kOffMessageArgs             = 0x18;  // GUI message -> its arguments

// The MSelection::ChangeEvent listener the mod builds (ITChangeListener<MSelection::ChangeEvent>; the list calls vt[0]).
constexpr size_t kOffChangeEventSender       = 0x00;  // MSelection::ChangeEvent::sender (FObject*: the view whose selection changed)
constexpr size_t kVslotSelListenerOnChange   = 0;     // listener onChange(this, const ChangeEvent*)
constexpr size_t kSelListenerVtSlots         = 8;     // vtable entries the mod provides (1-7 are no-ops)

// Verified 24-byte layout of Steinberg::PMidiLengthSnap (PLengthSnapValue::ctor @ 0x227CC50:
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

// --- raw RVAs (rung 6): the functions the PKeyEditViewer / MidiViewerAdapter slots must hold on 16.0.10.208 ---
// Module base = the resolved PMidiViewer::getInsertLength minus its RVA (this build is pinned before it is read).
constexpr uint32_t kRvaBaseAnchorGetInsertLength = 0x21DD880u;
constexpr uint32_t kRvaAdapterFeedbackOn         = 0x21666C0u;

// --- the table ---
enum class Kind : uint8_t {
    Hook,       // map symbol, chained inline hook (hookSymbol)
    Call,       // map symbol, called (resolve)
    Global,     // map symbol, a global variable (resolve)
    Rtti,       // MSVC RTTI name + sub-object offset (vtable)
    ClassName,  // FObject class name for isTypeOf / isExactClass
    VSlot,      // vtable slot index
    Offset,     // field offset (or a sub-object offset)
    Layout,     // size of an object the mod builds or copies
    Value,      // a Cubase constant (flag bit, tag, mode, key code, entry count)
    SlotRva,    // the RVA a vtable slot must hold (raw number)
    SlotSym,    // the map symbol a vtable slot must hold (resolve)
};

// How the adapter checks an entry before anything is installed.
enum class Check : uint8_t {
    Resolve,      // resolve(name) is not null (symbols)
    Pattern,      // findPattern(sig) is not null: the pattern matches once (a function the core map does not have)
    Vtable,       // vtable(rtti, sub) is not null (RTTI rows, through the VSlot rows that use them)
    SlotExec,     // the slot of that vtable points to executable memory
    SlotRvaMatch, // the slot holds module base + rva
    SlotRvaFeature, // as SlotRvaMatch, but a miss switches only the one feature off that uses the slot
    PatternFeature,  // as Pattern, SlotExec: checked by the one part that uses the entry (range_tool), which stays off on a miss
    SlotExecFeature,
    SlotSymMatch, // the slot holds resolve(symbol)
    FirstUse,     // checked once on first use (logs a warning and falls back)
    Answer,       // a class name: isTypeOf answers false for a name that is gone (the feature then does nothing)
    Unchecked,    // not checked before use; the row says what protects the use instead
    BuildPin,     // no run-time check: the value is valid for the pinned build only (init refuses any other build)
};

struct Touchpoint {
    const char* id;        // design id (the design of the batch 2 services, section 2), suffix per row of a grouped id
    Kind        kind;
    const char* name;      // core-map style: Class::method, Class.field, Class.vslot.name, Class.size
    uint8_t     rung;      // MODS.md anchor ladder: 1 public API .. 6 raw number
    Check       check;
    const char* category;  // adapter unit: events, midi_editor, midi_insert, paint, event_resize, range_tool
    const char* user;      // adapter function(s) that use it
    // values
    uint32_t    rva;       // symbols / SlotSym: the core map's RVA on 16.0.10.208 (reference); SlotRva: the expected RVA;
                           // PatternFeature, Rtti: where to look first (0 = look it up)
    const char* sig;       // symbols: the core map's signature (? = displacement); else nullptr
    int32_t     adjust;    // symbols: the map's adjust (Call: offset of the call inside the signature)
    int32_t     dispAt;    // Global: displacement position inside the instruction
    int32_t     len;       // Global: instruction length
    const char* rtti;      // Rtti / VSlot / SlotRva / SlotSym: RTTI name of the class; ClassName: the class name
    uint32_t    sub;       // Rtti / VSlot / SlotRva / SlotSym: sub-object offset of that vtable
    int64_t     value;     // VSlot / SlotRva / SlotSym: slot index; Offset: byte offset; Layout: size; Value: the constant
    const char* label;     // VSlot / SlotRva / SlotSym: the name the start-up check logs
    const char* builds;    // Cubase builds the entry was verified on
    const char* probe;     // the check anyone can repeat (offsets, slots, values)
    const char* note;      // where it was read
    const char* reason;    // MODS.md private-touchpoint exception
    const char* symbol;    // SlotSym: the map symbol the slot must hold; else nullptr
};

extern const Touchpoint kTouchpoints[];
extern const size_t     kTouchpointCount;

} // namespace cuantify::cubase::tp
