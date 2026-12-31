// Category midi_editor (ME): Key / In-Place / List Editor viewers: geometry, tools, mouse and key input, viewer lifetime,
// the paint pass of the notes. Shaped like the later cubays.exp.midi_editor service (batch2-services.md 3.2).
//
// Thread: UI thread only. Lifetimes: see adapter.h. A Viewer a hook hands out may be kept and passed back to these
// functions later (from a later hook or a postToUi callback) until the viewerDtor handler has seen it; the mod clears
// its stored copies there. A TimeScale / Tool / EditCtx is borrowed for the call.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "adapter.h"
#include "../cuantify_logic.h"

namespace cuantify::cubase::me {

// --- viewer state ---
bool    isKeyEditor(Viewer* v);                      // PKeyEditViewer (Key and In-Place Editor), not Drum / List
bool    noteExpressionActive(Viewer* v);             // the Note Expression edit layer is active
Tool*   currentTool(Viewer* v);                      // GViewer::getTool (may walk to the parent's tool); may be null
bool    isDrawTool(Tool* t);
bool    isSelectTool(Tool* t);
double  verticalZoom(Viewer* v);                     // 1.0 without a zoom object
bool    keyboardFolded(Viewer* v);
bool    transposeDisplayActive(Viewer* v);           // the viewer shows transposed pitches
int32_t contextCount(Viewer* v);                     // parts the viewer shows (1 when the list looks wrong; logged once)

// --- geometry (view coordinates, project time as MTimePos::value) ---
TimeScale* timeScale(Viewer* v);                     // may be null
bool       pixelToTime(TimeScale* s, int32_t x, double& outProjTime);
bool       hitTestNote(Viewer* v, const int32_t* ptXY);                        // an event is under the point
Note*      noteAt(Viewer* v, const int32_t* ptXY);                             // the MMidiNote under the point, or null
EditCtx*   contextAtPoint(Viewer* v, double rawTime, int32_t rowPitch);        // the part under the pointer, may be null
int32_t    yToPitch(Viewer* v, int32_t y);                                     // displayed pitch row (zoom + folding)
int32_t    yToPitchSnapped(Viewer* v, int32_t y, double projTime);            // with the Scale Assistant snap
int32_t    pitchBottomY(Viewer* v, int32_t displayPitch);
double     snapPosition(Viewer* v, double rawTime, int32_t y);                // the viewer's own snap
int32_t    transposeOffset(Viewer* v, EditCtx* ctx, double projTime);         // display offset at that time
// Scale Assistant > Snap Pitch Editing. A fault in either call is logged once and switches both off for the session.
bool       scaleSnapOn(Viewer* v);                                             // the option is on (one value per project)
// One displayed pitch, already moved by `delta`, put on the scale at that project time (Chord Track included), searched in the
// direction of delta. False = no answer. Near 0 / 127 Cubase wraps by octaves: the caller checks range and direction.
bool       scaleSnapPitch(Viewer* v, int32_t& pitch, double projTime, int32_t delta);
void       invalidate(Viewer* v, const PxRect& r);                             // repaint request; never from inside a paint

// One translucent note to draw (plain values: kept across frames, turned into pixels at paint time).
struct GhostNote {
    double   projStart    = 0.0;   // project time, same unit as MTimePos::value
    double   projEnd      = 0.0;
    int32_t  displayPitch = 60;    // row the note is drawn in (stored pitch + transpose display offset)
    uint16_t body[4]      = { 0, 0, 0, 0 }; // Cubase's note colour {r, g, b, a}
    std::u16string name;           // what Cubase would write on that note ("C4"); empty = none
};
// Pixel rectangle of every note at the viewer's current zoom / scroll; false without a time scale or notes.
bool noteRects(Viewer* v, const std::vector<GhostNote>& notes, std::vector<PxRect>& out);
// Cubase paints the viewer's notes as rectangles (not through a shape path).
bool drawsRectangularNotes(Viewer* v);
// Cubase writes the name on the viewer's notes (when they are large enough: noteNameShown).
bool notesAreNamed(Viewer* v);

// --- scratch note: one MMidiNote that is never inserted anywhere, used for colour and geometry probes ---
// Built once (logged); lives for the rest of the process. False when allocation or construction failed (also later).
bool ensureScratchNote();
struct ScratchReadback {
    int32_t pitch = -1;
    int32_t velocity = -1;
    double  start = 0.0;
    double  length = 0.0;
};
// Sets pitch 72, velocity 33, start 123.5, length 7.25 on the scratch note and reads them back; false = a fault (lastFault).
bool scratchReadback(ScratchReadback& r);
int  transposeFlagForLog();                          // bit 0 of gTransposeDisplayFlag, -1 when missing

struct NoteProbe {
    Viewer*  viewer   = nullptr;
    EditCtx* ctx      = nullptr;
    int32_t  pitch    = 60;
    int32_t  velocity = 100;
    double   start    = 0.0;  // part units
    double   length   = 1.0;
    uint16_t color[4] = { 0, 0, 0, 0 };
    int32_t  rect[4]  = { 0, 0, 0, 0 };
};
// Cubase's colour for that note in the viewer's Event Color mode (copied). False = no colour or a fault (lastFault).
bool noteColor(NoteProbe& p);
// Cubase's own label for that note (pitch name by the user's preferences, transposed display, chord track, drum map), given the
// stored pitch; cut to kNoteNameChars. False = none or a fault (lastFault, 0 when nothing was raised).
constexpr size_t kNoteNameChars = 64;
bool noteName(NoteProbe& p, char16_t (&out)[kNoteNameChars]);
// The rectangle Cubase itself gives that note (PKeyEditViewer::getEventRect). False = none or a fault (lastFault).
bool cubaseNoteRect(NoteProbe& p);

// --- hooks: the handler runs instead of the function and calls original:: (see events.h) ---
struct Handlers {
    uint8_t  (*mouseMove)(Viewer* v, const int32_t* ptXY);            // PMidiViewer::onMouseMove
    uint8_t  (*mouseLeave)(Viewer* v, Object* arg);                   // PMidiViewer::onMouseLeave
    uint8_t  (*mouseDown)(Viewer* v, const int32_t* ptXY);            // PMidiViewer::onMouseDown (runs the whole gesture)
    void     (*setTool)(Object* view, Tool* tool);                    // GViewer::setTool
    void*    (*viewerDtor)(Viewer* v, uint32_t flags);                // PKeyEditViewer::dtor (returns the original's value)
    void     (*drawEvents)(Viewer* v, PortDevice* port, const int32_t* dirtyRect);  // PKeyEditViewer::drawEvents
    uint64_t (*keyDown)(Object* view, const int16_t* keyEvent);       // GViewer::onKeyDown (return passed through whole)
    uint64_t (*keyUp)(Object* view, const int16_t* keyEvent);         // GViewer::onKeyUp
};
void setHandlers(const Handlers& h);

namespace original {
uint8_t  mouseMove(Viewer* v, const int32_t* ptXY);
uint8_t  mouseLeave(Viewer* v, Object* arg);
uint8_t  mouseDown(Viewer* v, const int32_t* ptXY);
void     setTool(Object* view, Tool* tool);
void*    viewerDtor(Viewer* v, uint32_t flags);
void     drawEvents(Viewer* v, PortDevice* port, const int32_t* dirtyRect);
uint64_t keyDown(Object* view, const int16_t* keyEvent);
uint64_t keyUp(Object* view, const int16_t* keyEvent);
} // namespace original

} // namespace cuantify::cubase::me
