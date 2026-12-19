// Category midi_insert (MI): the Length Quantize slot, the click-insert gesture, the insert length / velocity overrides,
// the group stamp, the chord audition and stock-safe saving. Shaped like the later cubays.exp.midi_insert service
// (batch2-services.md 3.3); no core service yet.
//
// Thread: UI thread only (intValueSetInt's handler excepted: Binding::IntValue::setInt runs on any thread). Lifetimes:
// see adapter.h. A Gesture, its notes, commands and command list are borrowed while the gesture's hook is on the stack.
#pragma once

#include <cstdint>
#include "adapter.h"
#include "../cuantify_logic.h"

namespace cuantify::cubase::mi {

// --- the global Length Quantize value (PMidiSetup's PLengthSnapValue) ---
SnapValue* globalSnap();                             // null before Cubase made it
SnapValue* snapOfValueInterface(Object* iface);      // the PLengthSnapValue that owns an IValue sub-object
int32_t    snapValue(SnapValue* s);
void       setSnapValueSilently(SnapValue* s, int32_t value);  // raw write: no notification, no setInt
void       setSnapValue(SnapValue* s, int32_t value);          // PLengthSnapValue::setInt (the original when hooked)
uint32_t   snapFlags(SnapValue* s);
int32_t    snapMax(SnapValue* s);
void       setSnapMax(SnapValue* s, int32_t max);
void       assignText(Text* out, const char16_t* text);        // FString::assign, wide, zero-terminated

// --- a viewer's Length Quantize object and Cubase's own insert length ---
int32_t viewerSnapIndex(Viewer* v);                  // -1 without a snap object
int32_t lengthSnapIndex(LengthSnap* s);
// The hooked getInsertLength's original, with the viewer's snap swapped for a stack copy that says Quantize Link (0).
double originalInsertLengthStock(Viewer* v, double partStart, double draggedLen, int32_t pitch);
// The hooked PMidiLengthSnap::resolve's original on a stack copy of `s` that says Quantize Link (0).
double originalResolveStock(LengthSnap* s, double start, Object* tempoMap, double draggedLen, void** ioQuant);
// Cubase's own insert length for a click at partStart (part-relative, ctx units), in ctx units, asked through the
// viewer's active part. False = no active part, parts with another time base, or no usable length.
bool stockInsertLength(Viewer* v, EditCtx* ctx, double partStart, int32_t pitch, double& outLen);

// --- the toolbar Insert Velocity box (PMidiSetup's Binding::IntValue) ---
// The box lives as long as PMidiSetup: the mod keeps it from activation for the session and passes it back to
// intValue / isIntValue (adapter.h, lifetimes).
IntValue* toolbarVelocityBox();                      // null before Cubase made it
int32_t   intValue(IntValue* v);                     // any thread (one aligned read)
bool      isIntValue(IntValue* v);                   // the box is a Binding::IntValue (start-up proof)

// --- the click-insert gesture ---
Gesture*       runGesture(InsertRun* run);           // may be null
ViewerAdapter* gestureViewerAdapter(Gesture* g);
Viewer*        adapterViewer(ViewerAdapter* a);      // null-safe
Object*        adapterSelectionView(ViewerAdapter* a);  // the adapter's time view, else its viewer; null-safe
int32_t        gestureDownX(Gesture* g);
int32_t        gestureAltCounter(Gesture* g);        // 1 = started by the Select tool + Alt, 0 = Draw / double-click
uint32_t       gestureMods(Gesture* g);              // modifier mask at mouse-down (1 Shift, 2 Alt, 4 Ctrl)
uint32_t       gestureBaselineVelocity(Gesture* g);
EditCtx*       gestureContext(Gesture* g);
Note*          gestureAnchor(Gesture* g);            // the note the click inserted (after onStart)
CommandList*   gestureCommands(Gesture* g);          // the gesture's macro command list, null without one
// One more note in the gesture's part and undo step (MidiNoteInsertionManipulator::insertNote).
Note*    insertNote(Gesture* g, double partStart, double length, int32_t pitch, int32_t velocity);
// The MInsertCommand that just inserted `n` (the last command of the list), or null.
Command* lastInsertCommandFor(CommandList* list, Note* n);
// Takes a stamped note out of the part (selection, gesture list, macro list, undo of its insert command); its command
// is then held by the mod (release with releaseCommand). False = it was not in the macro list (everything put back).
bool detachStamped(Gesture* g, CommandList* list, Selection* sel, Note* n, Command* insertCmd);
// Puts a detached note back (redo of its insert command, macro list, gesture list, selection). False = redo failed.
bool reattachStamped(Gesture* g, CommandList* list, Selection* sel, Note* n, Command* insertCmd);
void releaseCommand(Command* cmd);                   // drops the mod's reference (a detached command frees its note)

// --- chord audition ---
bool    feedbackOn(ViewerAdapter* a);                // Acoustic Feedback is on
void    audition(Viewer* v, Note* n, EditCtx* ctx, bool held);   // PMidiViewer::audition; held = join the held list
uint8_t setChainAudition(Viewer* v, bool held);      // sets chainAudition while held; returns the saved byte
void    restoreChainAudition(Viewer* v, uint8_t saved);

// --- other insert tools ---
int32_t chordDownX(Manip* chordManip);
void    setChordVelocity(Manip* chordManip, int32_t velocity);  // the manipulator's and its helper's velocity
bool    activeCurveToolMode(Viewer* v, int32_t& outMode);       // the active tool is exactly a PCurveTool: its mode

// --- hooks: the handler runs instead of the function and calls original:: (see events.h) ---
struct Handlers {
    void    (*snapToString)(SnapValue* s, Text* out);                                // PLengthSnapValue::toString
    void    (*snapSetInt)(SnapValue* s, int32_t value);                              // PLengthSnapValue::setInt
    void    (*snapFromString)(Object* iface, const void* str);                       // PLengthSnapValue::fromString
    double  (*getInsertLength)(Viewer* v, double partStart, double draggedLen, int32_t pitch);  // PMidiViewer::getInsertLength
    double  (*snapResolve)(LengthSnap* s, double start, Object* tempoMap, double draggedLen, void** ioQuant); // PMidiLengthSnap::resolve
    int32_t (*getInsertVelocity)(Viewer* v, int32_t pitch);                          // PMidiViewer::getInsertVelocity
    uint8_t (*insertRun)(InsertRun* run);                                            // MidiNoteInsertionManipulator::Adapter::run
    void    (*gestureStart)(Gesture* g);                                             // ...::onStart
    void    (*gestureMove)(Gesture* g, const int32_t* ptXY, uint32_t mods);          // ...::onMove
    void    (*gestureDragLength)(Gesture* g, int32_t curX, uint32_t mods);           // ...::onDragLength
    uint8_t (*paintMove)(Viewer* v, Tool* tool, const int32_t* ptXY);                // PKeyEditViewer::onPaintMove
    int32_t (*curveManipulation)(Viewer* v, Object* action);                         // PKeyEditViewer::doCurveManipulation
    uint8_t (*chordRun)(Manip* m);                                                   // PChordToolManipulator::run
    void    (*chordDragLength)(Manip* m, Viewer* v, EditCtx* ctx, int32_t curX);     // PChordToolManipulator::onDragLength
    void    (*writeProject)(Object* setup, Object* project);                         // PMidiSetup::writeProject
    uint8_t (*writePrefs)(Object* setup, Object* attrs);                             // PMidiSetup::writePrefs
    uint8_t (*writeArchive)(Object* setup, Object* archive);                         // PMidiSetup::write
    void    (*readProject)(Object* setup, Object* project);                          // PMidiSetup::readProject
    uint8_t (*readPrefs)(Object* setup, Object* attrs);                              // PMidiSetup::readPrefs
    uint8_t (*readArchive)(Object* setup, Object* archive);                          // PMidiSetup::read
    uint8_t (*readEditSettings)(Object* self, Object* archive);                      // PMidiEditSettings::read
    void    (*intValueSetInt)(IntValue* v, int32_t value);                           // Binding::IntValue::setInt (any thread)
    int32_t (*gesturePitch)(Gesture* g, int32_t mouseY, double projTime);            // ...::computePitch
};
void setHandlers(const Handlers& h);

namespace original {
void    snapToString(SnapValue* s, Text* out);
void    snapSetInt(SnapValue* s, int32_t value);
void    snapFromString(Object* iface, const void* str);
double  getInsertLength(Viewer* v, double partStart, double draggedLen, int32_t pitch);
double  snapResolve(LengthSnap* s, double start, Object* tempoMap, double draggedLen, void** ioQuant);
int32_t getInsertVelocity(Viewer* v, int32_t pitch);   // also safe to call while the hook is not installed (null -> 100)
uint8_t insertRun(InsertRun* run);
void    gestureStart(Gesture* g);
void    gestureMove(Gesture* g, const int32_t* ptXY, uint32_t mods);
void    gestureDragLength(Gesture* g, int32_t curX, uint32_t mods);
uint8_t paintMove(Viewer* v, Tool* tool, const int32_t* ptXY);
int32_t curveManipulation(Viewer* v, Object* action);
uint8_t chordRun(Manip* m);
void    chordDragLength(Manip* m, Viewer* v, EditCtx* ctx, int32_t curX);
void    writeProject(Object* setup, Object* project);
uint8_t writePrefs(Object* setup, Object* attrs);
uint8_t writeArchive(Object* setup, Object* archive);
void    readProject(Object* setup, Object* project);
uint8_t readPrefs(Object* setup, Object* attrs);
uint8_t readArchive(Object* setup, Object* archive);
uint8_t readEditSettings(Object* self, Object* archive);
void    intValueSetInt(IntValue* v, int32_t value);
int32_t gesturePitch(Gesture* g, int32_t mouseY, double projTime);
} // namespace original

} // namespace cuantify::cubase::mi
