#pragma once

// The popup of the note effects as rectangles, and where it stands in the editor. Pure logic: checked by the self-test.

#include "effect.h"

#include <span>
#include <vector>

namespace cuantify::fx {

struct Area {
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    bool holds(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    float right() const  { return x + w; }
    float bottom() const { return y + h; }
};

constexpr float kPopupWidth   = 624.0f;
constexpr float kTabsHeight   = 36.0f;
constexpr float kEditorHeight = 100.0f;
constexpr float kRowPitch     = 47.0f;
constexpr size_t kMaxChainSlots = 4;
constexpr float  kCardHeaderH   = 28.0f;
constexpr float  kCardGap       = 4.0f;
constexpr float  kFooterHeight  = 36.0f;
inline float heightOf(const Effect& e) { return kTabsHeight + 3 + kRowPitch * (e.controls.size() > 4 ? 3 : 2); }
// Display and keyboard order. The effect engine and saved presets keep their original indices.
std::vector<size_t> displayOrder(const Effect& e);
bool effectHasEditor(const Effect& e);

struct CardSpec {
    const Effect* effect     = nullptr;
    bool          collapsed  = false;
    bool          editorOpen = false;
};

struct CardLayout {
    Area              card, header, badge, picker, edit, copy, paste, bypass, up, down, collapse, remove, editor;
    std::vector<Area> cells; // effect controls only, indexed by control index, laid out by displayOrder
};

struct ChainLayout {
    float                   width  = kPopupWidth;
    float                   height = 0.0f;
    Area                    preset, presetCopy, presetPaste, count, original, preview, loop, capture, make, cancel;
    std::vector<CardLayout> cards;
    Area                    footer, feel, dice, add;
    std::vector<Area>       feelCells; // 3 kFeel controls
};

ChainLayout chainLayoutOf(std::span<const CardSpec> specs, bool anyChance);

struct PopupLayout {
    Area              picker, capture, page, grid, original, preview, cancel, feel;
    Area              loop;                             // plays the box round and round
    Area              make;                             // makes the notes
    std::vector<Area> cells;                            // the controls of the effect, then Human
    Area              dice;
    Area              count;                            // "8 -> 48"
};
PopupLayout layoutOf(const Effect& e);

// The part of a value's line that is lit, 0..1.
struct Lit { double from = 0.0, to = 0.0; };
Lit litOf(const Control& c, double value);
// The option a Choice or Pattern stands on; -1: a pattern of the user's own.
int32_t optionOf(const Control& c, double value);
double  valueOfOption(const Control& c, int32_t option);
// A drag of `dx` from `value`: the whole range is 150 wide.
double  dragged(const Control& c, double value, float dx);

// --- where it stands ---
enum class Side : uint8_t { None, Above, Below, Right, Left };
struct Surroundings {
    PxRect box;                                         // of the box in the view, higher or wider than what is seen of it
    PxRect ghost;                                       // around the new notes
    PxRect shown;                                       // the part of the view on the screen
    PxRect window;                                      // the whole window, in the view's coordinates
    std::vector<PxRect> notes;                          // the notes that are there
};
struct Spot {
    Side    side = Side::None;                          // of the box; none: at the lower edge, over the controller lane
    int32_t x = 0, y = 0;
};
// Beside the box, never over it or the ghost while there is another place, and never higher than the notes are shown, where the
// ruler and the tools are; of those places the one that covers the fewest notes. `now`: where it is. It stays there as long as
// all that holds, so it does not move under the pointer; `reshaped`: the box has another size, it keeps only its side then,
// unless another is clearly better.
Spot spotFor(const Surroundings& s, int32_t w, int32_t h, const Spot& now, bool reshaped);

} // namespace cuantify::fx
