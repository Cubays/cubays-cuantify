#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace cuantify {

// Musical time constants (Cubase MIDI editors: 480 PPQ, 1920 ticks per 4/4 bar).
constexpr double   kPpq                   = 480.0;
constexpr double   kTicksPerBar           = 1920.0;
constexpr double   kMinStampNoteTicks     = 1.0;    // never insert <= 0 tick notes (prevents curve hangs)
constexpr double   kMinDragNoteTicks      = 15.0;   // 1/128 note at 480 PPQ (15 ticks)
constexpr int32_t  kMinPitch              = 0;
constexpr int32_t  kMaxPitch              = 127;
constexpr int32_t  kMinVelocity           = 1;
constexpr int32_t  kMaxVelocity           = 127;
constexpr int32_t  kNoAnchorPitch         = -1;     // TemplateState::anchorPitch / framedPitch before any note was captured
constexpr int32_t  kOctave                = 12;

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
    bool           doubleClickFollows = false; // a Select-tool double-click insert follows Cuantify (off = stock insert)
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
    int32_t                   framedPitch       = kNoAnchorPitch; // stored pitch the anchor had when the notes were captured: stamps and
                                                                  // pitch-only edits move anchorPitch, never this one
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
    size_t  item        = 0;     // index in TemplateState::items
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

// Template capture rules (design rules).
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

// A recall leaves the editor's selection as it was, so a click on it raises no selection event. Whether a press on a selected
// note touches the selection again: after a recall (GroupHistory::recalled), a plain left press with the Object Selection or
// the Draw tool. The other tools act on the note without touching it; Shift / Ctrl / Alt presses change or copy the selection,
// which Cubase reports itself.
bool pressTouchesSelection(bool recalled, bool leftButton, bool modifierHeld, bool selectTool, bool drawTool);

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

// --- pitches of a group with its anchor on `anchorPitch` (stored pitches, one per template item; empty when tpl is no group) ---
// Everything a group shows or writes takes its pitches from one of these two: hover ghost, stamp, Alt pitch drag, chord audition.
// A pitch outside 0..127 means "this note is dropped there".

// Every note keeps its interval to the anchor.
std::vector<int32_t> plainGroupPitches(const TemplateState& tpl, int32_t anchorPitch);

// Asks Cubase's Snap Pitch Editing for one pitch: `pitch` comes in already moved by `delta` (its sign is the direction the scale
// is searched in; 0 = the nearest scale note, up on a tie) and goes out on a scale note; false = no answer.
using SnapPitchFn = bool (*)(void* user, int32_t& pitch, double projTime, int32_t delta);

// Where one item of the group lands: the scale is asked at the note's own project time, for the pitch the editor displays there.
struct GroupNotePlace {
    bool    usable        = false;
    double  projTime      = 0.0;
    int32_t displayOffset = 0;       // displayed minus stored pitch (transpose display)
};
// Project time for a scale question: rounded to a millionth, so the ghost and the stamp of one click, which reach the time over
// different conversions, ask on the same side of a chord change.
double scaleTime(double projTime);

// The group moved inside the scale like Cubase's arrow keys do it, from the framed pitches to the clicked row: whole octaves first,
// then every note one step at a time, as many steps as the anchor needs in the scale at that note's time to reach the row. On the
// framed row and whole octaves from it no step is needed: every other note is asked once with delta 0, as Cubase asks for notes
// moved in time only, so it lands in the scale of its own time there too. Not with the keyboard folded: the snap answers with
// visible rows only, however far away, so there every note keeps its plain interval, as in Cubase's own octave move. Always from the
// framed pitches, so the result depends on the row only, not on earlier stamps. The anchor itself is where the click put it. A note
// keeps its plain interval when the scale gives no answer, a step leaves 0..127 or goes the wrong way. `places` has one entry per item.
std::vector<int32_t> scaleGroupPitches(const TemplateState& tpl, int32_t anchorPitch, const std::vector<GroupNotePlace>& places,
                                       bool keyboardFolded, SnapPitchFn snap, void* user);

// What a hover's group pitches were asked for. A large group costs up to some milliseconds to ask (one or more questions per note), so
// while the pointer moves inside one grid cell and row its answer is used again for a moment. Nothing tells the mod that the scale or
// the chord track changed: that is why the answer ages, and a pointer that has rested longer always asks again.
struct HoverAsk {
    uint64_t  atMs        = 0;       // when Cubase was asked; 0 = never
    uintptr_t viewerKey   = 0;       // identities, never dereferenced
    uintptr_t ctxKey      = 0;
    uint64_t  tplSeq      = 0;
    double    snapped     = 0.0;
    int32_t   anchorPitch = kNoAnchorPitch; // stored pitch
    bool      scaleOn     = false;
    bool      pitchLock   = false;
    bool      transposed  = false;
    bool      folded      = false;
};
constexpr size_t   kHoverAskAlwaysNotes = 64;   // up to this size the group is asked on every move
constexpr uint64_t kHoverAskMaxAgeMs    = 100;
bool hoverAnswerStillGood(const HoverAsk& last, const HoverAsk& now, size_t notes);

// Computes all stamped notes for a group template at anchorStartTicks, on `pitches` (plainGroupPitches / scaleGroupPitches).
// Out-of-range pitches (< 0 or > 127) are dropped.
// useTemplateVelocity = every note keeps its own template velocity; otherwise all take stockVelocity.
GroupStampResult buildGroupStamp(const TemplateState& tpl,
                                 double anchorStartTicks, const std::vector<int32_t>& pitches,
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
// velocity. Group: the stamp on `groupPitches` (notes whose pitch leaves 0..127 are dropped).
GhostPlan buildGhostPlan(const TemplateState& tpl, int32_t anchorPitch, const std::vector<int32_t>& groupPitches,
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
bool    pitchInRange(int32_t pitch);                 // 0..127; a note outside is dropped, in the stamp and in a pitch drag
int32_t computeRelativePitch(int32_t newAnchorPitch, int32_t dp);
int32_t computeRelativeVelocity(int32_t initialNoteVel, int32_t newAnchorVel, int32_t initialAnchorVel);

// Length Quantize labels. Menu item: u"Quantize Link (Cuantify)" / zh u"量化链接 (Cuantify)" (outside a click-insert
// Cuantify behaves as Quantize Link). Closed toolbar box: plain u"Cuantify" in both languages (too narrow for a suffix).
std::u16string formatLengthSnapLabelU16(bool isMenuEnumeration, bool zh);

// ---------------------------------------------------------------------------------------------------------------------
// Batch 2 step 1: decision rules that used to sit inside the Cubase detours of cuantify.cpp. Everything below is plain
// values (no Cubase object, no pointer is dereferenced); the detours read Cubase, ask these functions, then act.
// ---------------------------------------------------------------------------------------------------------------------

// --- Length Quantize slot (PLengthSnapValue) ---
constexpr uint32_t kSnapFlagMenuEnum = 0x800u;   // PLengthSnapValue::flags bit: menu enumeration / silent temp swap

bool snapFlagsAreMenuEnum(uint32_t flags);

// What PLengthSnapValue::setInt means for the mod once Cubase has stored the value (UI thread, global value only).
enum class SnapChange { Ignore, Selected, Deselected, NoChange };
// inPersistenceRead / inInternalSetInt: the mod's own re-apply or a project / prefs read is on the stack; menu-enum swaps are
// ignored; NoChange = the stored `selected` setting already says the same.
SnapChange classifySnapChange(bool inPersistenceRead, bool inInternalSetInt, uint32_t flags, int32_t curValue, bool storedSelected);
// A new Length Quantize value hides a visible hover ghost unless it is a menu-enumeration swap.
bool snapChangeHidesGhost(bool ghostVisible, uint32_t flags);

// PLengthSnapValue::fromString ("Set Insert Length" key commands) runs with value 0 while Cuantify is selected; afterwards
// index 25 is put back only when fromString left 0 and never called setInt (the setInt sequence number did not move).
bool fromStringRestoresCuantify(int32_t valueAfter, uint64_t seqBefore, uint64_t seqAfter);
// A persisted or re-read value of 25 must come back after a read.
bool reapplyCuantifyAfterRead(bool storedSelected, int32_t currentValue);

// --- insert scope: what Cubase's own insert functions are told while a click-insert gesture is on the stack ---
// The template length replaces getInsertLength only inside an active scope, before the drag unlocked, on the first call
// (draggedLen <= 0) and with a template; everything else is Quantize Link (value 0).
bool insertLengthFromTemplate(bool scopeActive, bool dragUnlocked, double draggedLenPart, bool hasTemplate);
// getInsertLength answer from the stock path: a non-finite or non-positive length becomes the smallest usable part length
// (linear time base: kMinLinearPartSeconds, musical: kMinStampNoteTicks).
constexpr double kMinLinearPartSeconds = 1e-4;
double sanitizeStockInsertLength(double stock, bool linearTimebase);
bool insertVelocityFromTemplate(bool scopeActive, bool hasTemplate, bool viewerSnapIsCuantify, bool templateVelocityWins);
// Chord tool reads its velocity at construction: the template's anchor velocity goes in first when the template wins.
bool chordVelocityOverrides(bool templateVelocityWins);

// --- stamped extras of a group click (the notes after the anchor) ---
struct ExtraPlan {
    enum class Step { Skip, Drop, Restore, Update };
    Step    step         = Step::Skip;
    int32_t targetPitch  = 0;      // Restore / Update: the stored pitch of the extra
    bool    setPitch     = false;  // Update: the pitch moved (Alt pitch drag)
    bool    setVelocity  = false;  // Update: the anchor velocity moved
};
// What an anchor pitch / velocity change does to one stamped extra: out-of-range extras leave the part (Drop), come back
// when the pitch returns (Restore, which sets velocity itself), the others follow (Update). targetPitch = where the group has
// this extra for the new anchor pitch.
ExtraPlan planExtraUpdate(bool hasNote, bool inPart, int32_t targetPitch, bool anchorPitchMoved, bool anchorVelocityMoved);
// An extra sounds with the anchor (chord audition) when it is in the part, starts with the anchor and sits on its pitch in the
// group (a failed drop leaves it on the anchor's absolute pitch: not part of the chord).
bool isChordAuditionMember(bool inPart, bool hasNote, double dtTicks, int32_t targetPitch, int32_t actualPitch);
// Drag-length of an extra is rewritten only when the target differs from its current length by 1e-6 or more.
bool extraLengthNeedsUpdate(double targetPartLen, double currentPartLen);

// --- pitch lock key command ---
enum class PitchLockToggle { TurnOff, NotCuantify, NoAnchorPitch, TurnOn };
PitchLockToggle decidePitchLockToggle(bool lockOn, bool snapIsCuantify, bool hasAnchorPitch);
// The short reason shown at the pointer when the lock could not be turned on. nullptr = nothing to show: the toggle worked, or
// the pointer is not over a Key Editor (the log line is the only answer then).
const char16_t* pitchLockRefusalHint(PitchLockToggle verdict, bool pointerOverKeyEditor, bool zh);
// --- "Previous group" key command (the list itself: cuantify_history.h) ---
enum class GroupRecall { Done, NotCuantify, NothingToSwitchTo };
// As pitchLockRefusalHint: the short reason shown at the pointer when nothing was switched.
const char16_t* groupRecallHint(GroupRecall verdict, bool pointerOverKeyEditor, bool zh);
// The same for the "Note Effects" command and for notes that could not be written.
enum class NoteEffectsHint : uint8_t { NothingChosen, Recording, Locked, NotWritten, Kept };
const char16_t* noteEffectsHint(NoteEffectsHint what, bool zh);

// Where it goes: above the pointer, starting a little left of it; pushed inside the visible area, below the pointer when there
// is no room above. The view's coordinates do not start at the visible edge, so hintArea (every place the box may take) is
// repainted first and the clip of that paint tells what of it is visible.
constexpr int32_t kHintGapPx = 8;
PxRect hintArea(int32_t ptX, int32_t ptY, int32_t textWidth, float fontSize);
PxRect hintBox(int32_t ptX, int32_t ptY, int32_t textWidth, float fontSize, const PxRect& visible);

// --- toolbar Insert Velocity box ---
// One log line per user edit that flipped the winner or changed the value.
bool toolbarEditIsLogged(bool winnerWasToolbar, int32_t newValue, int32_t lastValue);

// --- settings read at use time ---
// Texts as read from the setting store; nullptr = key not stored. `prev` keeps `selected` (owned by the mod).
struct SettingTexts {
    const char* velocitySource     = nullptr;
    const char* copyVelocity       = nullptr;   // legacy v1 key
    const char* ghost              = nullptr;
    const char* dragThresholdPx    = nullptr;
    const char* groupTemplate      = nullptr;
    const char* doubleClickFollows = nullptr;
    const char* ghostOtherValues   = nullptr;
};
Settings settingsFromTexts(const Settings& prev, const SettingTexts& t);
bool userSettingsDiffer(const Settings& a, const Settings& b);   // every field but `selected`
// An old v1 `copyVelocity` is written once as `velocitySource` when no `velocitySource` is stored.
bool shouldMigrateLegacyVelocity(bool hasVelocitySource, bool hasLegacyCopyVelocity);

// --- selection events and the template ---
// Outcome of one MSelection::ChangeEvent of a non-drum MIDI viewer.
enum class SelectionEvent {
    Cleared,          // nothing selected: all bookkeeping forgotten
    OversizedCap,     // more notes than the group cap: template unchanged, bookkeeping forgotten (log once)
    NotUsable,        // the selection holds no usable note: ignored
    Suppressed,       // an armed set (stamp, chord, undo / redo restore) matches: the template is not touched
    SameMembership,   // same ids as the last captured selection: only the anchor pitch may follow
    Changed           // a new selection: capture it
};
// Order of the tests is the rule: count, collection, suppressor (stateful), id cache.
SelectionEvent classifySelectionEvent(int32_t rawCount, bool collected, bool exceededCap, const std::vector<uint64_t>& noteIds,
                                      SelectionSuppressor& suppressor, const SelectionIdCache& cache);

// finishInteractiveEdit: an unselected single note edited by a gesture is the template on its own; otherwise the live
// selection is captured as a whole.
enum class FinishEditFirst { HintSingle, FromSelection };
FinishEditFirst finishEditFirstStep(bool hintIsNote, bool hintSelected);
enum class FinishEditFallback { Oversized, HintSingle, Nothing };
FinishEditFallback finishEditWhenSelectionUnusable(bool exceededCap, bool hintIsNote);

// --- interactive note edits: which Info Line / List Editor / lane edits count ---
struct EditKind {
    bool length   = false;
    bool velocity = false;
    bool any() const { return length || velocity; }
};
// Info Line tags of MEventInfoController (MMidiNoteController): Start only counts as a length edit with the trim bit.
constexpr uint32_t kInfoTagStart             = 0x22868;
constexpr uint32_t kInfoTagEnd               = 0x22869;
constexpr uint32_t kInfoTagLength            = 0x2286A;
constexpr uint32_t kInfoTagVelocity          = 0x22871;
constexpr uint32_t kInfoCtrlTrimBit          = 2u;
// List Editor tags of PListMatrixDef::update.
constexpr uint32_t kListTagEnd               = 0x7C;
constexpr uint32_t kListTagLength            = 0x7D;
constexpr uint32_t kListTagValue2Velocity    = 0x84;
EditKind classifyInfoLineTag(uint32_t tag, uint32_t ctrlFlags);
EditKind classifyListTag(uint32_t tag);
// PMidiControllerView::mode 0 = Velocity lane (7 / 8 / 9 Note Expression, the rest CC / pitch bend); PCurveTool mode 1 = Paint.
constexpr int32_t kCtrlViewModeVelocity      = 0;
constexpr int32_t kCurveToolModePaint        = 1;
bool controllerModeIsVelocity(int32_t mode);
bool curveToolModeIsPaint(int32_t mode);
// MLengthCommand flags bit 4 = length changed.
constexpr uint32_t kLenCmdLengthChangedBit   = 4u;
// A passive command recorder tracks a command only inside a matching edit scope with all its objects usable.
bool lengthCommandTracked(uint32_t cmdFlags, bool hasEvent, bool hasPart, bool partIsMidiPart, bool eventIsMidiNote);
bool verticalCommandTracked(bool hasNote, bool hasPart, bool partIsMidiPart, bool noteIsMidiNote);
bool lengthChangedByCommand(double startBefore, double lenBefore, double startAfter, double lenAfter);

// Part-space measurement of a selected note, for before / after diffing of one gesture.
struct NoteMeasure {
    uint64_t id        = 0;
    double   startPart = 0.0;
    double   lenPart   = 0.0;
    int32_t  velocity  = 0;
};
bool noteMeasuresChanged(const std::vector<NoteMeasure>& before, const std::vector<NoteMeasure>& after,
                         bool checkLength, bool checkVelocity);

// The scope an interactive edit (resize, velocity) records into: active only while one verified gesture is on the stack.
// The pointers are opaque identity tokens, never dereferenced here.
struct EditScope {
    bool  active        = false;
    void* viewer        = nullptr;
    bool  trackLength   = false;
    bool  trackVelocity = false;
    bool  anyModified   = false;
    void* lastNote      = nullptr;
    void* lastNoteCtx   = nullptr;

    static EditScope begin(void* viewer, bool trackLength, bool trackVelocity);
    bool tracksLength() const   { return active && trackLength; }
    bool tracksVelocity() const { return active && trackVelocity; }
    void recordNote(void* note);                       // a note changed (context unknown)
    void recordNote(void* note, void* ctx);            // a note changed with its edit context
};

// PDirectSizeEventManipulator (direct-mode edge resize): phase 1 = mouse down, 2 = move, else mouse up.
struct DirectSizeGesture {
    void*                    manip            = nullptr;
    bool                     hasBefore        = false;
    bool                     sawRealCmdChange = false;
    void*                    lastNote         = nullptr;
    std::vector<NoteMeasure> before;

    void clear();
    bool owns(const void* m) const { return manip == m; }
    void begin(void* m);                               // mouse-down: starts a gesture; `before` / `hasBefore` are filled by the caller
    void sawEdit(bool anyModified, void* note);        // during phases 1 / 2 (records the note once a real change was seen)
};
enum class DirectSizeCommit { None, CompareSnapshots, HintNote };
// Mouse-up of the gesture: a committed (not cancelled) gesture of the owner either compares the selection measures taken
// at mouse-down with now, or, without a mouse-down snapshot, trusts a length command that was seen.
DirectSizeCommit decideDirectSizeCommit(bool ok, bool committing, bool owner, bool hasBefore, bool sawRealCmdChange);
bool directSizeIsCommitting(bool hasMacroCmd, uint8_t cancelled);

// --- undo / redo scope ---
// Undo and redo steps never change the template; the selections the step restores are snapshotted per viewer while the
// viewer is live and armed as suppressed sets when the outermost step has ended.
class UndoScope {
public:
    bool active() const { return depth_ > 0; }
    int  depth() const  { return depth_; }
    // Returns true for the outermost step (the caller then also clears the selection suppressor).
    bool enter();
    // Ends one step; for the outermost one returns the non-empty selection snapshots to arm (in order), else nothing.
    std::vector<std::vector<uint64_t>> leave();
    // Latest selection ids of one viewer (key = its identity, never dereferenced); replaces an earlier snapshot.
    void recordViewerSelection(uintptr_t viewerKey, std::vector<uint64_t> ids);
    size_t snapshotCount() const { return snapshots_.size(); }

private:
    int depth_ = 0;
    std::vector<std::pair<uintptr_t, std::vector<uint64_t>>> snapshots_;
};

// --- hover ghost ---
// Key of the ghost on screen: while it is unchanged a mouse move changes nothing.
struct GhostKey {
    double    snapped   = 0.0;     // snapped start (project time) of the anchor
    int32_t   pitch     = -1;      // displayed pitch row of the anchor (the locked stored pitch while the pitch lock holds)
    uint64_t  tplSeq    = 0;       // template version
    int32_t   velBits   = 0;       // velocity decision (template or toolbar) + toolbar value
    uintptr_t ctxKey    = 0;       // identity of the target edit context, never dereferenced
    bool      pitchLock = false;   // anchor pitch locked to the template's
    double    stockLen  = 0.0;     // a stock ghost's insert length (it changes with the Quantize grid within one cell)
    int32_t   snapIdx   = -1;      // the viewer's Length Quantize value (a stock ghost's length depends on it)
    std::vector<int32_t> groupPitches; // pitches of a group: they change with the scale, its option and the chord track

    bool operator==(const GhostKey& o) const
    {
        return snapped == o.snapped && pitch == o.pitch && tplSeq == o.tplSeq &&
               velBits == o.velBits && ctxKey == o.ctxKey && pitchLock == o.pitchLock && snapIdx == o.snapIdx &&
               stockLen == o.stockLen && groupPitches == o.groupPitches;
    }
};
GhostKey makeGhostKey(double snapped, int32_t displayedPitch, int32_t lockedStoredPitch, bool cuantifyOn, uint64_t templateSeq,
                      int32_t snapIdx, bool templateVelocity, int32_t toolbarVelocity, uintptr_t ctxKey, double stockLen,
                      std::vector<int32_t> groupPitches);

// First tests of a mouse move over a Key Editor, in the order they are made. Hide carries the log reason; Ignore returns
// without touching the ghost (Cubase's own onMouseDown is on the stack).
struct HoverVerdict {
    enum class Kind { Proceed, Hide, Ignore };
    Kind        kind   = Kind::Proceed;
    const char* reason = nullptr;
};
HoverVerdict hoverEarlyGate(bool ghostSetting, bool ghostOtherValues, bool snapIsCuantify, bool insideMouseDown, bool mouseButtonDown);
// The remaining hover exits are decided by Cubase calls made in sequence; their log reasons live here.
extern const char* const kHoverNoteExpression;      // "Note Expression layer active"
extern const char* const kHoverToolNoInsert;        // "a click would not insert (tool / Alt)"
extern const char* const kHoverOverNote;            // "pointer is over a note"
extern const char* const kHoverNoScratchNote;       // "scratch note unavailable"
extern const char* const kHoverNoTimeScale;         // "no time scale"
extern const char* const kHoverNoTimeAtPointer;     // "no time at pointer"
extern const char* const kHoverBeforeStart;         // "before project start"
extern const char* const kHoverNoEditContext;       // "no edit context"
extern const char* const kHoverNoStockLength;       // "no stock insert length (no active part, or another time base)"
// A pointer position left of the project start has no time (NaN too); same for the snapped time. 0 is the first position.
bool hoverTimeUsable(double time);
// The hover seen again at a key press: the cursor must still sit where the last hover left it.
bool hoverStillFresh(bool haveHover, bool gotCursor, int32_t curX, int32_t curY, int32_t savedX, int32_t savedY);
// Steinberg key event {modifier mask, key code}: the Alt key (code 0x38) with no modifier bits re-evaluates the ghost.
constexpr uint8_t kVkeySteinbergAlt = 0x38;
bool isAltKeyEvent(const int16_t* keyEvent);
// Frame of a ghost note exactly as KeyAndDrumViewerEventImage::drawBorder draws it: notes under 3 px wide get the frame
// widened by kThinNoteBorderPad on each side.
constexpr int32_t kThinNoteBorderPad = 5;
PxRect ghostBorderFrame(const PxRect& note);
// The note name as KeyAndDrumViewerEventImage writes it on a note: only when the note is wider than kNoteNameMinWidth and the
// row is higher than the font; the text starts kNoteNamePadLeft right of the note's left edge, vertically centred, and is cut
// kNoteNameClipInset inside the note.
constexpr int32_t kNoteNameMinWidth  = 4;
constexpr int32_t kNoteNamePadLeft   = 4;
constexpr int32_t kNoteNameClipInset = 1;
bool   noteNameShown(const PxRect& note, float fontSize);
PxRect noteNameRect(const PxRect& note);
// What may be painted of it: the inset note cut to the clip already set; false when nothing is left.
bool   noteNameClip(const PxRect& note, const PxRect& currentClip, PxRect& out);
// Cubase's rule for text on a note colour (16 bit {r, g, b}): black above a luminance of 0.55, else white.
bool   blackTextOn(const uint16_t rgb[3]);
// Mark of the pitch lock: a padlock on a small square in the note colour, about as high as the row, beside the anchor's ghost:
// never on a ghost note (the names stay free), next to the pointer whatever the note length. Left of the note; where the view
// ends there, below it, above it, right of it (kLockSpots, in this order). The gap keeps it clear of Cubase's crosshair, which
// stands on the note's start. The padlock is made of rectangles: a body and a bow of three bars.
constexpr int32_t kLockChipMinPx = 11;
constexpr int32_t kLockChipMaxPx = 17;
constexpr int32_t kLockChipGapPx = 3;
constexpr int     kLockSpots     = 4;
struct LockMark {
    PxRect chip;
    PxRect body;
    PxRect bow[3];     // left bar, right bar, top bar
};
PxRect lockChip(const PxRect& anchor, int spot);
// The first spot wholly inside `visible` and on no ghost note (ghostNotes[0] = the anchor); -1 = none.
int    lockSpot(const std::vector<PxRect>& ghostNotes, const PxRect& visible);
LockMark lockMark(const PxRect& chip);
// Our geometry of the anchor against Cubase's own getEventRect (diagnostic).
bool ghostGeometryMatches(const PxRect& ours, const int32_t cubase[4]);

} // namespace cuantify
