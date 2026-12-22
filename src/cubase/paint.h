// Category paint (PA, cuantify's part): drawing inside a Cubase paint pass with Cubase's own pens, brushes and clip.
// Shaped like the later cubays.exp.paint service (batch2-services.md 3.4).
//
// Thread: UI thread, only inside a paint handler (midi_editor drawEvents). A Pass is valid for that handler call only.
#pragma once

#include <cstdint>
#include "adapter.h"
#include "../cuantify_logic.h"

namespace cuantify::cubase::paint {

struct Pass {
    void* device = nullptr;   // the PhysicalDevice that owns setPen / setFillBrush
    void* draw   = nullptr;   // the PortDevice's drawing sub-object (fillRect / frameRect / clip)
};

// Opens a pass on a PortDevice; false when it has no physical device.
bool begin(PortDevice* port, Pass& out);
// Fills `rect` (l, t, r, b) with a solid brush of `rgba16` ({r, g, b, a}, 16 bit each).
void fillRect(const Pass& p, const int32_t rect[4], const uint16_t rgba16[4]);
// The clip of the pass: the visible part of what is being repainted (view coordinates).
PxRect currentClip(const Pass& p);
// Clips to `clip`, frames `frame` with a `width` px pen of `rgba16`, and restores the clip it found.
void frameRectClipped(const Pass& p, const int32_t clip[4], const int32_t frame[4], const uint16_t rgba16[4], int32_t width);

// Text in the font Cubase writes note names with (font 2 of its skin). A copy of the font is open for one paint or one
// measurement: close it in the same handler. Every function has its own fault guard: false / -1 = unavailable or a fault
// (lastFault, 0 when nothing was raised), and the pass goes on without text.
struct NoteFont {
    alignas(16) unsigned char mem[0x48] = {};
    float size = 0.0f;        // 0 = not open
};
bool    openNoteFont(NoteFont& f);
bool    closeNoteFont(NoteFont& f);
int32_t textWidth(NoteFont& f, const char16_t* text);
// Writes `text` into `note` where Cubase writes a note's name: noteNameRect, clipped by noteNameClip. edge16: the colour of a
// 1 px edge drawn around it first (nullptr = none).
bool    drawNoteText(const Pass& p, NoteFont& f, const char16_t* text, const PxRect& note, const uint16_t rgba16[4],
                     const uint16_t* edge16 = nullptr);

} // namespace cuantify::cubase::paint
