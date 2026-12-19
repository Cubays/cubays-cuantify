// Category paint (PA, cuantify's part): drawing inside a Cubase paint pass with Cubase's own pens, brushes and clip.
// Shaped like the later cubays.exp.paint service (batch2-services.md 3.4).
//
// Thread: UI thread, only inside a paint handler (midi_editor drawEvents). A Pass is valid for that handler call only.
#pragma once

#include <cstdint>
#include "adapter.h"

namespace cuantify::cubase::paint {

struct Pass {
    void* device = nullptr;   // the PhysicalDevice that owns setPen / setFillBrush
    void* draw   = nullptr;   // the PortDevice's drawing sub-object (fillRect / frameRect / clip)
};

// Opens a pass on a PortDevice; false when it has no physical device.
bool begin(PortDevice* port, Pass& out);
// Fills `rect` (l, t, r, b) with a solid brush of `rgba16` ({r, g, b, a}, 16 bit each).
void fillRect(const Pass& p, const int32_t rect[4], const uint16_t rgba16[4]);
// Clips to `clip`, frames `frame` with a `width` px pen of `rgba16`, and restores the clip it found.
void frameRectClipped(const Pass& p, const int32_t clip[4], const int32_t frame[4], const uint16_t rgba16[4], int32_t width);

} // namespace cuantify::cubase::paint
