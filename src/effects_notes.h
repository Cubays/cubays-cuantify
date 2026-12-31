// What the note effects read from the project and write into it, through the core's services: the notes of the part an editor
// works on, what is heard along with them, bars and tempo; and a finished result as one row of the Edit History.
//
// Thread: UI thread only. Nothing of Cubase's is kept: parts and notes are ids of cubays.exp.arrange.
#pragma once

#include <cstdint>
#include <map>
#include <vector>
#include <cubays/cubays.h>
#include <cubays/service_arrange.h>
#include <cubays/service_global.h>
#include <cubays/service_popup.h>
#include <cubays/service_view.h>
#include "effects/effects.h"

namespace cuantify::fxnotes {

struct Services {
    const CuArrangeApi* arrange = nullptr;
    const CuViewApi*    view    = nullptr;
    const CuPopupApi*   popup   = nullptr;
    const CuGlobalApi*  global  = nullptr;              // may be missing: then the Chord Track does not count
};
// False: this core or Cubase build has not all of them; `missing` names one.
bool find(const CuHost* host, Services& out, const char*& missing);

struct PartNotes {
    uint64_t             project = 0;
    CuArrPartId          part    = 0;                   // the active one of the editor
    bool                 locked  = false;
    double               start   = 0.0, end = 0.0;      // its borders
    std::vector<RawNote> notes;                         // its notes, without the muted ones
    std::vector<RawNote> others;                        // of the other parts the editor works on
    std::vector<uint64_t> selected;                     // of `notes`
    std::map<uint64_t, uint8_t> channels;               // of `notes`
};
// The part an editor works on, 0: none. Cubase takes another one when the user draws or clicks in it.
CuArrPartId activePart(const Services& s, CuView editor);
// False: the editor works on no part of the active project.
bool read(const Services& s, CuView editor, PartNotes& out);

// The same content as before?
bool same(const PartNotes& a, const PartNotes& b);

// What of `p` matters for this box: input.notes and .harmony, .metres and .tempo. Leaves the box, scale and dice alone.
void fill(const Services& s, const PartNotes& p, fx::Input& input);

enum class Wrote : uint8_t { Done, Busy, Recording, Locked, Refused };
// Takes the result over as one Edit History row called `title`. Not from inside a mouse event. Busy: try again a little later.
Wrote write(const CuHost* host, const Services& s, const PartNotes& p, const fx::Result& result, const char* title, uint64_t& row);
// Why the last edit was refused, for the log.
std::string refusal(const CuHost* host, const Services& s);

} // namespace cuantify::fxnotes
