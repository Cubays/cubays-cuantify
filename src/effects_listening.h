// Hearing the note effects while the popup is open: the notes stand in the part as an ordinary edit with its row while Cubase
// plays, each new value takes that row back and writes the next one; and Cubase's own cycle over the box. What to do when is
// decided in effects/listening.h. What cannot be done at once when the popup closes (Cubase is busy, or still stopping) is done
// shortly after.
//
// Thread: UI thread only.
#pragma once

#include <cstdint>
#include <cubays/cubays.h>
#include <cubays/service_song.h>
#include "effects/listening.h"
#include "effects_notes.h"

namespace cuantify::fxlisten {

// `stay`: called when notes that were heard could not be taken out again after `over`.
void start(const CuHost* host, const fxnotes::Services& services, void (*stay)());
void stop();                                            // the mod goes: everything back, now

// Each tick of the popup, before anything else here. False: Cubase does not tell.
bool look();
bool recording();
double position();                                      // of the cursor, in quarter notes

// The notes of `result` into the part while it plays, out of it when it does not. `base`: the part without them. `can`: it is not
// locked and there is something to write. `version` counts the results. `at_once`: no waiting for the pace.
enum class Step : uint8_t { Same, Changed, Left, Locked };     // Left: the user edited something else, the notes are his now
Step follow(const fxnotes::PartNotes& base, const fx::Result& result, const char* title, bool can, uint32_t version, bool atOnce = false);
bool inPart();
bool upToDate(uint32_t version);
uint64_t keep();                                        // they stay; their row

// The round button. Quarter notes.
bool looping();
void loop(double left, double right, bool cursorBack);
bool loopFollows(double left, double right);            // each tick; false: the user stopped it, it is over
void loopEnds();

// The popup is gone: the notes are taken back, unless they were kept, and the loop ends. What cannot be done now, while it records,
// waits; once another project is active the notes stay, and `stay` says so.
void over();
bool pending();                                         // something of the last time is still to be done in this project
void projectChanged();

} // namespace cuantify::fxlisten
