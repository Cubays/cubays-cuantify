#pragma once

// Pure versioned serialization, preset CRUD, clipboard payloads, and legacy migration
// for Cuantify's 1-4 slot effect chain. No Win32, no Cubase headers, no UI deps.

#include "chain.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cuantify::fx {

struct ChainPreset {
    std::string name;
    ChainState  chain;
};

struct StepsPage {
    std::vector<Hit> hits; // 1..16 steps, all 6 lanes
};

// Versioned plain-text serialization / strict-prefix parsing.
std::string serializeChain(const ChainState& state);
bool parseChain(std::string_view text, ChainState& out);

std::string serializeSlot(const SlotState& slot);
bool parseSlot(std::string_view text, SlotState& out);

std::string serializeStepsPage(const Sequence& seq, int32_t pageStart);
bool parseStepsPage(std::string_view text, StepsPage& out);
int32_t applyStepsPage(Sequence& target, int32_t pageStart, const StepsPage& page);

std::string serializePresets(const std::vector<ChainPreset>& presets);
bool parsePresets(std::string_view text, std::vector<ChainPreset>& out);

// Preset CRUD & equality (chainsEqual ignores collapsed and presetName).
const ChainPreset* findPreset(const std::vector<ChainPreset>& presets, std::string_view name);
ChainPreset*       findPreset(std::vector<ChainPreset>& presets, std::string_view name);
bool upsertPreset(std::vector<ChainPreset>& presets, std::string_view name, const ChainState& chain);
bool renamePreset(std::vector<ChainPreset>& presets, std::string_view oldName, std::string_view newName);
bool deletePreset(std::vector<ChainPreset>& presets, std::string_view name);
bool chainsEqual(const ChainState& a, const ChainState& b);

// Legacy single-effect settings migration (leaves legacy keys intact).
ChainState migrateLegacy(std::string_view legacyText,
                         std::string_view chopSeqText,
                         std::string_view arpSeqText,
                         std::string_view shapeEnvText,
                         std::string_view velEnvText,
                         std::string_view warpEnvText);

} // namespace cuantify::fx
