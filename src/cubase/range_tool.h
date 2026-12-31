// Category range_tool (RT): the Range Selection tool of the Key Editor, limited to pitches. The tool gets Cubase's own option
// menu with two entries; with the second one a range takes the rows of the box only, and every range edit (copy, cut,
// delete, duplicate, move, crop, delete time ...) and the MIDI functions (range_midi.cpp) leave the other notes alone.
// Shift adds a box to the range or takes rows out of it; with the first entry only inside a range, which is limited from then on.
//
// It is a part of its own: start() checks and hooks only what this part needs, and a miss or a fault switches off this part
// and nothing else. With the first entry chosen and no range limited by Shift every hook goes straight back to Cubase.
//
// Thread: UI thread only.
#pragma once

#include "adapter.h"
#include "../cuantify_range.h"

namespace cuantify::cubase::rt {

struct Config {
    bool           boxOnly = false;                 // the choice kept from the last session
    const wchar_t* textAll = nullptr;               // the two menu entries, in the language of the user interface
    const wchar_t* textBox = nullptr;
    void (*choiceChanged)(bool boxOnly) = nullptr;  // the user picked the other entry
};

// Checks this part's touchpoints and installs its hooks (CubaysModMain, after installHooks). False = the part stays off,
// with one log line; the tool is then as in Cubase.
bool start(const Config& c);
// Clean unload: ranges take every pitch again and the tool loses its menu.
void stop();

// The range on screen: its start and end as project time (MTimePos::value), and the rows it is limited to, as they are shown.
struct ShownRange {
    double     start = 0.0;
    double     end   = 0.0;
    PitchLimit rows;
    friend bool operator==(const ShownRange& a, const ShownRange& b) { return a.start == b.start && a.end == b.end && a.rows == b.rows; }
};
// False: the tool selects objects, there is no range, or this part is off.
bool rangeShown(Viewer* v, ShownRange& out);
// Asked for every note that is about to be drawn: true = it is not. For notes whose replacement is shown already.
void setNoteHidden(bool (*hidden)(Viewer* v, Note* n));

// From the mod's own hooks.
void mouseDownDone(Viewer* v);                      // Cubase's onMouseDown returned: the whole drag is over
void viewerGone(Viewer* v);                         // before the viewer is destroyed
void stepUndone(EditStep* step);                    // before EditStep::undo / redo: the pitches follow a transposed note
void stepRedone(EditStep* step);
void stepAdded(EditStep* step);                     // before GUndoManager::addDoneAction

} // namespace cuantify::cubase::rt
