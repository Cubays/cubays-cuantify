#pragma once

// Pure serial 1-4 slot note-effect chain engine. No Win32, no Cubase headers, no UI state.

#include "effects.h"

#include <string>
#include <string_view>
#include <vector>

namespace cuantify::fx {

struct SlotState {
    std::string effectId;
    Values      values;
    Sequence    sequence;
    Envelope    envelope;
    bool        bypassed  = false;
    bool        collapsed = false;
};

struct ChainState {
    std::vector<SlotState> slots;
    Feel                   feel;
    std::string            presetName;
};

bool usesSequence(std::string_view effectId);
bool usesEnvelope(std::string_view effectId);
SlotState makeSlotState(std::string_view effectId);

// True if any active (non-bypassed) slot uses the dice via Effect::chance.
bool anyChance(const ChainState& state);

// Executes active slots serially with Feel{} per slot, preserves harmony and unselected notes,
// tracks real vs synthetic note origins, applies global Feel once at the end, and trims overlaps.
Result applyChain(const ChainState& state, const Input& in);

} // namespace cuantify::fx
