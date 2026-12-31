// Notes that are not there yet, shown in the Key Editor in Cubase's own colours and names: how one is made for the present state
// of the viewer, and how they are painted. For the hover ghost (cuantify.cpp) and the note effects (effects_session.cpp).
//
// Thread: UI thread only. The handles are the ones of the call that hands them in.
#pragma once

#include <cstdint>
#include <vector>
#include <cubays/cubays.h>
#include "cubase/adapter.h"
#include "cubase/midi_editor.h"
#include "cubase/paint.h"

namespace cuantify::ghost {

void setHost(const CuHost* host);

// Text problems cost the text only: every ghost goes on without names for this session.
extern bool g_namesOff;
void namesBreak(const char* what);

// What holds for every note of one part in a viewer.
struct Place {
    cubase::Viewer*  viewer     = nullptr;
    cubase::EditCtx* ctx        = nullptr;
    bool             transposed = false;
    bool             folded     = false;
    int32_t          rowHeight  = 1;
};
Place placeIn(cubase::Viewer* viewer, cubase::EditCtx* ctx);

enum class Made : uint8_t {
    Yes,
    NotShown,       // no such time, no such row, or a row the folded keyboard hides
    NoColour,       // Cubase gave none, or a fault: the caller gives up
};
// A note in part units with its stored pitch.
Made make(const Place& p, double partStart, double partLength, int32_t pitch, int32_t velocity, cubase::me::GhostNote& out);

constexpr int32_t  kInvalidatePad = 2;              // px around a ghost that are repainted when it moves
constexpr int32_t  kDirtyPad      = 4;              // MEventViewer::drawEvents widens the dirty rect by event margins
constexpr int32_t  kBorderWidthPx = 1;              // 1 px pen, as Cubase's own note border
constexpr uint16_t kOpaque16      = 0xFFFF;

struct Look {
    uint16_t bodyAlpha;
    uint16_t borderAlpha;
};
constexpr Look kGhostLook = { 0x6B00, 0x6B00 };     // ~42 %: the default opacity of the ghost
constexpr Look kSolidLook = { kOpaque16, kOpaque16 };   // as a real note

// Those of `notes` that touch `dirty`; `rects`: me::noteRects of them. In a paint handler, for a viewer that draws rectangular notes.
void paint(const cubase::paint::Pass& pass, cubase::Viewer* viewer, const std::vector<cubase::me::GhostNote>& notes,
           const std::vector<PxRect>& rects, const PxRect& dirty, const Look& look = kGhostLook);

} // namespace cuantify::ghost
