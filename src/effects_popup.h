// The popup of the note effects on the screen: a canvas over the Key Editor (cubays.exp.popup) showing a vertical 1-4 slot
// stacked-card chain, a preset menu, a 3x5 categorized picker, inline Pattern/Mask/Curve editors, and a shared Feel footer.
// It renders a View and forwards user actions; session logic lives in effects_session.cpp.
//
// Thread: UI thread only.
#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <cubays/cubays.h>
#include <cubays/service_popup.h>
#include "effects/effects.h"

namespace cuantify::fxpopup {

constexpr size_t kPickerList = SIZE_MAX;
constexpr size_t kPagesList  = SIZE_MAX - 1;
constexpr size_t kPresetList = SIZE_MAX - 2;

float height();

struct SlotView {
    const fx::Effect*   effect     = nullptr;
    const fx::Sequence* sequence   = nullptr;
    const fx::Sequence* draft      = nullptr;  // last custom Chop while comparing presets
    const fx::Envelope* curve      = nullptr;
    fx::Values          values;                // effect controls only (size == effect->controls.size())
    std::vector<bool>   applies;               // same size
    bool                bypassed   = false;
    bool                collapsed  = false;
    bool                editorOpen = false;
};

struct PresetItem {
    std::string name;
    size_t      slotCount = 1;
    bool        active    = false;
};

struct View {
    std::vector<SlotView>   slots;
    fx::Values              feel          = { 0.0, 0.0, 0.0 }; // Timing, Length var, Velocity var
    size_t                  activeSlot    = 0;
    size_t                  activeControl = 0;                 // < effect->controls.size() is slot control; else feel[i - n]
    std::string             presetName;
    bool                    presetDirty   = false;
    std::vector<PresetItem> presets;
    bool                    original      = false;
    bool                    limited       = false;
    bool                    dice          = false;
    bool                    loop          = false;             // the box is played round and round
    bool                    mayLoop       = true;
    size_t                  replaced      = 0;
    size_t                  made          = 0;

    const SlotView* active() const { return activeSlot < slots.size() ? &slots[activeSlot] : (slots.empty() ? nullptr : &slots[0]); }
};

struct Actions {
    void (*choose)(size_t effect)                  = nullptr;
    void (*aim)(size_t control)                    = nullptr;
    void (*turn)(size_t control, int32_t notches)  = nullptr;
    void (*set)(size_t control, double value)      = nullptr;
    void (*dice)()                                 = nullptr;
    void (*loop)()                                 = nullptr;
    void (*make)()                                 = nullptr;
    void (*capture)()                              = nullptr;
    void (*sequence)(const fx::Sequence& seq)      = nullptr;
    void (*curve)(const fx::Envelope& shape)       = nullptr;
    void (*key)(uint32_t vkey)                     = nullptr;
    void (*tick)()                                 = nullptr;
    void (*closed)()                               = nullptr;
    void (*compare)(bool original)                 = nullptr;
    // Multi-slot chain callbacks (Stage 2 wires them in effects_session.cpp; optional in Stage 1).
    void (*selectSlot)(size_t slot)                = nullptr;
    void (*slotChoose)(size_t slot, size_t effect) = nullptr;
    void (*slotBypass)(size_t slot)                = nullptr;
    void (*slotMove)(size_t slot, int delta)       = nullptr;
    void (*slotCollapse)(size_t slot)              = nullptr;
    void (*slotRemove)(size_t slot)                = nullptr;
    void (*slotEditor)(size_t slot, bool open)     = nullptr;
    void (*addSlot)()                              = nullptr;
    void (*setFeel)(size_t index, double value)    = nullptr;
    void (*turnFeel)(size_t index, int32_t notches)= nullptr;
    void (*presetPick)(size_t index)                      = nullptr;
    void (*presetAction)(int action)                      = nullptr; // 0=saveAs, 1=update, 2=rename, 3=delete
    void (*copyChain)()                                   = nullptr;
    void (*pasteChain)()                                  = nullptr;
    void (*copySlot)(size_t slot)                         = nullptr;
    void (*pasteSlot)(size_t slot)                        = nullptr;
    void (*copySteps)(size_t slot, int32_t pageStart)     = nullptr;
    void (*pasteSteps)(size_t slot, int32_t pageStart)    = nullptr;
};

bool isOpen();
// Not on the screen before the first place().
bool open(const CuHost* host, const CuPopupApi* api, CuView view, const Actions& actions);
void close();
void show(const View& v);                               // draws what changed
// In the coordinates of the view; false: the view is in no window any more.
bool place(CuView view, int32_t x, int32_t y);
void hide();
void openList(size_t control);                          // active slot Choice/Pattern, kPickerList, or kPresetList
void openSlotPicker(size_t slot);
void openPresetMenu();
int32_t currentGridPageStart();
bool listIsOpen();
void closeList();

} // namespace cuantify::fxpopup
