// Category events (EV): MIDI notes, parts and edit contexts, viewer selections, note-edit gestures, undo steps.
// Shaped like the later cubays.exp.events service (the design of the events category); no core service yet.
//
// Thread: UI thread only, every function and every handler. Lifetimes: see adapter.h; a Note / EditCtx / Part /
// Selection a function returns is borrowed until control goes back to Cubase's message loop. One exception: the
// direct-size gesture keeps the Note it last edited across the gesture's phases (mouse-down, drag, mouse-up) and
// passes it back to these functions; that relies on the note outliving its own drag.
#pragma once

#include <cstdint>
#include <vector>
#include "adapter.h"
#include "../cuantify_logic.h"

namespace cuantify::cubase::ev {

// --- notes (an MMidiNote; the setters work on notes inside an open command or on a note no part holds) ---
bool    isMidiNote(Note* n);                         // null-safe; true for MMidiNote and subclasses
double  noteStart(Note* n);                          // part units of its context (ticks, or seconds when linear)
void    setNoteStart(Note* n, double start);
double  noteLength(Note* n);
void    setNoteLength(Note* n, double length);
bool    noteSelected(Note* n);
int32_t noteVelocity(Note* n);
void    setNoteVelocity(Note* n, int32_t velocity);  // clamped to 1..127
int32_t notePitch(Note* n);                          // stored pitch
void    setNotePitch(Note* n, int32_t pitch);        // clamped to 0..127

// --- parts ---
Part* contextPart(EditCtx* ctx);                     // the part the context shows (may be null)
void  notifyNoteChanged(Part* part, Note* n);        // MPart::notifyEventChange(note, 1); null-safe
void  notifyPartChanged(Part* part);                 // FObject::changed(1); null-safe

// --- edit contexts and time ---
EditCtx* activeContext(Viewer* v);                   // the viewer's active part
EditCtx* noteContext(Viewer* v, Note* n);            // the note's own context, else the active one
bool     contextIsLinear(EditCtx* ctx);              // false for null
double   partToProject(EditCtx* ctx, double partTime);
double   projectToPart(EditCtx* ctx, double projTime);
// Part-relative span -> musical 480 PPQ ticks. False for a null context (raw seconds never pass as ticks).
bool partSpanToTicks(EditCtx* ctx, double partStart, double partLen, double& outStartTicks, double& outLenTicks);
// Musical length in ticks at partStart -> part units.
bool ticksToPartLength(EditCtx* ctx, double partStart, double lenTicks, double& outPartLen);
// Relative offset + length in ticks from anchorPartStart -> part units.
bool ticksOffsetToPartSpan(EditCtx* ctx, double anchorPartStart, double dtTicks, double lenTicks,
                           double& outPartStart, double& outPartLen);
// A position in ticks from the start of the project <-> in part units. False for a null context or a time that is none.
bool partToTicks(EditCtx* ctx, double partTime, double& outTicks);
bool ticksToPart(EditCtx* ctx, double ticks, double& outPartTime);

// --- viewers and selections ---
Viewer*    midiViewerOf(Object* obj);                // a PMidiViewer, or the one paired with a PMidiControllerView; never a Drum viewer
Object*    viewerObject(Viewer* v);                  // the same object as a plain Object (identity compares, view arguments)
bool       isDrumViewer(Viewer* v);
Selection* selectionOf(Viewer* v);
Selection* viewSelection(Object* view);              // getSelection of any MTimeView
int32_t    selectionCount(Selection* s);             // every event, notes or not
bool       selectionAcceptsNotes(Selection* s);      // mode() == 1, the mode the stock insert gesture adds notes in
void       selectionAdd(Selection* s, Note* n);
void       selectionRemove(Selection* s, Note* n);
void       postSelectionChange(Object* view, Selection* s);
// Opaque ids of the selected MMidiNotes (empty above 4096 events).
std::vector<uint64_t> selectionNoteIds(Selection* s);
std::vector<uint64_t> selectedNoteIds(Viewer* v);
// Part-space measures of the selected notes; false when none or more than kMaxGroupTemplateNotes.
bool selectedNoteMeasures(Viewer* v, std::vector<NoteMeasure>& out);
// Selected notes in ticks with each note's own context; exceeded = more than kMaxGroupTemplateNotes (returns false).
bool selectedNotes(Viewer* v, std::vector<RawNote>& outNotes, std::vector<uint64_t>& outIds, bool& outExceededCap);

// Raw MSelection::ChangeEvent listener (MSelection::listeners): onChange gets the sender of every selection change in
// Cubase, on the UI thread. add returns false when the list is missing or refuses; remove undoes an add that succeeded.
bool addSelectionListener(void (*onChange)(Object* sender));
void removeSelectionListener();

// --- gesture readers ---
Object* manipView(Manip* m);                         // GManipulator::viewer (a viewer, a time view or a controller view)
int32_t manipPhase(Manip* m);                        // 1 = mouse down, 2 = move, else mouse up
bool    directSizeHasMacro(Manip* m);                // PDirectSizeEventManipulator: a macro command is open
uint8_t directSizeCancelled(Manip* m);
Object* trimView(Manip* trimTool);                   // PTrimTool helper's view
Note*   velocityHitNote(Viewer* v, Manip* m);        // the MMidiNote under the velocity drag's mouse-down point, or null
void    velocityFirstItem(Manip* m, Note*& outNote, EditCtx*& outCtx);  // first edited item (note / context, null if not)
bool    isControllerView(Object* obj);
int32_t controllerMode(Object* ctrlView);            // PMidiControllerView::mode (0 = Velocity)
bool    infoLineIsNoteEdit(Object* ctrl, Object* sender);  // MMidiNoteController updated by a Binding::Value
bool    isBindingValue(Object* sender);
uint32_t valueTag(Object* sender);                   // Binding::Value::tag
uint8_t infoLineFlags(Object* ctrl);                 // MEventInfoController::flags
Object* infoLineView(Object* ctrl);                  // the time view the Info Line edits
Object* listView(Object* listDef);                   // the List Editor viewer of a PListMatrixDef

struct LengthCommandInfo {
    uint16_t flags = 0;
    Note*    event = nullptr;
    Part*    part = nullptr;
    bool     partIsMidiPart = false;
    bool     eventIsMidiNote = false;
};
LengthCommandInfo lengthCommand(Command* cmd);       // MLengthCommand fields
struct VerticalCommandInfo {
    Note* note = nullptr;
    Part* part = nullptr;
    bool  partIsMidiPart = false;
    bool  noteIsMidiNote = false;
};
VerticalCommandInfo verticalCommand(Command* cmd);   // MMidiCVerticalCommand fields

// --- hooks: the mod's handler runs instead of the function and calls original:: to run Cubase's (chained) code ---
struct Handlers {
    uint8_t (*editStepUndo)(EditStep* step);                                          // EditStep::undo
    uint8_t (*editStepRedo)(EditStep* step);                                          // EditStep::redo
    void    (*editStepAdded)(EditStep* step);                                         // GUndoManager::addDoneAction: before Cubase takes the step
    uint8_t (*postSelChange)(Object* view, Selection* sel);                           // MTimeView::postSelChange
    uint8_t (*directSize)(Manip* m, const int32_t* ptXY);                             // PDirectSizeEventManipulator::onDirectManipulation
    uint8_t (*trimApply)(Manip* trimTool);                                            // PTrimTool::applyTrim
    uint8_t (*velocityRun)(Manip* m);                                                 // PVelocityManipulator::run
    uint8_t (*controllerPaintMove)(Object* ctrlView, Tool* tool, const int32_t* ptXY);// PMidiControllerView::onPaintMove
    void    (*laneSetVelocity)(Note* n, EditCtx* ctx, Object* editData, double hrVel);// VelocityLane::setNoteVelocity
    int32_t (*controllerCurve)(Object* ctrlView, Object* action);                     // PMidiControllerView::doCurveManipulation
    uint8_t (*scaleCurveRun)(Manip* m);                                               // PScaleCurveManipulator::run
    void    (*infoLineUpdate)(Object* ctrl, Object* sender, int32_t msg);             // MEventInfoController::update
    void    (*listUpdate)(Object* listDef, Object* sender, int32_t msg);              // PListMatrixDef::update
    uint8_t (*lengthCommandDoIt)(Command* cmd);                                       // MLengthCommand::doIt
    uint8_t (*verticalCommandDoIt)(Command* cmd);                                     // MMidiCVerticalCommand::doIt
};
void setHandlers(const Handlers& h);                 // before installHooks(); every member must be set

namespace original {
uint8_t editStepUndo(EditStep* step);
uint8_t editStepRedo(EditStep* step);
uint8_t postSelChange(Object* view, Selection* sel);
uint8_t directSize(Manip* m, const int32_t* ptXY);
uint8_t trimApply(Manip* trimTool);
uint8_t velocityRun(Manip* m);
uint8_t controllerPaintMove(Object* ctrlView, Tool* tool, const int32_t* ptXY);
void    laneSetVelocity(Note* n, EditCtx* ctx, Object* editData, double hrVel);
int32_t controllerCurve(Object* ctrlView, Object* action);
uint8_t scaleCurveRun(Manip* m);
void    infoLineUpdate(Object* ctrl, Object* sender, int32_t msg);
void    listUpdate(Object* listDef, Object* sender, int32_t msg);
uint8_t lengthCommandDoIt(Command* cmd);
uint8_t verticalCommandDoIt(Command* cmd);
} // namespace original

} // namespace cuantify::cubase::ev
