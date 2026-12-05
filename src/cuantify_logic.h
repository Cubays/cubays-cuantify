#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace cuantify {

// Musical time constants (Cubase MIDI editors: 480 PPQ, 1920 ticks per 4/4 bar).
constexpr double   kPpq                   = 480.0;
constexpr double   kTicksPerBar           = 1920.0;
constexpr double   kMinStampNoteTicks     = 1.0;    // never insert <= 0 tick notes (prevents curve hangs)
constexpr double   kMinDragNoteTicks      = 15.0;   // 1/128 note at 480 PPQ (matches approved demo)
constexpr int32_t  kMinPitch              = 0;
constexpr int32_t  kMaxPitch              = 127;
constexpr int32_t  kMinVelocity           = 1;
constexpr int32_t  kMaxVelocity           = 127;
constexpr int32_t  kNoAnchorPitch         = -1;     // TemplateState::anchorPitch before any note was captured

// Group template cap: 256 notes covers every practical chord, arpeggio, or multi-bar
// phrase while ensuring an accidental Ctrl+A on a dense piano/orchestral part cannot
// stall the UI thread on a single Draw click or silently truncate the selection.
// Selections larger than this cap leave the existing template unchanged.
constexpr size_t   kMaxGroupTemplateNotes = 256;

// PLengthSnapValue indices.
constexpr int32_t  kQuantizeLinkIndex     = 0;
constexpr int32_t  kStockMaxSnapIndex     = 24;
constexpr int32_t  kCuantifySnapIndex     = 25;

// Settings defaults & bounds.
constexpr int32_t  kDefaultDragThreshPx   = 4;
constexpr int32_t  kMinDragThreshPx       = 0;
constexpr int32_t  kMaxDragThreshPx       = 16;

// Where a new note's velocity comes from (mod setting `velocitySource`).
//   Latest   = whichever the user set last: a velocity given to a note (the template), or a change of the
//              toolbar Insert Velocity box (see VelocityArbiter)
//   Template = always the template's velocity
//   Toolbar  = always the toolbar Insert Velocity box
enum class VelocitySource { Latest, Template, Toolbar };

struct Settings {
    VelocitySource velocitySource  = VelocitySource::Latest;
    bool           ghost           = true;
    int32_t        dragThresholdPx = kDefaultDragThreshPx;
    bool           groupTemplate   = true;
    bool           doubleClickFollows = true; // a Select-tool double-click insert follows Cuantify (off = stock insert)
    bool           ghostOtherValues   = true; // the hover ghost also shows for every other Length Quantize value
    bool           selected        = false; // managed by the mod itself, not a user setting
};

struct RawNote {
    double   startTicks  = 0.0;
    double   lengthTicks = 0.0;
    int32_t  pitch       = 60;
    int32_t  velocity    = 100;
    uint64_t id          = 0;     // opaque identity token (never dereferenced)
};

struct TemplateItem {
    double  dtTicks     = 0.0;   // start offset from anchor (>= 0.0)
    double  lengthTicks = 120.0; // musical length in 480 PPQ ticks (>= kMinStampNoteTicks)
    int32_t dp          = 0;     // semitone offset from anchor pitch
    int32_t velocity    = 100;   // 1..127
};

enum class TemplateKind { None, Single, Group };

struct TemplateState {
    TemplateKind              kind              = TemplateKind::None;
    double                    anchorLengthTicks = 0.0;
    int32_t                   anchorVelocity    = 100;
    int32_t                   anchorPitch       = kNoAnchorPitch; // stored pitch (no transpose display) of the anchor note
    uint64_t                  anchorId          = 0;              // opaque identity token of the anchor note (never dereferenced)
    size_t                    anchorSetSize     = 0;              // notes of the set the anchor belongs to (1 = single note)
    std::vector<TemplateItem> items;            // items[0] is always anchor (dt=0, dp=0)

    bool hasValue() const { return kind != TemplateKind::None && anchorLengthTicks > 0.0; }
    bool hasAnchorPitch() const { return hasValue() && anchorPitch >= kMinPitch && anchorPitch <= kMaxPitch; }
    bool isGroup() const  { return kind == TemplateKind::Group && items.size() >= 2; }
};

// Plain-value snapshot of the currently selected group (stores opaque uint64_t IDs and
// absolute musical coordinates — NEVER raw dereferenceable pointers). Supports sequential
// per-note updates (such as multi-note left-edge resizes, moves, or transposes) without
// losing track of remaining notes when the anchor shifts mid-batch.
struct GroupSnapshot {
    std::vector<RawNote> notes;

    bool valid() const { return notes.size() >= 2; }
    void clear()       { notes.clear(); }
};

// Persistent set-equality filter for deferred MSelection::ChangeEvent notifications.
// Supports multiple armed ID sets simultaneously (e.g., Undo/Redo dirtying both Key Editor
// and List Editor) and keeps suppression armed across repeated identical notifications from
// synced views (PKeyEditViewer + Velocity Lane / CC lanes / List Editor), disarming only
// when an incoming selection matches none of the armed sets or clear() is called explicitly.
class SelectionSuppressor {
public:
    void arm(const std::vector<uint64_t>& ids);
    void armAdditional(const std::vector<uint64_t>& ids);
    void clear();
    bool isActive() const { return !armedSets_.empty(); }
    size_t setCount() const { return armedSets_.size(); }

    // Returns true (suppress) if armed and incomingIds matches ANY armed set (order-insensitive),
    // keeping all armed sets active for subsequent synced views.
    // Returns false and disarms if incomingIds matches none of the armed sets.
    bool matchesAndMaintain(const std::vector<uint64_t>& incomingIds);

private:
    std::vector<std::vector<uint64_t>> armedSets_;
};

// Tracks the normalized ID set of the last captured selection so same-membership refresh
// ChangeEvents (e.g., MTimeView::postSelChange, List Editor sync, MIDI Functions) do not
// recapture notes whose length/velocity changed outside interactive editing.
class SelectionIdCache {
public:
    void set(const std::vector<uint64_t>& ids);
    void clear();
    bool empty() const { return sortedIds_.empty(); }
    bool matches(const std::vector<uint64_t>& incomingIds) const;

private:
    std::vector<uint64_t> sortedIds_;
};

struct StampedNoteSpec {
    double  startTicks  = 0.0;
    double  lengthTicks = 120.0;
    int32_t pitch       = 60;
    int32_t velocity    = 100;
    int32_t dp          = 0;
    bool    isAnchor    = false;
};

struct GroupStampResult {
    std::vector<StampedNoteSpec> notes;        // index 0 is anchor (when valid)
    int32_t                      droppedPitch = 0;
};

// Latched horizontal pixel deadzone per insert gesture.
// Below or equal to thresholdPx: template length stays (when thresholdPx > 0).
// Once |curX - refX| > thresholdPx (or thresholdPx <= 0): latched unlocked for the
// rest of the gesture so dragging back toward downX does not re-lock.
struct DragThresholdLatch {
    int32_t refX     = 0;
    bool    unlocked = false;

    void reset(int32_t downX);
    void onShiftMove(int32_t curX);
    bool allowDrag(int32_t curX, int32_t thresholdPx);
};

int32_t clampVelocity(int32_t vel);
int32_t clampPitch(int32_t pitch);
int32_t clampDragThreshold(int32_t px);

bool    parseBoolSetting(const char* text, bool fallback);
int32_t parseThresholdSetting(const char* text, int32_t fallback);

// `latest` / `template` / `toolbar` (case-insensitive, spaces ignored); anything else -> fallback.
VelocitySource parseVelocitySource(const char* text, VelocitySource fallback);
const char*    velocitySourceName(VelocitySource src);
// The stored `velocitySource` wins when it holds a valid value. Otherwise an old v1 `copyVelocity=false`
// maps to Toolbar; an old `copyVelocity=true` (or nothing stored) gives the default, Latest.
// Pass nullptr for a key that is not stored.
VelocitySource resolveVelocitySource(const char* velocitySourceText, const char* legacyCopyVelocityText);

// "Latest change wins" bookkeeping for VelocitySource::Latest. Starts on the toolbar (nothing was given to
// a note yet). The template side wins when the user gives a velocity to a note or selects note(s);
// the toolbar side wins when the user changes the Insert Velocity box. Inserting a note and changing a
// note's length leave the winner as it is.
struct VelocityArbiter {
    enum class Winner { Toolbar, Template };
    Winner winner = Winner::Toolbar;

    void onTemplateVelocityGiven() { winner = Winner::Template; }
    void onToolbarChanged()        { winner = Winner::Toolbar; }

    // True when a new note must take the template's velocity. No template -> never.
    bool useTemplateVelocity(VelocitySource src, bool hasTemplate) const;
};

// Template capture rules (matching design + demo).
// Selections exceeding kMaxGroupTemplateNotes return false and leave tpl unchanged.
bool captureSingleNote(TemplateState& tpl, double lengthTicks, int32_t velocity, int32_t pitch, uint64_t anchorId);
bool captureSelection(TemplateState& tpl, GroupSnapshot& snapshot,
                      const std::vector<RawNote>& selectedNotes, bool groupTemplateEnabled);

// Modifier mask of Cubase's insert gesture (GetAsyncKeyState based): Shift 1, Alt 2, Ctrl 4.
constexpr uint32_t kModShift = 1;
constexpr uint32_t kModAlt   = 2;

// A click would start the note-insert gesture: the Draw tool, or the Object Selection tool with Alt held (GSelectTool reads
// the raw Alt bit of the mask, 0x23F1BB0; it is no Tool Modifiers entry). The caller still tests "pointer over a note".
bool toolInsertsOnClick(bool drawTool, bool selectTool, bool altHeld);

// Whether the hover ghost may show for the viewer's Length Quantize value: `ghost` is the master switch; a value other than
// Cuantify needs `ghostOtherValues` as well (then the ghost is one stock note: Cubase's own insert length and velocity).
bool ghostAllowedForSnap(bool ghostOn, bool ghostOtherValues, bool snapIsCuantify);

// Whether an insert gesture follows Cuantify (template length / velocity / group stamp, pitch lock, chord audition).
// Only a double-click insert can be switched off: the Object Selection tool starts an insert without Alt held in no other
// way (Draw tool, Select + Alt and the other tools always follow). altCounter = the gesture state's +0x84, which
// 0x23F1DB0 sets to 1 only for the Select tool with Alt down at mouse-down (a double-click leaves it 0, whatever the
// modifiers do while the double-click is awaited).
bool insertGestureFollowsCuantify(bool doubleClickFollows, bool selectTool, int32_t altCounter);

// Modifier mask the stock onMove sees while the pitch lock holds for the gesture: Alt forced off (no pitch drag from the
// pointer row); Shift and the rest stay as they are (stock drag length / Shift-move / velocity drag).
uint32_t pitchLockedGestureMods(uint32_t mods);

// Pitch of the stamp anchor of a selection, kNoAnchorPitch when nothing usable: the earliest note (notes starting within
// 1e-6 ticks of it tie), lowest pitch among the tied (then earlier start, lower id) - the rule captureSelection uses.
int32_t selectionAnchorPitch(const std::vector<RawNote>& selected);

// Pitch-only edits (move, transpose) of the template's own notes: when `selected` is exactly the anchor's set (it holds
// the anchor id and anchorSetSize notes) the anchor pitch becomes selectionAnchorPitch(selected). True = changed.
bool refreshAnchorPitch(TemplateState& tpl, const std::vector<RawNote>& selected);

// After a click-insert: the inserted anchor note (its final pitch) and the number of notes the click left selected
// (a stamp that dropped out-of-range notes has fewer than the template) are the notes last touched. False = no template.
bool setAnchorNote(TemplateState& tpl, int32_t pitch, uint64_t anchorId, size_t setSize);
// Same after a Chord tool insert: the anchor is the chord's stamp anchor (earliest, lowest pitch on a tie). False = no
// template or no usable note.
bool setAnchorFromSelection(TemplateState& tpl, const std::vector<RawNote>& inserted);

// The pitch a click puts the anchor on while the pitch lock is on: the template anchor's stored pitch when a template
// with an anchor pitch exists; kNoAnchorPitch (-1) = stock behaviour (pitch under the pointer).
int32_t lockedAnchorPitch(const TemplateState& tpl, bool lockOn);

// Updates one note inside a tracked group snapshot by opaque noteId and re-normalizes
// the group template (safe across sequential batch left-edge resizes, moves, transposes).
bool updateGroupSnapshotNote(TemplateState& tpl, GroupSnapshot& snapshot,
                             uint64_t noteId, double newStartTicks,
                             int32_t newPitch, double newLengthTicks, int32_t newVelocity);

// Computes all stamped notes for a group template at (anchorStartTicks, anchorPitch).
// Out-of-range pitches (< 0 or > 127) are dropped.
// useTemplateVelocity = every note keeps its own template velocity; otherwise all take stockVelocity.
GroupStampResult buildGroupStamp(const TemplateState& tpl,
                                 double anchorStartTicks, int32_t anchorPitch,
                                 bool useTemplateVelocity, int32_t stockVelocity);

// True when the template carries a velocity that differs from the toolbar box, i.e. selecting it gives the
// "latest change wins" rule something new. A note Cubase just inserted with the box value does not.
bool templateVelocityDiffers(const TemplateState& tpl, int32_t toolbarVelocity);

// Hover ghost: what a Draw click at the hovered position would insert, as plain values.
// dtTicks / lengthTicks are musical (480 PPQ) relative to the anchor's snapped start; the host
// converts them to part units. lengthTicks == 0 means "no template yet: the viewer's stock length".
struct GhostNoteSpec {
    double  dtTicks     = 0.0;
    double  lengthTicks = 0.0;
    int32_t pitch       = 60;   // stored pitch, always inside 0..127
    int32_t velocity    = 100;
    bool    isAnchor    = false;
};

struct GhostPlan {
    std::vector<GhostNoteSpec> notes;       // empty when nothing would be inserted
    int32_t                    droppedPitch = 0;
};

// No template: one note, stock length, toolbar velocity. Single: anchor length, template or toolbar
// velocity. Group: the stamp (notes whose pitch leaves 0..127 are dropped).
GhostPlan buildGhostPlan(const TemplateState& tpl, int32_t anchorPitch,
                         bool useTemplateVelocity, int32_t toolbarVelocity);

// View-local pixel rectangle {left, top, right, bottom}, as Cubase's PKeyEditViewer::getEventRect gives it.
struct PxRect {
    int32_t l = 0, t = 0, r = 0, b = 0;
    bool operator==(const PxRect& o) const { return l == o.l && t == o.t && r == o.r && b == o.b; }
};

// leftPx / rightPx = the note's start / end pixels, bottomY = row bottom, rowH = row height.
// The width is at least 1 and the right edge gets +1 (Cubase does both).
PxRect  ghostRect(int32_t leftPx, int32_t rightPx, int32_t bottomY, int32_t rowH);
// Row height of a Key Editor row at a vertical zoom factor: (int)(zoom * 10 * 7/12 + 0.5), at least 1.
int32_t keyRowHeight(double verticalZoom);
bool    rectsIntersect(const PxRect& a, const PxRect& b, int32_t inflate);
PxRect  unionRect(const PxRect& a, const PxRect& b);
PxRect  inflateRect(const PxRect& a, int32_t by);

// Group drag-length delta resize (anchor drags to currentAnchorLenTicks; all notes
// shift by the same delta with minimum length kMinDragNoteTicks = 1/128 = 15 ticks).
double  computeGroupResizeDelta(double currentAnchorLengthTicks, double initialAnchorLengthTicks);
double  applyGroupLengthDelta(double initialNoteLengthTicks, double deltaTicks);

// Relative preservation for Alt-pitch drag and vertical velocity drag on a stamped group.
// resolveRelativePitch returns false when newAnchorPitch + dp leaves 0..127 (dropped, matching stamp).
bool    resolveRelativePitch(int32_t newAnchorPitch, int32_t dp, int32_t& outPitch);
int32_t computeRelativePitch(int32_t newAnchorPitch, int32_t dp);
int32_t computeRelativeVelocity(int32_t initialNoteVel, int32_t newAnchorVel, int32_t initialAnchorVel);

// Length Quantize labels. Menu item: u"Quantize Link (Cuantify)" / zh u"量化链接 (Cuantify)" (outside a click-insert
// Cuantify behaves as Quantize Link). Closed toolbar box: plain u"Cuantify" in both languages (too narrow for a suffix).
std::u16string formatLengthSnapLabelU16(bool isMenuEnumeration, bool zh);

} // namespace cuantify
