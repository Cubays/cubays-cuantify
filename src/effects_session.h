// The note effects in the Key Editor: the "Note Effects" key command opens the popup for the range of the Range Selection tool, or
// for the selected notes; the notes the chosen effect would make stand in the editor and follow every value; Enter or a click in
// the box makes them notes, in one row of the Edit History; Esc drops them. While Cubase plays they are in the part, to be heard
// (effects_listening), and leave it again when it stops.
//
// The popup is not modal: everything else in Cubase goes on, and what is shown follows it (an undo, an edit, another range).
// What an effect does: effects/. Reading and writing: effects_notes. The popup itself: effects_popup.
//
// Thread: UI thread only. The only handle that is kept is the viewer, until viewerGone.
#pragma once

#include <cstdint>
#include "cuantify_logic.h"
#include <cubays/cubays.h>
#include "cubase/adapter.h"

namespace cuantify::fxui {

enum class Refused : uint8_t { Recording, Locked, Other, Kept };
// `refused`: the notes could not be written, or (Kept) they stay because the user edited something else while he heard them; `at`: a point beside the box.
struct Config {
    void (*refused)(cubase::Viewer* v, const int32_t at[2], Refused why) = nullptr;
    bool (*capture)(const std::vector<RawNote>& notes) = nullptr;
};
// False: this core or Cubase build lacks something it needs (logged); every other call is then harmless.
bool start(const CuHost* host, const Config& c);
void stop();

enum class Toggled : uint8_t { Opened, Closed, NothingChosen, NotHere };
// The command. `pointed`: the Key Editor under the pointer, or null: the one used last.
Toggled toggle(cubase::Viewer* pointed);

// From the mod's own hooks.
void editorUsed(cubase::Viewer* v);                             // the pointer moved in it, or pressed
bool mouseDown(cubase::Viewer* v, const int32_t* ptXY);         // true: the press was for the box, Cubase does not get it
void paintOver(cubase::Viewer* v, cubase::PortDevice* port, const int32_t* dirty);  // after the notes, before the playhead
void viewerGone(cubase::Viewer* v);
void projectChanged();
void editStep();                                                // an edit was made, undone or done again
bool openIn(cubase::Viewer* v);

} // namespace cuantify::fxui
