/*
 * Cuantify — Cubays layer-3 mod for Cubase Pro 16.0.10.208.
 *
 * Adds item 26 (index 25; menu text "Quantize Link (Cuantify)", closed box "Cuantify") to the global Length Quantize
 * dropdown (Key Editor, In-Place Editor, List Editor; Drum Editor untouched).
 *
 * - Single-note template: copies length (+ velocity per the velocitySource setting)
 *   of the last interactively touched note for Draw / Select+Alt / double-click /
 *   Paint / Line family / Chord tool.
 * - Group template (when groupTemplate is on and 2..256 notes are selected):
 *   insertion-manipulator clicks stamp the whole group relative to its anchor
 *   (earliest note, lowest if tied) in one native undo step; dragging past
 *   dragThresholdPx changes every stamped note's length by the same delta
 *   (minimum 1/128 = 15 ticks); vertical-velocity drags keep relative
 *   velocities, Alt-pitch drags the group's intervals (or its place in the scale,
 *   see v3); Paint / Line / Chord use anchor length and velocity (and Chord tool
 *   never replaces the template).
 * - Template changes ONLY through interactive Key / In-Place / List Editor
 *   actions (selecting notes, inserting, resizing, changing velocity). Never
 *   changed by Undo / Redo, MIDI Functions, Drum Editor, Note Expression, or
 *   non-length/non-velocity edits (mute, transpose, pitch, channel, move).
 * - Non-insert consumers (Fixed Lengths, Quantize Lengths, Step Input, List
 *   Editor insert, Project Browser, Score), "Set Insert Length" key commands,
 *   and CC/Note-Expression curves see stock Quantize Link (index 0) via
 *   lock-free stack-local snap objects (zero mutexes held across Cubase calls).
 * - Index 25 is never written to project files, Defaults.xml, or binary
 *   archives (swapped to 0 / Quantize Link around writers); the mod stores its
 *   own `selected` setting and re-applies Cuantify after start, prefs load,
 *   project switches, and legacy binary project reads.
 *
 * v2:
 * - Velocity source (`velocitySource` setting: latest / template / toolbar). `latest` = the user's
 *   latest action wins: a velocity given to a note (or selecting notes) puts the template in front, a
 *   change of the toolbar Insert Velocity box (Binding::IntValue::setInt hook) puts the box in front.
 *   An old `copyVelocity=false` maps to `toolbar`.
 * - Hover ghost (`ghost` setting): with Cuantify selected and the Draw tool over empty note area of a
 *   Key Editor / In-Place Editor, translucent copies of what a click would insert follow the mouse,
 *   painted after Cubase's own notes inside PKeyEditViewer::drawEvents with Cubase's own note colour
 *   (PMidiViewer::getEventColor on a scratch MMidiNote) and brush / pen primitives, only with alpha.
 *   Gone on mouse-down, mouse-leave, tool change, Length Quantize change, setting off.
 *   Each ghost note carries the name Cubase would write on it (Cubase's own label function, font and size rule).
 * - Settings are read at use time (a file read at most every 250 ms), never only at start.
 *
 * v3:
 * - Labels: the Length Quantize menu item reads "Quantize Link (Cuantify)" / "量化链接 (Cuantify)" (outside a
 *   click-insert Cuantify is Quantize Link); the closed toolbar box is plain "Cuantify".
 * - Chord audition: when a click stamps a group, every stamped note that starts with the anchor sounds with it
 *   through Cubase's own PMidiViewer::audition (the held-list path of Ctrl+click on a note), so the stock
 *   gesture end stops them all. Follows Acoustic Feedback; Alt pitch drag / vertical velocity drag retrigger them.
 * - Pitch lock: the Cubase Key Command "Cuantify - Toggle pitch lock" (category Cubays, no default key; the user binds one in
 *   Key Commands) toggles a lock state; while it is on, every click-insert (Draw tool, the Object Selection tool with Alt, a
 *   double-click) puts the anchor on the pitch of the note last touched (the template anchor), a group keeps its
 *   intervals; the hover ghost sits on that row, and the pitch stays pinned for the whole gesture (nothing else moves
 *   it, the drag is stock). Off by itself without a template anchor pitch; not saved across restarts. While it is on the
 *   ghost carries a padlock beside its anchor; a toggle that is refused shows the reason at the pointer for a moment.
 * - Previous group: the Cubase Key Command "Cuantify - Previous group" (no default key) makes a group framed earlier the
 *   template again, as if it had just been framed: each press the next older one, round again after the oldest. The last 8
 *   groups (cuantify_history.h), never saved, forgotten when the active project changes.
 * - Group stamps follow the Scale Assistant: with Cubase's Snap Pitch Editing on, a group moves inside the scale as Cubase's own
 *   arrow keys move it; on the row it was selected on, or whole octaves away, its notes are only put on the scale, as when Cubase
 *   moves notes in time. Cubase is asked for every note at its own time; ghost, stamp and Alt pitch drag give the same notes.
 * - The hover ghost and the lock cover every click that inserts: Draw tool, or Select tool with Alt held.
 * - `doubleClickFollows` (default off): a Select-tool double-click insert is fully stock (length, velocity, single note,
 *   no pitch lock, no chord audition) and becomes the note last touched; on makes it follow Cuantify like a Draw click.
 * - `ghostOtherValues` (default on): the hover ghost also shows for every other Length Quantize value, as one
 *   stock note (Cubase's own insert length for that value, toolbar velocity; no template, group or pitch lock).
 * - Range Selection tool of the Key Editor (cuantify_range.h, src/cubase/range_tool.cpp): its button opens Cubase's own option
 *   menu, "All Pitches" (default, Cubase untouched) / "Only the Pitches in the Box". With the second entry a range takes the
 *   rows of the box only; every range edit leaves the other notes alone, and band and highlight show what it takes. Shift+click or
 *   Shift+drag adds the rows of a box (start and end move outwards) or, pressed on a row of the range, takes them out; with the
 *   first entry only inside a range, which is limited to the rows that are left from then on. The choice is the mod's own
 *   `rangeBoxOnly` setting: Cubase only ever stores the first entry. A part of its own: a failed check or a fault switches off
 *   nothing else.
 *
 * Layout: this file is the feature code. Every Cubase internal it relies on (symbols, hooks, vtable slots, field
 * offsets, RTTI) lives in the adapter under src/cubase/ (one unit per category, one touchpoint table); this file sees
 * only the adapter's opaque handles and named functions. The Cubase-free rules live in cuantify_logic.h.
 */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include <cubays/cubays.h>
#include "cuantify_history.h"
#include "cuantify_logic.h"
#include "effects_session.h"
#include "ghost_notes.h"
#include "cubase/adapter.h"
#include "cubase/events.h"
#include "cubase/event_resize.h"
#include "cubase/midi_editor.h"
#include "cubase/midi_insert.h"
#include "cubase/paint.h"
#include "cubase/range_tool.h"

namespace {

using namespace cuantify;
namespace cb = cuantify::cubase;
namespace ev = cuantify::cubase::ev;
namespace er = cuantify::cubase::er;
namespace me = cuantify::cubase::me;
namespace mi = cuantify::cubase::mi;
namespace paint = cuantify::cubase::paint;
namespace rt = cuantify::cubase::rt;
using ghost::g_namesOff;
using ghost::kOpaque16;
using ghost::namesBreak;

// Global mod state (plain values and opaque handles only — no raw note/viewer/part pointers across frames).
const CuHost*       g_H                = nullptr;
DWORD               g_uiThreadId       = 0;
std::atomic<bool>   g_active           { false };
std::atomic<bool>   g_isZhUi           { false };
bool                g_deactivated      = false;
int                 g_eventToken       = 0;
bool                g_selAdded         = false;
bool                g_loggedReadPrefs  = false;
bool                g_loggedOversized  = false;

Settings            g_settings;
TemplateState           g_template;
GroupSnapshot           g_lastGroupSnapshot;
SelectionSuppressor     g_selSuppressor;
SelectionIdCache        g_lastCapturedIds;
GroupHistory            g_history;          // the framed groups the "Previous group" key command brings back
std::vector<uint64_t>   g_lastSelIds;       // the notes of the last selection event
DirectSizeGesture       g_directSize;

// UI-thread-only reentrancy & sequence counters.
int                 g_inPersistenceRead = 0;
int                 g_inInternalSetInt  = 0;
uint64_t            g_setIntSeq         = 0;
int                 g_inMouseDown       = 0; // depth of Cubase's own onMouseDown (it runs the whole gesture)

// v2: "latest change wins" bookkeeping and user settings (UI thread only; `selected` is mod-owned).
VelocityArbiter     g_velArbiter;
int32_t             g_lastToolbarVel    = -1;
std::atomic<cb::IntValue*> g_toolbarVelBox { nullptr }; // the toolbar Insert Velocity box, cached at activation
uint64_t            g_templateSeq       = 0;
ULONGLONG           g_settingsStamp     = 0;
constexpr ULONGLONG kSettingsTtlMs      = 250;

// Synchronous per-gesture insert state (lives only while an insert entry point is on the call stack).
struct StampedExtraLive {
    cb::Note*    note         = nullptr;
    cb::Command* insertCmd    = nullptr; // owned by the gesture's command list when inPart==true, by us when inPart==false
    double       dtTicks      = 0.0;
    size_t       item         = 0;   // its index in the template
    int32_t      targetPitch  = 0;   // its pitch in the group for the anchor's present pitch; outside 0..127 = dropped
    double       initLenTicks = 120.0;
    int32_t      initVel      = 100;
    bool         inPart       = true;
};

struct InsertScopeState {
    int                           depth              = 0;
    bool                          active             = false;
    bool                          allowGroupStamp    = false;
    bool                          isChord            = false;
    bool                          groupStamped       = false;
    bool                          inOnStart          = false; // the stock onStart is on the stack (computePitch override window)
    bool                          pitchLocked        = false; // the pitch lock put the anchor on the template pitch
    uint32_t                      lastLoggedMods     = 0xFFFFFFFFu; // real mods of the last pinned-move diagnostic line
    bool                          isLinearTimebase   = false;
    const void*                   state              = nullptr; // identity of the gesture (insert gesture or chord manipulator)
    cb::Viewer*                   viewer             = nullptr;
    cb::Note*                     anchorNote         = nullptr;
    double                        initAnchorLenTicks = 0.0;
    int32_t                       initAnchorPitch    = 60;
    int32_t                       initAnchorVel      = 100;
    DragThresholdLatch            latch;
    std::vector<StampedExtraLive> extraNotes;
};

// Synchronous per-gesture interactive edit recorder (EditScope, cuantify_logic.h): lives only during verified
// interactive Key / In-Place / List Editor resize & velocity operations, never across frames.
// Synchronous Undo/Redo scope (UndoScope, cuantify_logic.h): lives only while EditStep::undo / EditStep::redo is on
// the stack; keeps opaque viewer key -> latest selection IDs, raw viewer pointers are NEVER dereferenced after the step.
thread_local InsertScopeState          g_scope;
thread_local EditScope                 g_editScope;
thread_local UndoScope                 g_undoScope;

void releaseDroppedExtraNotes();

struct ScopedInsert {
    InsertScopeState prev;
    explicit ScopedInsert(bool active, bool allowGroupStamp, bool isChord, const void* state, cb::Viewer* viewer)
        : prev(std::move(g_scope))
    {
        g_scope = InsertScopeState{};
        g_scope.depth = prev.depth + 1;
        g_scope.active = active;
        g_scope.allowGroupStamp = allowGroupStamp;
        g_scope.isChord = isChord;
        g_scope.state = state;
        g_scope.viewer = viewer;
    }
    ~ScopedInsert()
    {
        releaseDroppedExtraNotes();
        g_scope = std::move(prev);
    }
    ScopedInsert(const ScopedInsert&) = delete;
    ScopedInsert& operator=(const ScopedInsert&) = delete;
};

struct ScopedInteractiveEdit {
    EditScope prev;
    explicit ScopedInteractiveEdit(cb::Viewer* viewer, bool trackLength, bool trackVelocity)
        : prev(g_editScope)
    {
        g_editScope = EditScope::begin(viewer, trackLength, trackVelocity);
    }
    ~ScopedInteractiveEdit()
    {
        g_editScope = prev;
    }
    ScopedInteractiveEdit(const ScopedInteractiveEdit&) = delete;
    ScopedInteractiveEdit& operator=(const ScopedInteractiveEdit&) = delete;
};

struct DepthGuard {
    int& depth;
    explicit DepthGuard(int& d) : depth(d) { ++depth; }
    ~DepthGuard() { --depth; }
    DepthGuard(const DepthGuard&) = delete;
    DepthGuard& operator=(const DepthGuard&) = delete;
};

// The recorders keep notes and contexts as untyped identities (cuantify_logic.h); they are handles of the adapter.
inline cb::Note*    noteOf(void* p) { return static_cast<cb::Note*>(p); }
inline cb::EditCtx* ctxOf(void* p)  { return static_cast<cb::EditCtx*>(p); }

inline bool onUiThread()
{
    return GetCurrentThreadId() == g_uiThreadId;
}

bool refreshAndGetZhUi()
{
    if (onUiThread() && g_H && CU_HOST_HAS_FN(g_H, uiLanguage)) {
        const char* l = g_H->uiLanguage();
        g_isZhUi.store(l && std::strcmp(l, "zh") == 0, std::memory_order_relaxed);
    }
    return g_isZhUi.load(std::memory_order_relaxed);
}

bool viewerSnapIsCuantify(cb::Viewer* viewer)
{
    return mi::viewerSnapIndex(viewer) == kCuantifySnapIndex;
}

void releaseDroppedExtraNotes()
{
    for (auto& en : g_scope.extraNotes) {
        if (!en.inPart && en.insertCmd) {
            // The undone insert command owns its detached note: releasing it destroys both through Cubase's own allocator.
            mi::releaseCommand(en.insertCmd);
            en.insertCmd = nullptr;
            en.note      = nullptr;
        }
    }
}

// ---------------------------------------------------------------------------
// Template publishing (UI thread only)
// ---------------------------------------------------------------------------
void publishTemplateState(const TemplateState& next)
{
    g_template = next;
    ++g_templateSeq;
}

// ---------------------------------------------------------------------------
// RAII guard for persistence sanitization
// ---------------------------------------------------------------------------

// Temporarily swaps the global Length Quantize value from 25 -> 0 -> 25 without firing notifications,
// so index 25 is never written to .cpr projects, Defaults.xml, or binary FArchive streams.
struct ScopedPersistSanitizeGuard {
    cb::SnapValue* snap    = nullptr;
    bool           swapped = false;

    ScopedPersistSanitizeGuard()
    {
        snap = mi::globalSnap();
        if (snap && mi::snapValue(snap) == kCuantifySnapIndex) {
            mi::setSnapValueSilently(snap, kQuantizeLinkIndex);
            swapped = true;
        }
    }
    ~ScopedPersistSanitizeGuard()
    {
        if (swapped && snap) {
            mi::setSnapValueSilently(snap, kCuantifySnapIndex);
        }
    }
    ScopedPersistSanitizeGuard(const ScopedPersistSanitizeGuard&) = delete;
    ScopedPersistSanitizeGuard& operator=(const ScopedPersistSanitizeGuard&) = delete;
};

void setLengthSnapInternal(cb::SnapValue* lengthSnap, int32_t val)
{
    if (!lengthSnap) return;
    DepthGuard dg(g_inInternalSetInt);
    mi::setSnapValue(lengthSnap, val);
}

void persistSelectedSetting(bool selected)
{
    g_settings.selected = selected;
    if (g_H && g_H->settingSet) {
        g_H->settingSet(g_H, "selected", selected ? "true" : "false");
    }
}

bool readSettingText(const char* key, char* buf, size_t cap)
{
    if (!g_H || !g_H->settingGet) return false;
    buf[0] = '\0';
    return g_H->settingGet(g_H, key, buf, static_cast<int>(cap)) >= 0;
}

void logSettings(const char* what, const Settings& s)
{
    g_H->log(g_H, CU_LOG_INFO, "%s: velocitySource=%s ghost=%s groupTemplate=%s dragThresholdPx=%d doubleClickFollows=%s ghostOtherValues=%s selected=%s",
             what, velocitySourceName(s.velocitySource), s.ghost ? "true" : "false",
             s.groupTemplate ? "true" : "false", s.dragThresholdPx,
             s.doubleClickFollows ? "true" : "false", s.ghostOtherValues ? "true" : "false", s.selected ? "true" : "false");
}

// The five user settings (Settings > Mods > Cuantify) change without telling the mod: settingGet
// reads the file on every call, so they are read at use time. A read happens at most every
// kSettingsTtlMs, which keeps hot paths (mouse move, insert) free of file I/O while a change still
// takes effect within a quarter of a second. `selected` is owned by the mod and never re-read here.
void refreshSettings(bool force)
{
    if (!g_H || !g_H->settingGet || !onUiThread()) return;
    ULONGLONG now = GetTickCount64();
    if (!force && g_settingsStamp != 0 && now - g_settingsStamp < kSettingsTtlMs) return;
    g_settingsStamp = now ? now : 1;

    // The texts are read here (setting store), the rules that turn them into Settings are settingsFromTexts.
    char vs[64]{}, legacy[64]{}, ghost[64]{}, thr[64]{}, grp[64]{}, dbl[64]{}, oth[64]{};
    SettingTexts texts;
    if (readSettingText("velocitySource", vs, sizeof vs))           texts.velocitySource = vs;
    if (readSettingText("copyVelocity", legacy, sizeof legacy))     texts.copyVelocity = legacy;
    if (readSettingText("ghost", ghost, sizeof ghost))              texts.ghost = ghost;
    if (readSettingText("dragThresholdPx", thr, sizeof thr))        texts.dragThresholdPx = thr;
    if (readSettingText("groupTemplate", grp, sizeof grp))          texts.groupTemplate = grp;
    if (readSettingText("doubleClickFollows", dbl, sizeof dbl))     texts.doubleClickFollows = dbl;
    if (readSettingText("ghostOtherValues", oth, sizeof oth))       texts.ghostOtherValues = oth;
    Settings next = settingsFromTexts(g_settings, texts);

    bool changed = userSettingsDiffer(next, g_settings);
    g_settings = next;
    if (changed && !force) logSettings("settings changed", g_settings);
}

const Settings& liveSettings()
{
    refreshSettings(false);
    return g_settings;
}

void loadSettings()
{
    g_settings = Settings{};
    char buf[64]{};
    if (readSettingText("selected", buf, sizeof buf)) {
        g_settings.selected = parseBoolSetting(buf, false);
    } else if (g_H && g_H->settingSet) {
        g_H->settingSet(g_H, "selected", "false");
    }
    // An old v1 `copyVelocity=false` reads as `toolbar`; the settings page only knows `velocitySource`
    // (an absent key shows "latest" there), so write the resolved value once.
    char vs[64]{}, legacy[64]{};
    bool hasVsStored     = readSettingText("velocitySource", vs, sizeof vs);
    bool hasLegacyStored = readSettingText("copyVelocity", legacy, sizeof legacy);
    if (shouldMigrateLegacyVelocity(hasVsStored, hasLegacyStored) && g_H->settingSet) {
        const char* name = velocitySourceName(resolveVelocitySource(nullptr, legacy));
        g_H->settingSet(g_H, "velocitySource", name);
        g_H->log(g_H, CU_LOG_INFO, "settings: old copyVelocity=%s carried over as velocitySource=%s", legacy, name);
    }
    refreshSettings(true);
    logSettings("settings read", g_settings);
}

// The Range Selection tool's menu entry, owned by the mod like `selected`.
void onRangeChoice(bool boxOnly)
{
    if (g_H && g_H->settingSet) g_H->settingSet(g_H, "rangeBoxOnly", boxOnly ? "true" : "false");
}

void startRangeTool()
{
    char buf[64]{};
    const bool zh = refreshAndGetZhUi();
    rt::Config c;
    c.boxOnly       = readSettingText("rangeBoxOnly", buf, sizeof buf) && parseBoolSetting(buf, false);
    c.textAll       = zh ? L"\u6240\u6709\u97f3\u9ad8" : L"All Pitches";                                 // 所有音高
    c.textBox       = zh ? L"\u53ea\u9009\u6846\u5185\u7684\u97f3\u9ad8" : L"Only the Pitches in the Box"; // 只选框内的音高
    c.choiceChanged = &onRangeChoice;
    rt::start(c);
}

// True when a new note takes the template's velocity instead of the toolbar Insert Velocity box.
bool templateVelocityWins()
{
    return g_velArbiter.useTemplateVelocity(liveSettings().velocitySource, g_template.hasValue());
}

// ---------------------------------------------------------------------------
// Selection collection & interactive edit capture helpers
// ---------------------------------------------------------------------------

// Pitch-only edits (move, transpose) of the template's own notes: the pitch lock follows the stamp anchor of the notes
// last touched (refreshAnchorPitch: the selection must be exactly the template's notes).
bool applyAnchorPitchRefresh(const std::vector<RawNote>& notes)
{
    TemplateState next = g_template;
    int32_t before = next.anchorPitch;
    if (!refreshAnchorPitch(next, notes)) return false;
    publishTemplateState(next);
    std::vector<uint64_t> ids;
    for (const RawNote& n : notes) ids.push_back(n.id);
    g_history.anchorMoved(ids, next.anchorPitch);
    g_H->log(g_H, CU_LOG_INFO, "template anchor pitch follows the edited note(s): %d -> %d", before, next.anchorPitch);
    return true;
}

// A pitch-only edit may raise no selection event: re-read the viewer's selection right before the pitch lock is used.
void refreshAnchorPitchFromViewer(cb::Viewer* viewer)
{
    if (!viewer || !g_template.hasAnchorPitch() || g_template.anchorId == 0) return;
    cb::Selection* sel = ev::selectionOf(viewer);
    // The raw count also holds non-note events (CC ...): skip only when there are fewer than the anchor's set.
    if (!sel || static_cast<size_t>(ev::selectionCount(sel)) < g_template.anchorSetSize) return;

    std::vector<RawNote> notes;
    std::vector<uint64_t> ids;
    bool exceededCap = false;
    if (ev::selectedNotes(viewer, notes, ids, exceededCap)) applyAnchorPitchRefresh(notes);
}

// The pitch lock is a state (toggled by the "Toggle pitch lock" key command, see togglePitchLock), not saved across
// restarts. It counts only while the template has an anchor pitch; otherwise it switches itself off.
bool g_pitchLockOn = false;
bool g_commandSet  = false; // key command handlers are registered with the core

void pitchLockOff(const char* why)
{
    if (!g_pitchLockOn) return;
    g_pitchLockOn = false;
    g_H->log(g_H, CU_LOG_INFO, "pitch lock off (%s)", why);
}

// `viewer` (a Key Editor, may be null) is only for the lazy re-read of the anchor pitch.
bool pitchLockActive(cb::Viewer* viewer)
{
    if (!g_pitchLockOn) return false;
    refreshAnchorPitchFromViewer(viewer);
    if (!g_template.hasAnchorPitch()) { pitchLockOff("no template anchor pitch"); return false; }
    return true;
}

void logOversizedOnce(int32_t rawCount)
{
    if (!g_loggedOversized && g_H && g_H->log) {
        g_loggedOversized = true;
        g_H->log(g_H, CU_LOG_INFO,
                 "selection exceeds %zu-note group cap (count=%d); leaving template unchanged",
                 kMaxGroupTemplateNotes, rawCount);
    }
}

int32_t toolbarVelocityNow()
{
    cb::IntValue* box = g_toolbarVelBox.load(std::memory_order_acquire);
    return box ? mi::intValue(box) : -1;
}

// velocityGiven: the user just gave a velocity to the note (v2 "latest change wins": the template side wins).
void captureSingleNoteWithCtx(cb::Note* note, cb::EditCtx* ctx, bool recordAsCapturedId = false, bool velocityGiven = false)
{
    if (!note || !ctx || !ev::isMidiNote(note)) return;
    double st = 0.0, lenTicks = 0.0;
    if (!ev::partSpanToTicks(ctx, ev::noteStart(note), ev::noteLength(note), st, lenTicks)) return;

    g_selSuppressor.clear();
    g_lastGroupSnapshot.clear();
    if (recordAsCapturedId) {
        g_lastCapturedIds.set({ cb::idOf(note) });
    } else {
        g_lastCapturedIds.clear();
    }
    TemplateState next = g_template;
    if (captureSingleNote(next, lenTicks, ev::noteVelocity(note), ev::notePitch(note), cb::idOf(note))) {
        publishTemplateState(next);
        g_history.touched(g_inMouseDown > 0);
        if (velocityGiven) g_velArbiter.onTemplateVelocityGiven();
    }
}

// Unified commit handler for all verified interactive Key / In-Place / List Editor
// resize and velocity edits. Runs on the UI thread after Cubase commits the batch.
// velocityGiven: the edit gave a velocity to the note(s) (v2 "latest change wins": template side wins).
void finishInteractiveEdit(cb::Viewer* viewer, cb::Note* singleHintNote, cb::EditCtx* singleHintCtx, bool velocityGiven = false)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread()) return;
    if (g_undoScope.active() || g_scope.depth > 0) return;
    if (!viewer || ev::isDrumViewer(viewer)) return;

    // Unselected note edit (e.g., sweeping an unselected bar in Velocity Lane or trimming
    // an unselected note with the Trim tool) -> capture that note as single-note template.
    const bool hintIsNote = singleHintNote && ev::isMidiNote(singleHintNote);
    if (finishEditFirstStep(hintIsNote, hintIsNote && ev::noteSelected(singleHintNote)) == FinishEditFirst::HintSingle) {
        cb::EditCtx* ctx = singleHintCtx ? singleHintCtx : ev::noteContext(viewer, singleHintNote);
        captureSingleNoteWithCtx(singleHintNote, ctx, /*recordAsCapturedId=*/false, velocityGiven);
        return;
    }

    // Selected note or multi-note group edit: re-capture atomically from the live selection
    // with per-note edit context (handles stamped, moved, transposed, and left-edge-resized
    // groups cleanly in one pass without mid-batch anchor drift).
    std::vector<RawNote> notes;
    std::vector<uint64_t> ids;
    bool exceededCap = false;
    if (!ev::selectedNotes(viewer, notes, ids, exceededCap)) {
        switch (finishEditWhenSelectionUnusable(exceededCap, hintIsNote)) {
        case FinishEditFallback::Oversized: {
            g_lastGroupSnapshot.clear();
            g_lastCapturedIds.clear();
            cb::Selection* sel = ev::selectionOf(viewer);
            logOversizedOnce(sel ? ev::selectionCount(sel) : -1);
            g_history.deselected(g_inMouseDown > 0);
            break;
        }
        case FinishEditFallback::HintSingle: {
            cb::EditCtx* ctx = singleHintCtx ? singleHintCtx : ev::noteContext(viewer, singleHintNote);
            captureSingleNoteWithCtx(singleHintNote, ctx, /*recordAsCapturedId=*/false, velocityGiven);
            break;
        }
        case FinishEditFallback::Nothing:
            break;
        }
        return;
    }

    g_loggedOversized = false;
    g_selSuppressor.clear();

    TemplateState next = g_template;
    if (captureSelection(next, g_lastGroupSnapshot, notes, liveSettings().groupTemplate)) {
        g_lastCapturedIds.set(ids);
        publishTemplateState(next);
        g_history.edited(next, ids, g_inMouseDown > 0);
        if (velocityGiven) g_velArbiter.onTemplateVelocityGiven();
    } else {
        g_lastCapturedIds.clear();
    }
}

// The selected notes become the template: a new selection, or a click on one that raised no event.
void captureSelected(const std::vector<RawNote>& notes, const std::vector<uint64_t>& ids)
{
    TemplateState next = g_template;
    if (captureSelection(next, g_lastGroupSnapshot, notes, liveSettings().groupTemplate)) {
        g_lastCapturedIds.set(ids);
        publishTemplateState(next);
        g_history.framed(next, ids, g_inMouseDown > 0);
        // Selecting note(s) puts their velocity(ies) on the template side (v2 "latest change wins") - unless every
        // velocity equals the toolbar box (a note Cubase just inserted and auto-selected): nothing was given then.
        if (templateVelocityDiffers(next, toolbarVelocityNow())) g_velArbiter.onTemplateVelocityGiven();
    } else {
        g_lastCapturedIds.clear();
    }
}

// MSelection::ChangeEvent (every selection change in Cubase, UI thread): `sender` is the object that changed it.
void onSelectionChange(cb::Object* sender)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread()) return;
    if (g_scope.depth > 0 || g_undoScope.active()) return;

    cb::Viewer* viewer = ev::midiViewerOf(sender);
    if (!viewer) return;

    cb::Selection* sel = ev::selectionOf(viewer);
    if (!sel) return;

    int32_t count = ev::selectionCount(sel);
    std::vector<RawNote> notes;
    std::vector<uint64_t> noteIds;
    bool exceededCap = false;
    const bool collected = count > 0 && ev::selectedNotes(viewer, notes, noteIds, exceededCap);

    // selection event rules: cuantify_logic.h classifySelectionEvent (count, collection, suppressor, id cache, in that order)
    switch (classifySelectionEvent(count, collected, exceededCap, noteIds, g_selSuppressor, g_lastCapturedIds)) {
    case SelectionEvent::Cleared:
        g_loggedOversized = false;
        g_selSuppressor.clear();
        g_lastCapturedIds.clear();
        g_lastGroupSnapshot.clear();
        g_lastSelIds.clear();
        g_history.deselected(g_inMouseDown > 0);
        return;
    case SelectionEvent::OversizedCap:
        g_lastGroupSnapshot.clear();
        g_selSuppressor.clear();
        g_lastCapturedIds.clear();
        logOversizedOnce(count);
        g_history.deselected(g_inMouseDown > 0);
        return;
    case SelectionEvent::NotUsable:
        return;
    case SelectionEvent::Suppressed:
        // Persistent multi-set filter: keeps suppression armed across repeated ChangeEvents
        // emitted by PKeyEditViewer + paired Velocity Lane / CC lanes / List Editor,
        // Chord tool inserts, and multi-viewer Undo/Redo restores.
        g_loggedOversized = false;
        g_lastSelIds = noteIds;
        applyAnchorPitchRefresh(notes); // a stamped group moved / transposed in place
        return;
    case SelectionEvent::SameMembership:
        // Same-membership refresh filter: MTimeView::postSelChange and List Editor sync
        // re-emit ChangeEvent without membership changes (e.g., after MIDI Functions or matrix refresh).
        // Interactive length/velocity edits update g_template explicitly via finishInteractiveEdit.
        g_loggedOversized = false;
        g_lastSelIds = noteIds;
        applyAnchorPitchRefresh(notes);
        return;
    case SelectionEvent::Changed:
        g_loggedOversized = false;
        g_lastSelIds = noteIds;
        break;
    }

    captureSelected(notes, noteIds);
}

// ---------------------------------------------------------------------------
// v2 hover ghost: what a Draw click would insert, drawn translucent inside Cubase's own note painting
// ---------------------------------------------------------------------------
constexpr int      kGhostDiagBudget    = 8;      // geometry cross-checks against Cubase's own getEventRect

// One ghost note as plain values (me::GhostNote). Geometry is kept in project time + displayed pitch and turned into
// pixels at paint time, so zooming or scrolling while the mouse is still keeps the ghost on the grid.
using GhostNoteModel = me::GhostNote;

struct GhostState {
    bool                        visible = false;
    cb::Viewer*                 viewer  = nullptr; // identity of the viewer showing the ghost; the dtor hook drops it
    GhostKey                    key;
    std::vector<GhostNoteModel> notes;
    int                         lockSpot = -1;     // where the padlock is (lockSpot of the logic), set by the first paint that shows room for it
};

GhostState  g_ghost;
HoverAsk             g_hoverAsk;       // what the hover's group pitches below were asked for (hoverAnswerStillGood)
std::vector<int32_t> g_hoverPitches;
bool        g_ghostBroken   = false;   // an exception inside a Cubase call switched the ghost off for this session
cb::Viewer* g_hoverViewer   = nullptr; // the Key Editor the pointer is over (null after leave / mouse-down / viewer dtor) and the
int32_t     g_hoverPt[2]    = { 0, 0 };// pointer there (view coordinates): a Shift press / release re-evaluates the ghost from here
POINT       g_hoverScreen   = { 0, 0 };// the cursor in screen coordinates at that hover (a different one = the pointer has left)
cb::Viewer* g_pressViewer   = nullptr; // the Key Editor last clicked, the point and the cursor of that click: until the mouse moves
int32_t     g_pressPt[2]    = { 0, 0 };// again the pointer is still over that editor, though the hover ended with the click
POINT       g_pressScreen   = { 0, 0 };
int         g_ghostDiagLeft = kGhostDiagBudget;
int         g_ghostDiagLeftStock = kGhostDiagBudget; // the same cross-check for the stock ghost (other Length Quantize values)

inline bool anyMouseButtonDown()
{
    return ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0;
}

inline bool altKeyDown()
{
    return (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
}

// A click here would start the note-insert gesture: the Draw tool, or the Object Selection tool with Alt held
// (toolInsertsOnClick). The caller tests "pointer over a note" separately.
inline bool viewerToolInserts(cb::Viewer* viewer, bool altHeld)
{
    cb::Tool* tool = me::currentTool(viewer);
    return tool && toolInsertsOnClick(me::isDrawTool(tool), me::isSelectTool(tool), altHeld);
}

// locked: the ghost carries the pitch lock mark; every place it may take is repainted, so the clip of that paint tells which
// of them is visible.
void ghostInvalidate(cb::Viewer* viewer, const std::vector<GhostNoteModel>& notes, bool locked)
{
    std::vector<PxRect> rc;
    if (!viewer || !me::noteRects(viewer, notes, rc)) return;
    PxRect u = rc[0];
    for (size_t i = 1; i < rc.size(); ++i) u = unionRect(u, rc[i]);
    for (int spot = 0; locked && spot < kLockSpots; ++spot) u = unionRect(u, lockChip(rc[0], spot));
    u = inflateRect(u, ghost::kInvalidatePad);
    me::invalidate(viewer, u);
}

// Drops the ghost without touching the viewer (viewer is being destroyed, or the mod shuts down).
void ghostForget()
{
    g_ghost.visible = false;
    g_ghost.viewer  = nullptr;
    g_ghost.key     = GhostKey{};
    g_ghost.notes.clear();
    g_ghost.lockSpot = -1;
}

void ghostHide(const char* why)
{
    if (!g_ghost.visible) return;
    cb::Viewer* viewer = g_ghost.viewer;
    const bool locked = g_ghost.key.pitchLock;
    std::vector<GhostNoteModel> old;
    old.swap(g_ghost.notes);
    ghostForget(); // state first: the repaint requested below must see no ghost
    if (viewer) ghostInvalidate(viewer, old, locked);
    g_H->log(g_H, CU_LOG_DEBUG, "ghost hidden: %s", why); // every hover change: only with the log level "debug"
}

// Start-up proof for the velocity hook: the toolbar Insert Velocity box exists and is the Binding::IntValue it must be.
void logToolbarVelocityBox()
{
    cb::IntValue* box = mi::toolbarVelocityBox();
    int32_t v = box ? mi::intValue(box) : -1;
    g_lastToolbarVel = v;
    g_toolbarVelBox.store(box, std::memory_order_release);
    g_H->log(g_H, CU_LOG_INFO, "toolbar Insert Velocity box: IntValue %p (%s), value %d, latest-wins starts on the toolbar",
             static_cast<void*>(box), box && mi::isIntValue(box) ? "Binding::IntValue" : "UNEXPECTED class", v);
}

// Start-up proof (no viewer needed): the scratch note builds, and the setters the ghost relies on round-trip.
void ghostSelfCheck()
{
    if (!me::ensureScratchNote()) {
        g_ghostBroken = true;
        return;
    }
    me::ScratchReadback r;
    if (!me::scratchReadback(r)) {
        g_ghostBroken = true;
        g_H->log(g_H, CU_LOG_ERROR, "ghost off: scratch note setters raised exception 0x%08lX",
                 static_cast<unsigned long>(cb::lastFault()));
        return;
    }
    bool ok = r.pitch == 72 && r.velocity == 33 && std::fabs(r.start - 123.5) < 1e-9 && std::fabs(r.length - 7.25) < 1e-9;
    g_H->log(g_H, ok ? CU_LOG_INFO : CU_LOG_WARN,
             "ghost self-check: scratch note pitch=%d velocity=%d start=%.2f length=%.2f (set 72 33 123.50 7.25) %s; transpose display flag=%d",
             r.pitch, r.velocity, r.start, r.length, ok ? "round-trips" : "DOES NOT round-trip",
             me::transposeFlagForLog());
    if (r.pitch != 72) g_ghostBroken = true;
}

// A ghost removed from inside the paint hook cannot ask the view to repaint there (invalidRect from paint is
// unsafe): the state goes at once and the repaint request is posted to run after the paint.
struct DeferredInvalidate {
    cb::Viewer*                 viewer = nullptr;
    std::vector<GhostNoteModel> notes;
    bool                        locked = false;
};
DeferredInvalidate g_deferredInv;

void __cdecl runDeferredInvalidate(void*)
{
    cb::Viewer* viewer = g_deferredInv.viewer;
    std::vector<GhostNoteModel> notes;
    notes.swap(g_deferredInv.notes);
    g_deferredInv.viewer = nullptr;
    if (viewer && g_active.load(std::memory_order_acquire) && onUiThread()) ghostInvalidate(viewer, notes, g_deferredInv.locked);
}

void ghostDropFromPaint(const char* why)
{
    if (!g_ghost.visible) return;
    g_deferredInv.viewer = g_ghost.viewer;
    g_deferredInv.notes.swap(g_ghost.notes);
    g_deferredInv.locked = g_ghost.key.pitchLock;
    ghostForget();
    g_H->log(g_H, CU_LOG_DEBUG, "ghost hidden: %s", why); // every hover change: only with the log level "debug"
    if (g_H->postToUi) g_H->postToUi(g_H, &runDeferredInvalidate, nullptr);
}

void ghostBreak(const char* what, bool fromPaint = false)
{
    g_ghostBroken = true;
    g_H->log(g_H, CU_LOG_ERROR, "ghost off for this session: exception 0x%08lX in %s",
             static_cast<unsigned long>(cb::lastFault()), what);
    if (fromPaint) ghostDropFromPaint("exception in a Cubase call");
    else           ghostHide("exception in a Cubase call");
}

bool askScaleSnap(void* viewer, int32_t& pitch, double projTime, int32_t delta)
{
    return me::scaleSnapPitch(static_cast<cb::Viewer*>(viewer), pitch, projTime, delta);
}

// The stored pitches of the template group with its anchor at anchorPartStart on anchorPitch, one per item: the ghost, the stamp
// and the Alt pitch drag all ask here. With Cubase's Snap Pitch Editing on the group moves inside the scale (scaleGroupPitches);
// off, or while the pitch lock holds the anchor, every note keeps its interval. Empty when the template is no group.
std::vector<int32_t> groupPitchesAt(cb::Viewer* viewer, cb::EditCtx* ctx, const TemplateState& tpl, double anchorPartStart,
                                    int32_t anchorPitch, bool pitchLocked)
{
    if (!tpl.isGroup() || pitchLocked || !me::scaleSnapOn(viewer)) return plainGroupPitches(tpl, anchorPitch);

    const bool transposed = me::transposeDisplayActive(viewer);
    std::vector<GroupNotePlace> places(tpl.items.size());
    for (size_t i = 0; i < places.size(); ++i) {
        double partStart = 0.0, partLen = 0.0;
        if (!ev::ticksOffsetToPartSpan(ctx, anchorPartStart, tpl.items[i].dtTicks, tpl.items[i].lengthTicks, partStart, partLen)) continue;
        GroupNotePlace& at = places[i];
        at.projTime = scaleTime(ev::partToProject(ctx, partStart));
        at.usable   = std::isfinite(at.projTime);
        if (at.usable && transposed) at.displayOffset = me::transposeOffset(viewer, ctx, at.projTime);
    }
    return scaleGroupPitches(tpl, anchorPitch, places, me::keyboardFolded(viewer), &askScaleSnap, viewer);
}

// Builds the ghost notes for a Draw click at the snapped time, the anchor on storedAnchorPitch and a group on groupPitches. False
// when nothing would be inserted (out of range, hidden by a folded keyboard, no usable length).
bool buildGhostModel(cb::Viewer* viewer, cb::EditCtx* ctx, const TemplateState& tpl, double snapped, int32_t storedAnchorPitch,
                     const std::vector<int32_t>& groupPitches, bool useTemplateVelocity, int32_t toolbarVelocity,
                     std::vector<GhostNoteModel>& out)
{
    out.clear();
    GhostPlan plan = buildGhostPlan(tpl, storedAnchorPitch, groupPitches, useTemplateVelocity, toolbarVelocity);
    if (plan.notes.empty()) return false;

    double anchorPartStart = ev::projectToPart(ctx, snapped);
    if (!std::isfinite(anchorPartStart)) return false;

    const ghost::Place place = ghost::placeIn(viewer, ctx);
    out.reserve(plan.notes.size());

    for (const auto& n : plan.notes) {
        double pStart = anchorPartStart, pLen = 0.0;
        if (n.lengthTicks <= 0.0) {
            // No template (or another Length Quantize value): the stock length from the viewer (scope inactive -> stock path).
            if (!mi::stockInsertLength(viewer, ctx, anchorPartStart, n.pitch, pLen)) return false;
        } else if (!ev::ticksOffsetToPartSpan(ctx, anchorPartStart, n.dtTicks, n.lengthTicks, pStart, pLen)) {
            continue;
        }

        GhostNoteModel m;
        switch (ghost::make(place, pStart, pLen, n.pitch, n.velocity, m)) {
        case ghost::Made::NotShown:
            continue;
        case ghost::Made::NoColour:
            ghostBreak("PMidiViewer::getEventColor");
            out.clear();
            return false;
        case ghost::Made::Yes:
            break;
        }
        out.push_back(std::move(m));
    }
    return !out.empty();
}

// Hover handler: runs after Cubase's own onMouseMove of a PMidiViewer (every mouse move; cheap exits first).
void ghostOnMove(cb::Viewer* viewer, const int32_t* pt)
{
    if (g_ghostBroken || !viewer || !pt || !onUiThread()) return;

    if (!me::isKeyEditor(viewer)) return;  // Drum / List editors share the slot
    fxui::editorUsed(viewer);
    g_hoverViewer = viewer;
    g_hoverPt[0]  = pt[0];
    g_hoverPt[1]  = pt[1];
    GetCursorPos(&g_hoverScreen);
    g_pressViewer = nullptr;
    // Settings are read whatever Length Quantize is selected (liveSettings: a file read at most every 250 ms).
    const bool cuantifyOn = viewerSnapIsCuantify(viewer);
    const int32_t snapIdx = mi::viewerSnapIndex(viewer);
    // hoverEarlyGate (cuantify_logic.h): setting, Length Quantize value, Cubase's own onMouseDown on the stack (ignore), button down.
    HoverVerdict gate = hoverEarlyGate(liveSettings().ghost, liveSettings().ghostOtherValues, cuantifyOn,
                                       g_inMouseDown > 0, g_inMouseDown > 0 ? false : anyMouseButtonDown());
    if (gate.kind == HoverVerdict::Kind::Hide)   { ghostHide(gate.reason); return; }
    if (gate.kind == HoverVerdict::Kind::Ignore) return;

    if (fxui::openIn(viewer)) { ghostHide("note effects"); return; }
    if (me::noteExpressionActive(viewer)) { ghostHide(kHoverNoteExpression); return; }
    if (!viewerToolInserts(viewer, altKeyDown())) { ghostHide(kHoverToolNoInsert); return; }

    // A click on an existing note edits that note instead of inserting.
    if (me::hitTestNote(viewer, pt)) { ghostHide(kHoverOverNote); return; }

    if (!me::ensureScratchNote()) { ghostHide(kHoverNoScratchNote); return; }
    cb::TimeScale* scale = me::timeScale(viewer);
    if (!scale) { ghostHide(kHoverNoTimeScale); return; }

    double rawTime = 0.0;
    if (!me::pixelToTime(scale, pt[0], rawTime)) { ghostHide(kHoverNoTimeAtPointer); return; }
    if (!hoverTimeUsable(rawTime)) { ghostHide(kHoverBeforeStart); return; }

    // The part under the pointer receives the note (MEventViewer::onMouseDown re-targets it when several parts show).
    cb::EditCtx* ctx = ev::activeContext(viewer);
    if (me::contextCount(viewer) > 1) {
        int32_t rowPitch = me::yToPitch(viewer, pt[1]);
        cb::EditCtx* target = me::contextAtPoint(viewer, rawTime, rowPitch);
        if (target) ctx = target;
    }
    if (!ctx) { ghostHide(kHoverNoEditContext); return; }

    double snapped = me::snapPosition(viewer, rawTime, pt[1]);
    if (!hoverTimeUsable(snapped)) { ghostHide(kHoverBeforeStart); return; }
    int32_t displayed = me::yToPitchSnapped(viewer, pt[1], snapped);

    // Another Length Quantize value: one stock note (Cubase's own insert length at this position for that value, the
    // toolbar Insert Velocity). No template, no group, no pitch lock: those stay Cuantify-only.
    const TemplateState noTemplate;
    const TemplateState& tpl = cuantifyOn ? g_template : noTemplate;
    bool useTplVel = cuantifyOn && templateVelocityWins();
    int32_t toolbarVel = mi::original::getInsertVelocity(viewer, displayed);

    // The pitch lock keeps the template anchor's pitch: the ghost sits on that row while the lock is on (pitchLockActive
    // re-reads the anchor on every call: a keyboard pitch edit moves the notes without a mouse move).
    bool lockOn = cuantifyOn && pitchLockActive(viewer);
    int32_t lockedPitch = lockedAnchorPitch(tpl, lockOn);

    // A stock ghost's length changes with the Quantize grid even within one cell: it is part of the key.
    double stockLen = 0.0;
    if (!tpl.hasValue() && !mi::stockInsertLength(viewer, ctx, ev::projectToPart(ctx, snapped), displayed, stockLen)) {
        ghostHide(kHoverNoStockLength);
        return;
    }

    // The pitch lock puts the anchor on its stored pitch instead of the pointer's row.
    int32_t storedAnchor = lockedPitch;
    if (lockedPitch == kNoAnchorPitch) {
        storedAnchor = displayed - (me::transposeDisplayActive(viewer) ? me::transposeOffset(viewer, ctx, snapped) : 0);
    }
    // Asked on every move (a large group: on every new cell, row or age, see HoverAsk): the scale and the chord track change without
    // telling the mod.
    HoverAsk ask;
    ask.atMs        = GetTickCount64();
    ask.viewerKey   = reinterpret_cast<uintptr_t>(viewer);
    ask.ctxKey      = static_cast<uintptr_t>(cb::idOf(ctx));
    ask.tplSeq      = g_templateSeq;
    ask.snapped     = snapped;
    ask.anchorPitch = storedAnchor;
    ask.scaleOn     = tpl.isGroup() && me::scaleSnapOn(viewer);
    ask.pitchLock   = lockedPitch != kNoAnchorPitch;
    ask.transposed  = me::transposeDisplayActive(viewer);
    ask.folded      = me::keyboardFolded(viewer);
    if (!hoverAnswerStillGood(g_hoverAsk, ask, tpl.items.size()) || g_hoverPitches.size() != tpl.items.size()) {
        g_hoverPitches = groupPitchesAt(viewer, ctx, tpl, ev::projectToPart(ctx, snapped), storedAnchor, ask.pitchLock);
        g_hoverAsk     = ask;
    }
    const std::vector<int32_t>& groupPitches = g_hoverPitches;

    const GhostKey key = makeGhostKey(snapped, displayed, lockedPitch, cuantifyOn, g_templateSeq, snapIdx, useTplVel, toolbarVel,
                                      static_cast<uintptr_t>(cb::idOf(ctx)), stockLen, groupPitches);
    if (g_ghost.visible && g_ghost.viewer == viewer && g_ghost.key == key) return; // nothing changed

    std::vector<GhostNoteModel> model;
    if (!buildGhostModel(viewer, ctx, tpl, snapped, storedAnchor, groupPitches, useTplVel, toolbarVel, model)) {
        ghostHide(g_ghostBroken ? "exception in a Cubase call" : "nothing would be inserted here");
        return;
    }

    bool wasVisible = g_ghost.visible;
    if (wasVisible && g_ghost.viewer != viewer) {
        ghostHide("pointer moved to another editor");
        wasVisible = false;
    }
    std::vector<GhostNoteModel> old;
    old.swap(g_ghost.notes);
    const bool oldLocked = g_ghost.key.pitchLock;
    g_ghost.viewer  = viewer;
    g_ghost.key     = key;
    g_ghost.notes   = std::move(model);
    g_ghost.visible = true;
    g_ghost.lockSpot = -1;
    if (!old.empty()) ghostInvalidate(viewer, old, oldLocked);
    ghostInvalidate(viewer, g_ghost.notes, key.pitchLock);

    if (!wasVisible) {
        g_H->log(g_H, CU_LOG_DEBUG,
                 "ghost shown: %zu note(s) at project time %.3f, row %d (stored pitch %d%s), %s, velocity from %s (toolbar %d), %zu part(s), Length Quantize %d%s",
                 g_ghost.notes.size(), snapped, displayed, storedAnchor, key.pitchLock ? ", pitch lock" : "",
                 tpl.isGroup() ? "group template" : (tpl.hasValue() ? "single template" : "no template (stock length)"),
                 useTplVel ? "template" : "toolbar", clampVelocity(toolbarVel),
                 static_cast<size_t>(me::contextCount(viewer)), snapIdx, cuantifyOn ? " (Cuantify)" : " (stock ghost)");
    }

    int& diagLeft = cuantifyOn ? g_ghostDiagLeft : g_ghostDiagLeftStock;
    if (diagLeft > 0 && !wasVisible) {
        // Cross-check our rectangle of the anchor against Cubase's own getEventRect for the same note.
        --diagLeft;
        std::vector<PxRect> mine;
        me::NoteProbe probe;
        probe.viewer   = viewer;
        probe.ctx      = ctx;
        probe.pitch    = storedAnchor;
        probe.velocity = clampVelocity(toolbarVel);
        double anchorPart = ev::projectToPart(ctx, snapped);
        probe.start    = anchorPart;
        probe.length   = std::max(0.0, ev::projectToPart(ctx, g_ghost.notes[0].projEnd) - anchorPart);
        if (me::noteRects(viewer, g_ghost.notes, mine) && me::cubaseNoteRect(probe)) {
            bool match = ghostGeometryMatches(mine[0], probe.rect);
            g_H->log(g_H, match ? CU_LOG_INFO : CU_LOG_WARN,
                     "ghost geometry check: ours=[%d,%d,%d,%d] cubase=[%d,%d,%d,%d] %s",
                     mine[0].l, mine[0].t, mine[0].r, mine[0].b,
                     probe.rect[0], probe.rect[1], probe.rect[2], probe.rect[3], match ? "match" : "MISMATCH (anchor row/width differ)");
        } else {
            g_H->log(g_H, CU_LOG_WARN, "ghost geometry check skipped (getEventRect on the scratch note failed, 0x%08lX)",
                     static_cast<unsigned long>(cb::lastFault()));
        }
    }
}

// The padlock beside the anchor: the square in the opaque note colour with the note's black border, the lock in the colour
// Cubase would write on it.
void paintLockMark(const paint::Pass& pass, const LockMark& mark, const uint16_t body[4])
{
    const uint16_t fill[4]   = { body[0], body[1], body[2], kOpaque16 };
    const uint16_t border[4] = { 0, 0, 0, kOpaque16 };
    const uint16_t c         = blackTextOn(body) ? 0 : kOpaque16;
    const uint16_t ink[4]    = { c, c, c, kOpaque16 };
    const int32_t  chip[4]   = { mark.chip.l, mark.chip.t, mark.chip.r, mark.chip.b };
    paint::fillRect(pass, chip, fill);
    const PxRect parts[] = { mark.body, mark.bow[0], mark.bow[1], mark.bow[2] };
    for (const PxRect& r : parts) {
        const int32_t rect[4] = { r.l, r.t, r.r, r.b };
        paint::fillRect(pass, rect, ink);
    }
    paint::frameRectClipped(pass, chip, chip, border, ghost::kBorderWidthPx);
}

// Paint: after Cubase drew the real notes, before the playhead and part borders (drawForeground).
void paintGhostImpl(cb::Viewer* viewer, cb::PortDevice* port, const int32_t* dirty)
{
    std::vector<PxRect> rc;
    if (!me::noteRects(viewer, g_ghost.notes, rc)) return;
    PxRect dirtyR{ dirty[0], dirty[1], dirty[2], dirty[3] };

    paint::Pass pass;
    if (!paint::begin(port, pass)) return;
    if (!me::drawsRectangularNotes(viewer)) {
        return; // not rectangular notes: Cubase paints those through a shape path; no home-made look
    }

    ghost::paint(pass, viewer, g_ghost.notes, rc, dirtyR);

    if (g_ghost.key.pitchLock) {
        if (g_ghost.lockSpot < 0) g_ghost.lockSpot = lockSpot(rc, paint::currentClip(pass));
        const LockMark mark = lockMark(lockChip(rc[0], std::max(g_ghost.lockSpot, 0)));
        if (rectsIntersect(mark.chip, dirtyR, ghost::kDirtyPad)) paintLockMark(pass, mark, g_ghost.notes[0].body);
    }
}

// ---------------------------------------------------------------------------
// The short reason at the pointer when a key command did nothing: a line in the tooltip colours, painted in the
// Key Editor with the note name font; it goes by itself, on a click and on the next toggle.
// ---------------------------------------------------------------------------
constexpr UINT     kHintMs         = 3000;
constexpr uint16_t kHintFill16[4]  = { 0xFFFF, 0xFFFF, 0xE1E1, kOpaque16 };  // #FFFFE1
constexpr uint16_t kHintInk16[4]   = { 0, 0, 0, kOpaque16 };

struct HintState {
    cb::Viewer*     viewer = nullptr;  // null = no hint; the dtor hook drops it
    const char16_t* text   = nullptr;  // a literal of pitchLockRefusalHint or groupRecallHint
    int32_t         pt[2]  = { 0, 0 };
    int32_t         width  = 0;        // of the text
    PxRect          area;              // hintArea: what is repainted
    PxRect          box;               // hintBox, set by the first paint
    bool            placed = false;
    UINT_PTR        timer  = 0;
};
HintState g_hint;

// Drops the hint without touching the viewer (viewer is being destroyed, or the mod shuts down).
void hintForget()
{
    if (g_hint.timer) KillTimer(nullptr, g_hint.timer);
    g_hint = HintState{};
}

void hintHide()
{
    cb::Viewer* viewer = g_hint.viewer;
    const PxRect area = g_hint.area;
    hintForget();
    if (viewer) me::invalidate(viewer, area);
}

void CALLBACK onHintTimer(HWND, UINT, UINT_PTR, DWORD) { hintHide(); }

void hintShow(cb::Viewer* viewer, const int32_t pt[2], const char16_t* text)
{
    hintHide();
    if (g_namesOff) return;
    paint::NoteFont font;
    if (!paint::openNoteFont(font)) { namesBreak("the note name font"); return; }
    const float size = font.size;
    const int32_t width = paint::textWidth(font, text);
    if (width < 0) namesBreak("the text measurement");
    if (!paint::closeNoteFont(font)) namesBreak("the note name font");
    if (g_namesOff) return;

    g_hint.timer = SetTimer(nullptr, 0, kHintMs, &onHintTimer);
    if (!g_hint.timer) return;                                    // it could not go by itself
    g_hint.viewer = viewer;
    g_hint.text   = text;
    g_hint.pt[0]  = pt[0];
    g_hint.pt[1]  = pt[1];
    g_hint.width  = width;
    g_hint.area   = hintArea(pt[0], pt[1], width, size);
    me::invalidate(viewer, g_hint.area);
}

void paintHintImpl(cb::PortDevice* port, const int32_t* dirty)
{
    if (g_namesOff || !rectsIntersect(g_hint.area, PxRect{ dirty[0], dirty[1], dirty[2], dirty[3] }, ghost::kDirtyPad)) return;
    paint::Pass pass;
    paint::NoteFont font;
    if (!paint::begin(port, pass)) return;
    if (!paint::openNoteFont(font)) { namesBreak("the note name font"); return; }
    if (!g_hint.placed) {
        g_hint.box    = hintBox(g_hint.pt[0], g_hint.pt[1], g_hint.width, font.size, paint::currentClip(pass));
        g_hint.placed = true;
    }
    const int32_t rect[4] = { g_hint.box.l, g_hint.box.t, g_hint.box.r, g_hint.box.b };
    paint::fillRect(pass, rect, kHintFill16);
    if (!paint::drawNoteText(pass, font, g_hint.text, g_hint.box, kHintInk16)) namesBreak("the hint painting");
    if (!paint::closeNoteFont(font)) namesBreak("the note name font");
}

bool paintHintSeh(cb::PortDevice* port, const int32_t* dirty)
{
    __try {
        paintHintImpl(port, dirty);
        return true;
    } __except (cb::recordFault(GetExceptionCode()), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool paintGhostSeh(cb::Viewer* viewer, cb::PortDevice* port, const int32_t* dirty)
{
    __try {
        paintGhostImpl(viewer, port, dirty);
        return true;
    } __except (cb::recordFault(GetExceptionCode()), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------------------
// Hook handlers (the adapter's detours call these; each calls the original through <category>::original)
// ---------------------------------------------------------------------------

// 1. PLengthSnapValue::toString
void onSnapToString(cb::SnapValue* self, cb::Text* out)
{
    if (g_active.load(std::memory_order_acquire) && self && out && self == mi::globalSnap()) {
        int32_t val = mi::snapValue(self);
        if (val == kCuantifySnapIndex) {
            bool isMenuEnum = snapFlagsAreMenuEnum(mi::snapFlags(self));
            std::u16string label = formatLengthSnapLabelU16(isMenuEnum, refreshAndGetZhUi());
            mi::assignText(out, label.c_str());
            return;
        }
    }
    mi::original::snapToString(self, out);
}

// 2. PLengthSnapValue::setInt
void onSnapSetInt(cb::SnapValue* self, int32_t value)
{
    mi::original::snapSetInt(self, value);
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || !self) return;
    if (self != mi::globalSnap()) return;

    // A new Length Quantize value changes what a click inserts: the next hover move rebuilds the ghost.
    uint32_t flags = mi::snapFlags(self);
    if (snapChangeHidesGhost(g_ghost.visible, flags)) ghostHide("Length Quantize changed");

    ++g_setIntSeq;

    // menu enumeration temp swaps and the mod's own / persistence-read writes are ignored (classifySnapChange)
    int32_t curVal = mi::snapValue(self);
    SnapChange change = classifySnapChange(g_inPersistenceRead > 0, g_inInternalSetInt > 0, flags, curVal, g_settings.selected);
    if (change == SnapChange::Selected || change == SnapChange::Deselected) {
        const bool isSelected = (change == SnapChange::Selected);
        persistSelectedSetting(isSelected);
        g_H->log(g_H, CU_LOG_INFO, "Length Quantize %s (value=%d)", isSelected ? "-> Cuantify" : "left Cuantify", curVal);
    }
}

// 3. PLengthSnapValue::fromString (called on the value's IValue sub-object)
// "Set Insert Length ..." key commands while Cuantify is selected behave as if Quantize Link (0) was selected.
void onSnapFromString(cb::Object* iface, const void* strArg)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || !iface) {
        mi::original::snapFromString(iface, strArg);
        return;
    }
    cb::SnapValue* owner = mi::snapOfValueInterface(iface);
    if (owner != mi::globalSnap()) {
        mi::original::snapFromString(iface, strArg);
        return;
    }

    if (mi::snapValue(owner) != kCuantifySnapIndex) {
        mi::original::snapFromString(iface, strArg);
        return;
    }

    uint64_t seqBefore = g_setIntSeq;
    mi::setSnapValueSilently(owner, kQuantizeLinkIndex);
    mi::original::snapFromString(iface, strArg);

    // If fromString left value untouched without calling setInt, restore index 25.
    if (fromStringRestoresCuantify(mi::snapValue(owner), seqBefore, g_setIntSeq)) {
        mi::setSnapValueSilently(owner, kCuantifySnapIndex);
    }
}

// 4. PMidiViewer::getInsertLength
double onGetInsertLength(cb::Viewer* viewer, double partStart, double draggedLen, int32_t pitch)
{
    if (!g_active.load(std::memory_order_acquire) || !viewer) {
        return mi::original::getInsertLength(viewer, partStart, draggedLen, pitch);
    }
    // No snap object (-1) or another index: stock.
    if (mi::viewerSnapIndex(viewer) != kCuantifySnapIndex) {
        return mi::original::getInsertLength(viewer, partStart, draggedLen, pitch);
    }

    cb::EditCtx* ctx = ev::activeContext(viewer);

    // Apply Cuantify template ONLY inside active note-insert gestures, before drag unlock,
    // on initial click (draggedLen <= 0.0), when a template exists.
    // CC-lane curves, Note-Expression curves, List drags, and post-threshold drags fall
    // through to stock Quantize Link (index 0) and can never hang.
    if (insertLengthFromTemplate(g_scope.active, g_scope.latch.unlocked, draggedLen, g_template.hasValue())) {
        double outLen = 0.0;
        if (ev::ticksToPartLength(ctx, partStart, g_template.anchorLengthTicks, outLen) && outLen > 0.0) {
            return outLen;
        }
    }

    // Lock-free per-viewer swap to a stack-local stock snap (value = 0).
    double stock = mi::originalInsertLengthStock(viewer, partStart, draggedLen, pitch);
    return sanitizeStockInsertLength(stock, ev::contextIsLinear(ctx));
}

// 5. PMidiLengthSnap::resolve — lock-free safety guard for all non-viewer consumers
double onSnapResolve(cb::LengthSnap* snap, double start, cb::Object* tempoMap, double draggedLen, void** ioQuant)
{
    if (g_active.load(std::memory_order_acquire) && snap && mi::lengthSnapIndex(snap) == kCuantifySnapIndex) {
        // Stack-local stock copy (value = 0 / Quantize Link): zero locks, zero mutation.
        return mi::originalResolveStock(snap, start, tempoMap, draggedLen, ioQuant);
    }
    return mi::original::snapResolve(snap, start, tempoMap, draggedLen, ioQuant);
}

// 6. PMidiViewer::getInsertVelocity
int32_t onGetInsertVelocity(cb::Viewer* viewer, int32_t pitch)
{
    if (g_active.load(std::memory_order_acquire) &&
        g_scope.active &&
        g_template.hasValue() &&
        viewerSnapIsCuantify(viewer) &&
        insertVelocityFromTemplate(g_scope.active, g_template.hasValue(), true, templateVelocityWins())) {
        return clampVelocity(g_template.anchorVelocity);
    }
    return mi::original::getInsertVelocity(viewer, pitch);
}

// The stamped notes are selected: when they are the group itself (same intervals, times, lengths, velocities), an edit of
// them edits that group's entry in the history.
void followStampedCopies(cb::Viewer* viewer, const std::vector<uint64_t>& stampedIds)
{
    std::vector<RawNote> notes;
    std::vector<uint64_t> ids;
    bool exceededCap = false;
    if (!ev::selectedNotes(viewer, notes, ids, exceededCap) || ids.size() != stampedIds.size() ||
        !std::is_permutation(ids.begin(), ids.end(), stampedIds.begin())) {
        return;
    }
    TemplateState copies;
    GroupSnapshot snapshot;
    if (captureSelection(copies, snapshot, notes, true)) g_history.stamped(copies, ids);
}

// 7. MidiNoteInsertionManipulator::Adapter::run
uint8_t onInsertRun(cb::InsertRun* run)
{
    if (!g_active.load(std::memory_order_acquire) || !run) {
        return mi::original::insertRun(run);
    }

    cb::Gesture*       state         = mi::runGesture(run);
    cb::ViewerAdapter* viewerAdapter = state ? mi::gestureViewerAdapter(state) : nullptr;
    cb::Viewer*        viewer        = mi::adapterViewer(viewerAdapter);

    bool isKeyEditor = viewer && me::isKeyEditor(viewer);
    bool active = isKeyEditor && viewerSnapIsCuantify(viewer);

    // A double-click insert (Object Selection tool, no Alt) reaches this same insert gesture; it follows Cuantify only
    // when the setting says so; off = fully stock (length, velocity, no stamp, no pitch lock, no chord audition).
    if (active && state && !liveSettings().doubleClickFollows) {
        cb::Tool* tool = me::currentTool(viewer);
        // The Alt counter (set once at mouse-down) tells Select + Alt (1) from a double-click (0); the modifier mask is
        // read again after the double-click wait and could have changed in between.
        int32_t altCounter = mi::gestureAltCounter(state);
        if (!insertGestureFollowsCuantify(false, tool && me::isSelectTool(tool), altCounter)) {
            active = false;
            g_H->log(g_H, CU_LOG_INFO, "double-click insert: stock (setting off), alt counter %d", altCounter);
        }
    }

    ScopedInsert scope(active, /*allowGroupStamp=*/active, /*isChord=*/false, state, viewer);
    uint8_t committed = mi::original::insertRun(run);

    if (committed && isKeyEditor && state) {
        if (g_scope.groupStamped) {
            // Re-arm persistent set-equality filter for surviving in-part stamped notes across
            // deferred MSelection::ChangeEvents from PKeyEditViewer + paired controller views.
            std::vector<uint64_t> stampedIds;
            stampedIds.reserve(1 + g_scope.extraNotes.size());
            if (g_scope.anchorNote) {
                stampedIds.push_back(cb::idOf(g_scope.anchorNote));
            }
            for (const auto& en : g_scope.extraNotes) {
                if (en.inPart && en.note) {
                    stampedIds.push_back(cb::idOf(en.note));
                }
            }
            g_selSuppressor.arm(stampedIds);
            g_lastCapturedIds.clear();
            g_lastGroupSnapshot.clear();
            releaseDroppedExtraNotes();
            // The stamped anchor (its final pitch, after an Alt drag) is the note last touched: the pitch lock follows it
            // (the set is the stamped notes that stayed in the part, fewer than the template when some were dropped).
            cb::Note* anchor = mi::gestureAnchor(state);
            if (anchor) {
                TemplateState next = g_template;
                if (setAnchorNote(next, ev::notePitch(anchor), cb::idOf(anchor), stampedIds.size())) {
                    publishTemplateState(next);
                }
            }
            followStampedCopies(viewer, stampedIds);
        } else {
            // Single-note insert (or Cuantify before first note touched, or stock mode):
            // capture the final drawn note's length & velocity as the single-note template.
            cb::Note*    note = mi::gestureAnchor(state);
            cb::EditCtx* ctx  = mi::gestureContext(state);
            captureSingleNoteWithCtx(note, ctx, /*recordAsCapturedId=*/true);
        }
    }
    return committed;
}

// Drops a stamped extra note whose pitch left 0..127 during an Alt-pitch drag (its command is then held by us).
bool dropStampedExtraNote(cb::Gesture* state, cb::Selection* sel, StampedExtraLive& en)
{
    if (!en.inPart || !en.note || !en.insertCmd || !state) return false;
    cb::CommandList* list = mi::gestureCommands(state);
    if (!list) return false;
    if (!mi::detachStamped(state, list, sel, en.note, en.insertCmd)) return false;
    en.inPart = false;
    return true;
}

// Puts a dropped extra note back when its pitch re-enters 0..127.
bool restoreStampedExtraNote(cb::Gesture* state, cb::EditCtx* ctx, cb::Selection* sel, StampedExtraLive& en,
                             int32_t targetPitch, int32_t anchorVelAfter)
{
    if (en.inPart || !en.note || !en.insertCmd || !state || !ctx || !g_scope.anchorNote) return false;
    cb::CommandList* list = mi::gestureCommands(state);
    if (!list) return false;

    // Synchronize pitch, velocity, start (in case of Shift-move), and length (in case of drag-length).
    ev::setNotePitch(en.note, targetPitch);
    ev::setNoteVelocity(en.note, computeRelativeVelocity(en.initVel, anchorVelAfter, g_scope.initAnchorVel));

    double anchorPartStart = ev::noteStart(g_scope.anchorNote);
    double anchorStartTicks = 0.0, curAnchorLenTicks = 0.0;
    double targetLenTicks = en.initLenTicks;
    if (g_scope.latch.unlocked &&
        ev::partSpanToTicks(ctx, anchorPartStart, ev::noteLength(g_scope.anchorNote), anchorStartTicks, curAnchorLenTicks)) {
        double deltaTicks = computeGroupResizeDelta(curAnchorLenTicks, g_scope.initAnchorLenTicks);
        targetLenTicks = applyGroupLengthDelta(en.initLenTicks, deltaTicks);
    }
    double newPartStart = 0.0, newPartLen = 0.0;
    if (ev::ticksOffsetToPartSpan(ctx, anchorPartStart, en.dtTicks, targetLenTicks, newPartStart, newPartLen)) {
        ev::setNoteStart(en.note, newPartStart);
        ev::setNoteLength(en.note, newPartLen);
    }

    if (!mi::reattachStamped(state, list, sel, en.note, en.insertCmd)) return false;
    en.inPart = true;
    return true;
}

// 7b. MidiNoteInsertionManipulator::computePitch: the stored pitch a click puts on the anchor note.
// Callers are onStart (the click) and onMove's Alt branch (pitch drag); only the click is overridden here (onGestureMove
// pins the pitch afterwards when the lock took effect). Everything that follows (note, undo item, audition, crosshair, Info line) reads the note's pitch.
int32_t onGesturePitch(cb::Gesture* state, int32_t mouseY, double projTime)
{
    if (g_active.load(std::memory_order_acquire) && g_scope.active && g_scope.inOnStart && state &&
        g_scope.state == state && onUiThread() && pitchLockActive(g_scope.viewer)) {
        // Inside an insert scope the gesture already is a click-insert (any tool, double-click included).
        int32_t locked = lockedAnchorPitch(g_template, true);
        if (locked != kNoAnchorPitch) {
            g_scope.pitchLocked = true; // onGestureMove keeps the pitch pinned for the rest of the gesture
            uint32_t mods = mi::gestureMods(state);
            g_H->log(g_H, CU_LOG_INFO, "pitch lock: engaged at the click, pitch %d (click mods 0x%X, live alt %d, alt counter %d)",
                     locked, mods, altKeyDown(), mi::gestureAltCounter(state));
            return locked;
        }
    }
    return mi::original::gesturePitch(state, mouseY, projTime);
}

// The viewer's chainAudition byte for the length of one scope: set while held, always put back.
struct ScopedChainAudition {
    cb::Viewer* viewer;
    uint8_t     saved;
    ScopedChainAudition(cb::Viewer* v, bool held) : viewer(v), saved(mi::setChainAudition(v, held)) {}
    ~ScopedChainAudition() { mi::restoreChainAudition(viewer, saved); }
    ScopedChainAudition(const ScopedChainAudition&) = delete;
    ScopedChainAudition& operator=(const ScopedChainAudition&) = delete;
};

// Sounds the stamped notes that start together with the anchor through Cubase's own PMidiViewer::audition, the way
// Ctrl+click on a note sounds a chord. held: they join the viewer's held list (chainAudition byte), which the stock
// end of the gesture (Adapter::run, event 2) stops with the anchor; otherwise one-shot, forced, length-clamped by
// Cubase. audition() does not test Acoustic Feedback itself, the adapter's switch is asked here. Rules: never stop one
// extra with audition(0, note) (a non-zero velocity stops the global anchor note instead); call after the stock code
// that retriggers the anchor (events 7 / 4 / 3 clear the list) and before Adapter::run returns.
void auditionStampedChord(cb::ViewerAdapter* viewerAdapter, cb::EditCtx* ctx, bool held)
{
    cb::Viewer* viewer = mi::adapterViewer(viewerAdapter);
    if (!viewer || !ctx || !g_scope.anchorNote || !mi::feedbackOn(viewerAdapter)) return;

    ScopedChainAudition chain(viewer, held);
    for (const auto& en : g_scope.extraNotes) {
        // A drop that failed (dropStampedExtraNote) leaves the note on the anchor's absolute pitch: not part of the chord.
        if (!en.inPart || !en.note) continue;
        if (!isChordAuditionMember(en.inPart, en.note != nullptr, en.dtTicks, en.targetPitch, ev::notePitch(en.note))) continue;
        mi::audition(viewer, en.note, ctx, held);
    }
}

// 8. MidiNoteInsertionManipulator::onStart
void onGestureStart(cb::Gesture* state)
{
    bool inScope = g_active.load(std::memory_order_acquire) && g_scope.active && state && g_scope.state == state;
    if (inScope) {
        g_scope.latch.reset(mi::gestureDownX(state));
        g_scope.inOnStart = true; // onGesturePitch may lock the anchor pitch now
    }

    mi::original::gestureStart(state);
    if (!inScope) return;
    g_scope.inOnStart = false;

    cb::Note*          anchorNote    = mi::gestureAnchor(state);
    cb::EditCtx*       ctx           = mi::gestureContext(state);
    cb::ViewerAdapter* viewerAdapter = mi::gestureViewerAdapter(state);
    cb::CommandList*   commands      = mi::gestureCommands(state);
    if (!anchorNote || !ctx || !viewerAdapter) return;

    double anchorPartStart = ev::noteStart(anchorNote);
    double anchorPartLen   = ev::noteLength(anchorNote);
    double anchorStartTicks = 0.0, anchorLenTicks = 0.0;
    if (!ev::partSpanToTicks(ctx, anchorPartStart, anchorPartLen, anchorStartTicks, anchorLenTicks)) return;

    g_scope.anchorNote         = anchorNote;
    g_scope.isLinearTimebase   = ev::contextIsLinear(ctx);
    g_scope.initAnchorLenTicks = anchorLenTicks;
    g_scope.initAnchorPitch    = ev::notePitch(anchorNote);
    g_scope.initAnchorVel      = ev::noteVelocity(anchorNote);

    if (!g_scope.allowGroupStamp || !g_template.isGroup()) return;

    int32_t stockVel = static_cast<int32_t>(mi::gestureBaselineVelocity(state));

    const std::vector<int32_t> pitches = groupPitchesAt(g_scope.viewer, ctx, g_template, anchorPartStart, g_scope.initAnchorPitch,
                                                        g_scope.pitchLocked);
    GroupStampResult stamp = buildGroupStamp(g_template, anchorStartTicks, pitches, templateVelocityWins(), stockVel);

    g_scope.extraNotes.clear();
    g_scope.extraNotes.reserve(stamp.notes.size());

    for (const auto& spec : stamp.notes) {
        if (spec.isAnchor) continue; // anchor was already inserted by the stock onStart

        double dtTicks = spec.startTicks - anchorStartTicks;
        double extraPartStart = 0.0, extraPartLen = 0.0;
        if (!ev::ticksOffsetToPartSpan(ctx, anchorPartStart, dtTicks, spec.lengthTicks, extraPartStart, extraPartLen))
            continue;

        cb::Note* extraNote = mi::insertNote(state, extraPartStart, extraPartLen, spec.pitch, spec.velocity);
        if (extraNote) {
            cb::Command* insertCmd = commands ? mi::lastInsertCommandFor(commands, extraNote) : nullptr;
            g_scope.extraNotes.push_back(StampedExtraLive{
                extraNote, insertCmd, dtTicks, spec.item, spec.pitch, spec.lengthTicks, spec.velocity, true
            });
        }
    }

    g_scope.groupStamped = true;

    // Arm persistent suppression before postSelChange in case MSelection::ChangeEvent fires synchronously.
    std::vector<uint64_t> stampedIds;
    stampedIds.reserve(1 + g_scope.extraNotes.size());
    stampedIds.push_back(cb::idOf(anchorNote));
    for (const auto& en : g_scope.extraNotes) {
        if (en.inPart && en.note) {
            stampedIds.push_back(cb::idOf(en.note));
        }
    }
    g_selSuppressor.arm(stampedIds);
    g_lastCapturedIds.clear();

    // Select every stamped note in the viewer (as MidiViewerAdapter::selectInsertedNote does for the anchor).
    cb::Object*    view = mi::adapterSelectionView(viewerAdapter);
    cb::Selection* sel  = view ? ev::viewSelection(view) : nullptr;
    if (sel && ev::selectionAcceptsNotes(sel)) {
        for (const auto& en : g_scope.extraNotes) {
            if (en.inPart && en.note) {
                ev::selectionAdd(sel, en.note);
            }
        }
        ev::postSelectionChange(view, sel);
    }

    // The anchor's own start audition (event 7) ran inside the stock onStart and cleared the held list: the extras that
    // start with the anchor join it now.
    auditionStampedChord(viewerAdapter, ctx, /*held=*/true);
}

// 9. MidiNoteInsertionManipulator::onDragLength
void onGestureDragLength(cb::Gesture* state, int32_t curX, uint32_t mods)
{
    bool inScope = g_active.load(std::memory_order_acquire) && g_scope.active && state &&
                   g_scope.state == state && g_template.hasValue();
    if (!inScope) {
        mi::original::gestureDragLength(state, curX, mods);
        return;
    }

    // Horizontal pixel deadzone: suppress sub-threshold jitter / Select+Alt release / Ctrl bypass.
    if (!g_scope.latch.allowDrag(curX, liveSettings().dragThresholdPx)) {
        return;
    }

    mi::original::gestureDragLength(state, curX, mods);

    if (!g_scope.groupStamped || g_scope.extraNotes.empty() || !g_scope.anchorNote) return;

    cb::EditCtx* ctx  = mi::gestureContext(state);
    cb::Part*    part = ctx ? ev::contextPart(ctx) : nullptr;
    if (!ctx || !part) return;

    double anchorStartTicks = 0.0, curAnchorLenTicks = 0.0;
    if (!ev::partSpanToTicks(ctx, ev::noteStart(g_scope.anchorNote), ev::noteLength(g_scope.anchorNote),
                             anchorStartTicks, curAnchorLenTicks)) {
        return;
    }

    double deltaTicks = computeGroupResizeDelta(curAnchorLenTicks, g_scope.initAnchorLenTicks);
    bool anyChanged = false;
    for (const auto& en : g_scope.extraNotes) {
        if (!en.inPart || !en.note) continue;
        double targetTicks = applyGroupLengthDelta(en.initLenTicks, deltaTicks);
        double targetPartLen = 0.0;
        if (!ev::ticksToPartLength(ctx, ev::noteStart(en.note), targetTicks, targetPartLen)) continue;

        if (extraLengthNeedsUpdate(targetPartLen, ev::noteLength(en.note))) {
            ev::notifyNoteChanged(part, en.note);
            ev::setNoteLength(en.note, targetPartLen);
            ev::notifyNoteChanged(part, en.note);
            anyChanged = true;
        }
    }
    if (anyChanged) {
        ev::notifyPartChanged(part);
    }
}

// Diagnostic while the pitch lock holds (kept until the cause of an unexplained pitch loss is settled): one INFO line
// when the anchor pitch changed across the stock onMove, or when the real modifier mask changed since the last line.
void logPinnedMove(uint32_t realMods, uint32_t passedMods, int32_t pitchBefore, int32_t pitchAfter)
{
    if (pitchBefore == pitchAfter && realMods == g_scope.lastLoggedMods) return;
    g_scope.lastLoggedMods = realMods;
    g_H->log(g_H, CU_LOG_INFO, "pitch lock: onMove real mods 0x%X, passed 0x%X, anchor pitch %d -> %d%s",
             realMods, passedMods, pitchBefore, pitchAfter, pitchBefore != pitchAfter ? " (CHANGED)" : "");
}

// 10. MidiNoteInsertionManipulator::onMove
void onGestureMove(cb::Gesture* state, const int32_t* ptXY, uint32_t mods)
{
    bool inScope = g_active.load(std::memory_order_acquire) && g_scope.active && state &&
                   g_scope.state == state && ptXY != nullptr;
    if (!inScope) {
        mi::original::gestureMove(state, ptXY, mods);
        return;
    }

    // The only stock code that writes a pitch after the click is onMove's Alt branch (Alt held and the gesture's Alt
    // counter at 0 -> computePitch from the pointer row, every inserted note set to it). While the pitch lock holds the
    // pitch stays pinned: Alt is hidden from onMove; Shift and the rest stay stock (a drag sets length, a vertical drag
    // changes velocity, a held Shift moves the notes in time without touching pitch).
    const uint32_t realMods = mods;
    if (g_scope.pitchLocked) mods = pitchLockedGestureMods(mods);

    // Shift-drag repositions note start before drag-length unlocks; keep threshold refX aligned.
    if ((mods & kModShift) != 0) {
        g_scope.latch.onShiftMove(ptXY[0]);
    }

    if (!g_scope.groupStamped || g_scope.extraNotes.empty() || !g_scope.anchorNote) {
        int32_t pinnedBefore = (g_scope.pitchLocked && g_scope.anchorNote) ? ev::notePitch(g_scope.anchorNote) : kNoAnchorPitch;
        mi::original::gestureMove(state, ptXY, mods);
        if (pinnedBefore != kNoAnchorPitch) logPinnedMove(realMods, mods, pinnedBefore, ev::notePitch(g_scope.anchorNote));
        return;
    }

    int32_t anchorPitchBefore = ev::notePitch(g_scope.anchorNote);
    int32_t anchorVelBefore   = ev::noteVelocity(g_scope.anchorNote);

    mi::original::gestureMove(state, ptXY, mods);

    int32_t anchorPitchAfter = ev::notePitch(g_scope.anchorNote);
    int32_t anchorVelAfter   = ev::noteVelocity(g_scope.anchorNote);
    if (g_scope.pitchLocked) logPinnedMove(realMods, mods, anchorPitchBefore, anchorPitchAfter);

    // Cubase's stock onMove loops the gesture's inserted notes and sets every note's pitch/velocity to the anchor's
    // absolute value. Restore the group's pitches & relative velocities, and cleanly drop/restore notes whose target pitch
    // leaves/re-enters 0..127.
    if (anchorPitchAfter != anchorPitchBefore || anchorVelAfter != anchorVelBefore) {
        cb::EditCtx*       ctx           = mi::gestureContext(state);
        cb::Part*          part          = ctx ? ev::contextPart(ctx) : nullptr;
        cb::ViewerAdapter* viewerAdapter = mi::gestureViewerAdapter(state);
        cb::Object*        view          = mi::adapterSelectionView(viewerAdapter);
        cb::Selection*     sel           = view ? ev::viewSelection(view) : nullptr;

        // The group on the new row is what a stamp on that row gives.
        const bool pitchMoved = anchorPitchAfter != anchorPitchBefore;
        if (pitchMoved && ctx) {
            const std::vector<int32_t> pitches = groupPitchesAt(g_scope.viewer, ctx, g_template, ev::noteStart(g_scope.anchorNote),
                                                                anchorPitchAfter, g_scope.pitchLocked);
            for (auto& en : g_scope.extraNotes) {
                if (en.item < pitches.size()) en.targetPitch = pitches[en.item];
            }
        }

        bool membershipChanged = false;
        for (auto& en : g_scope.extraNotes) {
            // planExtraUpdate (cuantify_logic.h): drop out-of-range extras, restore returning ones, follow with the rest
            ExtraPlan plan = planExtraUpdate(en.note != nullptr, en.inPart, en.targetPitch, pitchMoved, anchorVelAfter != anchorVelBefore);
            switch (plan.step) {
            case ExtraPlan::Step::Skip:
                break;
            case ExtraPlan::Step::Drop:
                if (dropStampedExtraNote(state, sel, en)) {
                    membershipChanged = true;
                }
                break;
            case ExtraPlan::Step::Restore:
                if (restoreStampedExtraNote(state, ctx, sel, en, plan.targetPitch, anchorVelAfter)) {
                    membershipChanged = true;
                }
                break;
            case ExtraPlan::Step::Update:
                if (plan.setPitch) {
                    ev::setNotePitch(en.note, plan.targetPitch);
                    if (part) ev::notifyNoteChanged(part, en.note);
                }
                if (plan.setVelocity) {
                    ev::setNoteVelocity(en.note, computeRelativeVelocity(en.initVel, anchorVelAfter, g_scope.initAnchorVel));
                    if (part) ev::notifyNoteChanged(part, en.note);
                }
                break;
            }
        }
        if (part) ev::notifyPartChanged(part);
        if (membershipChanged && view && sel && ev::selectionAcceptsNotes(sel)) {
            ev::postSelectionChange(view, sel);
        }

        // Cubase's own retrigger of the anchor (event 4 after a pitch change, event 3 after a velocity change, both
        // inside the stock onMove) stopped every held extra and knows nothing of their corrected pitch / velocity.
        // Pitch drag: held again, like the anchor. Velocity drag: one-shot, like the anchor's.
        auditionStampedChord(viewerAdapter, ctx, /*held=*/pitchMoved);
    }
}

// 11. PKeyEditViewer::onPaintMove — Paint tool (anchor length + velocity only; guarded)
uint8_t onPaintMove(cb::Viewer* viewer, cb::Tool* tool, const int32_t* ptXY)
{
    if (!g_active.load(std::memory_order_acquire) || !viewer) {
        return mi::original::paintMove(viewer, tool, ptXY);
    }

    // As the stock onPaintMove decides, before arming ScopedInsert:
    // 1) Never arm while the Note Expression overlay is active.
    // 2) Only arm when the active tool is exactly the curve tool in Paint mode.
    if (me::noteExpressionActive(viewer)) {
        return mi::original::paintMove(viewer, tool, ptXY);
    }
    int32_t curveMode = 0;
    if (!mi::activeCurveToolMode(viewer, curveMode) || !curveToolModeIsPaint(curveMode)) {
        return mi::original::paintMove(viewer, tool, ptXY);
    }
    if (!viewerSnapIsCuantify(viewer)) {
        return mi::original::paintMove(viewer, tool, ptXY);
    }

    ScopedInsert scope(/*active=*/true, /*allowGroupStamp=*/false, /*isChord=*/false, nullptr, viewer);
    return mi::original::paintMove(viewer, tool, ptXY);
}

// 12. PKeyEditViewer::doCurveManipulation — Line / Parabola / Sine / Triangle / Square
int32_t onCurveManipulation(cb::Viewer* viewer, cb::Object* action)
{
    if (!g_active.load(std::memory_order_acquire) || !viewer || !viewerSnapIsCuantify(viewer)) {
        return mi::original::curveManipulation(viewer, action);
    }
    ScopedInsert scope(/*active=*/true, /*allowGroupStamp=*/false, /*isChord=*/false, nullptr, viewer);
    return mi::original::curveManipulation(viewer, action);
}

// 13. PChordToolManipulator::run — Chord tool uses template, never replaces it
uint8_t onChordRun(cb::Manip* manip)
{
    if (!g_active.load(std::memory_order_acquire) || !manip) {
        return mi::original::chordRun(manip);
    }

    cb::Viewer* viewer = ev::midiViewerOf(ev::manipView(manip));
    if (!viewer) {
        return mi::original::chordRun(manip);
    }

    bool active = viewerSnapIsCuantify(viewer);
    uint8_t committed = 0;

    if (active) {
        ScopedInsert scope(/*active=*/true, /*allowGroupStamp=*/false, /*isChord=*/true, manip, viewer);
        g_scope.latch.reset(mi::chordDownX(manip));

        // The Chord tool reads its velocity at construction time (PMidiSetup::getInsertVeloInt), bypassing
        // PMidiViewer::getInsertVelocity. Apply template anchor velocity before run().
        if (chordVelocityOverrides(templateVelocityWins())) {
            mi::setChordVelocity(manip, clampVelocity(g_template.anchorVelocity));
        }
        committed = mi::original::chordRun(manip);
    } else {
        committed = mi::original::chordRun(manip);
    }

    // PChordToolManipulator::run selects the newly inserted chord notes and queues a
    // deferred MSelection::ChangeEvent. Arm persistent suppression so the Chord tool's own
    // inserted chord never overwrites g_template.
    if (committed) {
        std::vector<uint64_t> chordIds = ev::selectedNoteIds(viewer);
        if (!chordIds.empty()) {
            g_selSuppressor.arm(chordIds);
            g_lastCapturedIds.clear();
        }
        // A Chord insert is a click-insert too: its stamp anchor (earliest, lowest on a tie) is the note last touched.
        if (active && g_template.hasValue()) {
            std::vector<RawNote> chordNotes;
            std::vector<uint64_t> ids;
            bool exceededCap = false;
            if (ev::selectedNotes(viewer, chordNotes, ids, exceededCap)) {
                TemplateState next = g_template;
                if (setAnchorFromSelection(next, chordNotes)) publishTemplateState(next);
            }
        }
    }
    return committed;
}

// 14. PChordToolManipulator::onDragLength
void onChordDragLength(cb::Manip* manip, cb::Viewer* viewer, cb::EditCtx* ctx, int32_t curX)
{
    if (g_active.load(std::memory_order_acquire) && g_scope.active && g_scope.isChord &&
        manip && g_scope.state == manip && g_template.hasValue() && viewerSnapIsCuantify(viewer)) {
        if (!g_scope.latch.allowDrag(curX, liveSettings().dragThresholdPx)) {
            return;
        }
    }
    mi::original::chordDragLength(manip, viewer, ctx, curX);
}

// 15-17. Persistence writers: never serialize index 25 to .cpr, Defaults.xml, or binary archives.
void onWriteProject(cb::Object* setup, cb::Object* project)
{
    if (!g_active.load(std::memory_order_acquire)) { mi::original::writeProject(setup, project); return; }
    ScopedPersistSanitizeGuard guard;
    mi::original::writeProject(setup, project);
}

uint8_t onWritePrefs(cb::Object* setup, cb::Object* attrs)
{
    if (!g_active.load(std::memory_order_acquire)) return mi::original::writePrefs(setup, attrs);
    ScopedPersistSanitizeGuard guard;
    return mi::original::writePrefs(setup, attrs);
}

uint8_t onWriteArchive(cb::Object* setup, cb::Object* archive)
{
    if (!g_active.load(std::memory_order_acquire)) return mi::original::writeArchive(setup, archive);
    ScopedPersistSanitizeGuard guard;
    return mi::original::writeArchive(setup, archive);
}

// 18-21. Persistence readers: re-apply Cuantify after project switch, prefs load, binary read, or legacy read.
void reapplySelectedAfterRead(const char* source)
{
    if (!g_settings.selected) return;
    cb::SnapValue* ls = mi::globalSnap();
    if (!ls) return;
    if (reapplyCuantifyAfterRead(g_settings.selected, mi::snapValue(ls))) {
        setLengthSnapInternal(ls, kCuantifySnapIndex);
        g_H->log(g_H, CU_LOG_INFO, "re-applied Cuantify (25) after %s", source);
    }
}

void onReadProject(cb::Object* setup, cb::Object* project)
{
    if (!g_active.load(std::memory_order_acquire)) { mi::original::readProject(setup, project); return; }
    DepthGuard dg(g_inPersistenceRead);
    mi::original::readProject(setup, project);
    reapplySelectedAfterRead("readProject");
}

uint8_t onReadPrefs(cb::Object* setup, cb::Object* attrs)
{
    if (!g_active.load(std::memory_order_acquire)) return mi::original::readPrefs(setup, attrs);
    if (!g_loggedReadPrefs) {
        g_loggedReadPrefs = true;
        g_H->log(g_H, CU_LOG_INFO, "PMidiSetup::readPrefs ran after CubaysModMain");
    }
    DepthGuard dg(g_inPersistenceRead);
    uint8_t r = mi::original::readPrefs(setup, attrs);
    reapplySelectedAfterRead("readPrefs");
    return r;
}

uint8_t onReadArchive(cb::Object* setup, cb::Object* archive)
{
    if (!g_active.load(std::memory_order_acquire)) return mi::original::readArchive(setup, archive);
    DepthGuard dg(g_inPersistenceRead);
    uint8_t r = mi::original::readArchive(setup, archive);
    reapplySelectedAfterRead("readArchive");
    return r;
}

uint8_t onReadEditSettings(cb::Object* self, cb::Object* archive)
{
    if (!g_active.load(std::memory_order_acquire)) return mi::original::readEditSettings(self, archive);
    DepthGuard dg(g_inPersistenceRead);
    uint8_t r = mi::original::readEditSettings(self, archive);
    reapplySelectedAfterRead("readEditSettings");
    return r;
}

// 22-24. Undo / Redo scoping: block template mutation and deferred Undo/Redo selection changes.
uint8_t runUndoOrRedoStep(uint8_t (*origFn)(cb::EditStep*), cb::EditStep* step)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread()) {
        return origFn(step);
    }
    // UndoScope (cuantify_logic.h): enter() forgets earlier snapshots at the outermost step.
    bool outermost = g_undoScope.enter();
    if (outermost) {
        // Clear any prior armed IDs before undo/redo can free & reuse note addresses.
        g_selSuppressor.clear();
    }

    uint8_t ok = origFn(step);

    // Arm suppression for EVERY dirtied viewer using the IDs snapshotted while live inside
    // onPostSelChange — never dereference any viewer pointer after origFn(step) returns.
    for (const auto& ids : g_undoScope.leave()) {
        g_selSuppressor.armAdditional(ids);
    }
    return ok;
}

uint8_t onEditStepUndo(cb::EditStep* step)
{
    if (g_active.load(std::memory_order_acquire)) rt::stepUndone(step);
    fxui::editStep();
    return runUndoOrRedoStep(&ev::original::editStepUndo, step);
}

uint8_t onEditStepRedo(cb::EditStep* step)
{
    if (g_active.load(std::memory_order_acquire)) rt::stepRedone(step);
    fxui::editStep();
    return runUndoOrRedoStep(&ev::original::editStepRedo, step);
}

void onEditStepAdded(cb::EditStep* step)
{
    if (g_active.load(std::memory_order_acquire)) rt::stepAdded(step);
    fxui::editStep();
}

uint8_t onPostSelChange(cb::Object* view, cb::Selection* sel)
{
    uint8_t r = ev::original::postSelChange(view, sel);
    if (g_active.load(std::memory_order_acquire) && onUiThread() && g_undoScope.active() && view) {
        cb::Viewer* viewer = ev::midiViewerOf(view);
        if (viewer) {
            // Snapshot IDs right now while view/viewer/sel are guaranteed live.
            std::vector<uint64_t> ids = (view == ev::viewerObject(viewer) && sel)
                ? ev::selectionNoteIds(sel)
                : ev::selectedNoteIds(viewer);
            g_undoScope.recordViewerSelection(static_cast<uintptr_t>(cb::idOf(viewer)), std::move(ids));
        }
    }
    return r;
}

// 25-36. Strictly scoped interactive Key / In-Place / List Editor resize & velocity tracking.

// 25. GSizeManipulator::endManipulation — Key/In-Place/List edge-drag resize commit (shared hook, chained)
uint8_t onSizeEndManipulation(cb::Manip* manip)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.active() || !manip) {
        return er::original::sizeEndManipulation(manip);
    }
    cb::Viewer* viewer = ev::midiViewerOf(ev::manipView(manip));
    if (!viewer) {
        return er::original::sizeEndManipulation(manip);
    }

    ScopedInteractiveEdit edit(viewer, /*trackLength=*/true, /*trackVelocity=*/false);
    uint8_t ok = er::original::sizeEndManipulation(manip);
    if (ok && g_editScope.anyModified) {
        finishInteractiveEdit(viewer, noteOf(g_editScope.lastNote), ctxOf(g_editScope.lastNoteCtx));
    }
    return ok;
}

// 26. PDirectSizeEventManipulator::onDirectManipulation — direct-mode edge-drag resize
uint8_t onDirectSize(cb::Manip* manip, const int32_t* ptXY)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.active() || !manip) {
        return ev::original::directSize(manip, ptXY);
    }
    cb::Viewer* viewer = ev::midiViewerOf(ev::manipView(manip));
    if (!viewer) {
        return ev::original::directSize(manip, ptXY);
    }

    int32_t phase = ev::manipPhase(manip);
    if (phase == 1) {
        // Mouse-down: snapshot pre-drag note measures before live edits begin during phase 1/2.
        g_directSize.begin(manip);
        g_directSize.hasBefore = ev::selectedNoteMeasures(viewer, g_directSize.before);
        ScopedInteractiveEdit edit(viewer, /*trackLength=*/true, /*trackVelocity=*/false);
        uint8_t ok = ev::original::directSize(manip, ptXY);
        g_directSize.sawEdit(g_editScope.anyModified, g_editScope.lastNote);
        return ok;
    }
    if (phase == 2) {
        ScopedInteractiveEdit edit(viewer, /*trackLength=*/true, /*trackVelocity=*/false);
        uint8_t ok = ev::original::directSize(manip, ptXY);
        if (g_directSize.owns(manip)) g_directSize.sawEdit(g_editScope.anyModified, g_editScope.lastNote);
        return ok;
    }

    // Mouse-up commit / cancel: only capture if the gesture actually modified note length/start.
    bool committing = directSizeIsCommitting(ev::directSizeHasMacro(manip), ev::directSizeCancelled(manip));

    uint8_t ok = ev::original::directSize(manip, ptXY);
    switch (decideDirectSizeCommit(ok != 0, committing, g_directSize.owns(manip), g_directSize.hasBefore,
                                   g_directSize.sawRealCmdChange)) {
    case DirectSizeCommit::CompareSnapshots: {
        std::vector<NoteMeasure> after;
        if (ev::selectedNoteMeasures(viewer, after) &&
            noteMeasuresChanged(g_directSize.before, after, /*checkLength=*/true, /*checkVelocity=*/false)) {
            finishInteractiveEdit(viewer, nullptr, nullptr);
        }
        break;
    }
    case DirectSizeCommit::HintNote:
        finishInteractiveEdit(viewer, noteOf(g_directSize.lastNote), nullptr);
        break;
    case DirectSizeCommit::None:
        break;
    }
    if (g_directSize.owns(manip)) {
        g_directSize.clear();
    }
    return ok;
}

// 27. PTrimTool::applyTrim — Trim tool slicing note starts/ends in Key Editor
uint8_t onTrimApply(cb::Manip* trimTool)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.active() || !trimTool) {
        return ev::original::trimApply(trimTool);
    }
    cb::Viewer* viewer = ev::midiViewerOf(ev::trimView(trimTool));
    if (!viewer) {
        return ev::original::trimApply(trimTool);
    }

    ScopedInteractiveEdit edit(viewer, /*trackLength=*/true, /*trackVelocity=*/false);
    uint8_t ok = ev::original::trimApply(trimTool);
    if (ok && g_editScope.anyModified) {
        finishInteractiveEdit(viewer, noteOf(g_editScope.lastNote), ctxOf(g_editScope.lastNoteCtx));
    }
    return ok;
}

// 28. PVelocityManipulator::run — Ctrl+Shift vertical velocity drag on notes
uint8_t onVelocityRun(cb::Manip* manip)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.active() || !manip) {
        return ev::original::velocityRun(manip);
    }
    cb::Viewer* viewer = ev::midiViewerOf(ev::manipView(manip));
    if (!viewer) {
        return ev::original::velocityRun(manip);
    }

    // Snapshot pre-drag selected measures AND the note under the mouse-down point (for an unselected Ctrl+Shift drag)
    // so no-op clicks never recapture.
    std::vector<NoteMeasure> before;
    bool hadBefore = ev::selectedNoteMeasures(viewer, before);
    cb::Note* beforeClickedNote = ev::velocityHitNote(viewer, manip);
    int32_t   beforeClickedVel  = beforeClickedNote ? ev::noteVelocity(beforeClickedNote) : -1;

    uint8_t ok = ev::original::velocityRun(manip);
    if (ok) {
        cb::Note*    hintNote = nullptr;
        cb::EditCtx* hintCtx  = nullptr;
        ev::velocityFirstItem(manip, hintNote, hintCtx);

        if (hintNote && !ev::noteSelected(hintNote)) {
            if (hintNote == beforeClickedNote && ev::noteVelocity(hintNote) != beforeClickedVel) {
                finishInteractiveEdit(viewer, hintNote, hintCtx, true);
            }
        } else if (hadBefore) {
            std::vector<NoteMeasure> after;
            if (ev::selectedNoteMeasures(viewer, after) &&
                noteMeasuresChanged(before, after, /*checkLength=*/false, /*checkVelocity=*/true)) {
                finishInteractiveEdit(viewer, hintNote, hintCtx, true);
            }
        }
    }
    return ok;
}

// 29. PMidiControllerView::onPaintMove — Velocity Lane Draw / Paint / bar drag
uint8_t onControllerPaintMove(cb::Object* ctrlView, cb::Tool* tool, const int32_t* ptXY)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.active() || !ctrlView) {
        return ev::original::controllerPaintMove(ctrlView, tool, ptXY);
    }
    // Only mode == 0 is Velocity (modes 7/8/9 are Note Expression; others are CC/Pitchbend).
    if (!controllerModeIsVelocity(ev::controllerMode(ctrlView))) {
        return ev::original::controllerPaintMove(ctrlView, tool, ptXY);
    }
    cb::Viewer* viewer = ev::midiViewerOf(ctrlView);
    if (!viewer) {
        return ev::original::controllerPaintMove(ctrlView, tool, ptXY);
    }

    ScopedInteractiveEdit edit(viewer, /*trackLength=*/false, /*trackVelocity=*/true);
    uint8_t ok = ev::original::controllerPaintMove(ctrlView, tool, ptXY);
    if (g_editScope.anyModified) {
        finishInteractiveEdit(viewer, noteOf(g_editScope.lastNote), ctxOf(g_editScope.lastNoteCtx), true);
    }
    return ok;
}

// 30. VelocityLane::setNoteVelocity — passive recorder active only inside onControllerPaintMove
void onLaneSetVelocity(cb::Note* note, cb::EditCtx* ctx, cb::Object* editData, double hrVel)
{
    bool track = g_active.load(std::memory_order_acquire) && onUiThread() &&
                 g_editScope.tracksVelocity() &&
                 note && ev::isMidiNote(note);
    int32_t velBefore = track ? ev::noteVelocity(note) : -1;

    ev::original::laneSetVelocity(note, ctx, editData, hrVel);

    if (track && ev::noteVelocity(note) != velBefore) {
        g_editScope.recordNote(note, ctx);
    }
}

// 31. PMidiControllerView::doCurveManipulation — Velocity Lane Line / Parabola / Sine / Triangle / Square
int32_t onControllerCurve(cb::Object* ctrlView, cb::Object* action)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.active() || !ctrlView) {
        return ev::original::controllerCurve(ctrlView, action);
    }
    if (!controllerModeIsVelocity(ev::controllerMode(ctrlView))) {
        return ev::original::controllerCurve(ctrlView, action);
    }
    cb::Viewer* viewer = ev::midiViewerOf(ctrlView);
    if (!viewer) {
        return ev::original::controllerCurve(ctrlView, action);
    }

    ScopedInteractiveEdit edit(viewer, /*trackLength=*/false, /*trackVelocity=*/true);
    int32_t r = ev::original::controllerCurve(ctrlView, action);
    if (g_editScope.anyModified) {
        finishInteractiveEdit(viewer, noteOf(g_editScope.lastNote), nullptr, true);
    }
    return r;
}

// 32. PScaleCurveManipulator::run — Velocity Lane Tilt / Scale / Compress / Shift handles
uint8_t onScaleCurveRun(cb::Manip* manip)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.active() || !manip) {
        return ev::original::scaleCurveRun(manip);
    }
    cb::Object* ctrlView = ev::manipView(manip);
    if (!ctrlView || !ev::isControllerView(ctrlView)) {
        return ev::original::scaleCurveRun(manip);
    }
    if (!controllerModeIsVelocity(ev::controllerMode(ctrlView))) {
        return ev::original::scaleCurveRun(manip);
    }
    cb::Viewer* viewer = ev::midiViewerOf(ctrlView);
    if (!viewer) {
        return ev::original::scaleCurveRun(manip);
    }

    std::vector<NoteMeasure> before;
    bool hadBefore = ev::selectedNoteMeasures(viewer, before);

    uint8_t committed = ev::original::scaleCurveRun(manip);
    if (committed && hadBefore) {
        std::vector<NoteMeasure> after;
        if (ev::selectedNoteMeasures(viewer, after) &&
            noteMeasuresChanged(before, after, /*checkLength=*/false, /*checkVelocity=*/true)) {
            finishInteractiveEdit(viewer, nullptr, nullptr, true);
        }
    }
    return committed;
}

// 33. MEventInfoController::update — Key / In-Place / List Editor Info Line
void onInfoLineUpdate(cb::Object* ctrl, cb::Object* sender, int32_t msg)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.active() || !ctrl || !sender) {
        ev::original::infoLineUpdate(ctrl, sender, msg);
        return;
    }
    if (!ev::infoLineIsNoteEdit(ctrl, sender)) {
        ev::original::infoLineUpdate(ctrl, sender, msg);
        return;
    }

    const EditKind kind = classifyInfoLineTag(ev::valueTag(sender), ev::infoLineFlags(ctrl));
    const bool isLenTag = kind.length;
    const bool isVelTag = kind.velocity;
    if (!kind.any()) {
        // Ignore Move (Start without trim bit), Pitch, Transpose, Mute, Channel, Color, Off-Velo, Note Expression.
        ev::original::infoLineUpdate(ctrl, sender, msg);
        return;
    }

    cb::Viewer* viewer = ev::midiViewerOf(ev::infoLineView(ctrl));
    if (!viewer) {
        ev::original::infoLineUpdate(ctrl, sender, msg);
        return;
    }

    std::vector<NoteMeasure> before;
    bool hadBefore = ev::selectedNoteMeasures(viewer, before);

    ev::original::infoLineUpdate(ctrl, sender, msg);

    if (hadBefore) {
        std::vector<NoteMeasure> after;
        if (ev::selectedNoteMeasures(viewer, after) &&
            noteMeasuresChanged(before, after, isLenTag, isVelTag)) {
            finishInteractiveEdit(viewer, nullptr, nullptr, isVelTag);
        }
    }
}

// 34. PListMatrixDef::update — List Editor cell edits
void onListUpdate(cb::Object* self, cb::Object* sender, int32_t msg)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread() || g_undoScope.active() ||
        !self || !sender || msg != 1) {
        ev::original::listUpdate(self, sender, msg);
        return;
    }
    if (!ev::isBindingValue(sender)) {
        ev::original::listUpdate(self, sender, msg);
        return;
    }

    const EditKind kind = classifyListTag(ev::valueTag(sender));
    const bool isLenTag = kind.length;
    const bool isVelTag = kind.velocity;
    if (!kind.any()) {
        ev::original::listUpdate(self, sender, msg);
        return;
    }

    cb::Viewer* viewer = ev::midiViewerOf(ev::listView(self));
    if (!viewer) {
        ev::original::listUpdate(self, sender, msg);
        return;
    }

    std::vector<NoteMeasure> before;
    bool hadBefore = ev::selectedNoteMeasures(viewer, before);

    ev::original::listUpdate(self, sender, msg);

    if (hadBefore) {
        std::vector<NoteMeasure> after;
        if (ev::selectedNoteMeasures(viewer, after) &&
            noteMeasuresChanged(before, after, isLenTag, isVelTag)) {
            finishInteractiveEdit(viewer, nullptr, nullptr, isVelTag);
        }
    }
}

// 35. MLengthCommand::doIt — passive recorder active ONLY inside interactive resize scopes
uint8_t onLengthCommandDoIt(cb::Command* cmd)
{
    bool track = g_active.load(std::memory_order_acquire) && onUiThread() &&
                 g_editScope.tracksLength() && !g_undoScope.active() && cmd;
    cb::Note* note = nullptr;
    double startBefore = 0.0, lenBefore = 0.0;
    if (track) {
        const ev::LengthCommandInfo info = ev::lengthCommand(cmd);
        if (lengthCommandTracked(info.flags, info.event != nullptr, info.part != nullptr,
                                 info.partIsMidiPart, info.eventIsMidiNote)) {
            note        = info.event;
            startBefore = ev::noteStart(note);
            lenBefore   = ev::noteLength(note);
        }
    }

    uint8_t ok = ev::original::lengthCommandDoIt(cmd);

    if (ok && note) {
        if (lengthChangedByCommand(startBefore, lenBefore, ev::noteStart(note), ev::noteLength(note))) {
            g_editScope.recordNote(note);
        }
    }
    return ok;
}

// 36. MMidiCVerticalCommand::doIt — passive recorder active ONLY inside Velocity Lane Curve scope
uint8_t onVerticalCommandDoIt(cb::Command* cmd)
{
    bool track = g_active.load(std::memory_order_acquire) && onUiThread() &&
                 g_editScope.tracksVelocity() && !g_undoScope.active() && cmd;
    cb::Note* note = nullptr;
    int32_t velBefore = -1;
    if (track) {
        const ev::VerticalCommandInfo info = ev::verticalCommand(cmd);
        if (verticalCommandTracked(info.note != nullptr, info.part != nullptr, info.partIsMidiPart, info.noteIsMidiNote)) {
            note      = info.note;
            velBefore = ev::noteVelocity(note);
        }
    }

    uint8_t ok = ev::original::verticalCommandDoIt(cmd);

    if (ok && note && ev::noteVelocity(note) != velBefore) {
        g_editScope.recordNote(note);
    }
    return ok;
}

// 37-43. v2: hover ghost and toolbar Insert Velocity tracking.

// 37. PMidiViewer::onMouseMove: hover ghost follows the pointer (shared slot: Key, In-Place, Drum, List)
uint8_t onMouseMove(cb::Viewer* viewer, const int32_t* ptXY)
{
    uint8_t r = me::original::mouseMove(viewer, ptXY);
    if (g_active.load(std::memory_order_acquire)) ghostOnMove(viewer, ptXY);
    return r;
}

// 38. PMidiViewer::onMouseLeave
uint8_t onMouseLeave(cb::Viewer* viewer, cb::Object* arg)
{
    // Cubase's onMouseLeave takes a second argument (forwarded to the tool's leave handler) and returns true.
    uint8_t r = me::original::mouseLeave(viewer, arg);
    if (viewer && viewer == g_hoverViewer) g_hoverViewer = nullptr;
    if (viewer && viewer == g_pressViewer) g_pressViewer = nullptr;
    if (g_active.load(std::memory_order_acquire) && viewer && viewer == g_ghost.viewer) ghostHide("mouse left the editor");
    return r;
}

// A press that touches the selection again after a recall (pressTouchesSelection) and is on one of its notes.
bool pressTouchesRecalled(cb::Viewer* viewer, const int32_t* ptXY)
{
    const bool modifierHeld = ((GetAsyncKeyState(VK_SHIFT) | GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU)) & 0x8000) != 0;
    const bool leftButton   = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    cb::Tool* tool = me::isKeyEditor(viewer) ? me::currentTool(viewer) : nullptr;
    if (!tool || !pressTouchesSelection(g_history.recalled(), leftButton, modifierHeld, me::isSelectTool(tool), me::isDrawTool(tool))) {
        return false;
    }
    cb::Note* note = me::noteAt(viewer, ptXY);
    return note && ev::noteSelected(note);
}

// The viewer of a press that touches the selection, until its gesture ends (the dtor hook drops it).
cb::Viewer* g_touchViewer = nullptr;

// After that gesture: what is selected now is what was touched.
void touchSelection(cb::Viewer* viewer)
{
    std::vector<RawNote> notes;
    std::vector<uint64_t> ids;
    bool exceededCap = false;
    if (!ev::selectedNotes(viewer, notes, ids, exceededCap)) return;
    g_selSuppressor.clear(); // armed for this very selection by the recall
    g_lastSelIds = ids;
    captureSelected(notes, ids);
    g_H->log(g_H, CU_LOG_INFO, "previous group: a click on the selection touched it again (%zu note(s))", notes.size());
}

// 39. PMidiViewer::onMouseDown: the real notes take over; Cubase runs the whole gesture inside this call
uint8_t onMouseDown(cb::Viewer* viewer, const int32_t* ptXY)
{
    if (viewer && viewer == g_hoverViewer) g_hoverViewer = nullptr; // the gesture is modal: the pointer position is stale after it
    if (!g_active.load(std::memory_order_acquire)) return me::original::mouseDown(viewer, ptXY);
    if (viewer && viewer == g_ghost.viewer) ghostHide("mouse down");
    if (g_hint.viewer) hintHide();
    if (g_inMouseDown == 0 && fxui::mouseDown(viewer, ptXY)) return 1;   // a click in the box of the note effects makes the notes
    // Shift / Ctrl (and the right button) keep the selection being built; any other press starts a new one.
    g_history.press(((GetAsyncKeyState(VK_SHIFT) | GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000) != 0);
    g_pressViewer = nullptr;
    if (viewer && ptXY && me::isKeyEditor(viewer)) {
        fxui::editorUsed(viewer);
        g_pressViewer = viewer;
        g_pressPt[0]  = ptXY[0];
        g_pressPt[1]  = ptXY[1];
        GetCursorPos(&g_pressScreen);
    }
    if (viewer && ptXY && g_inMouseDown == 0 && pressTouchesRecalled(viewer, ptXY)) g_touchViewer = viewer;
    uint8_t r = 0;
    {
        DepthGuard dg(g_inMouseDown);
        r = me::original::mouseDown(viewer, ptXY);
    }
    rt::mouseDownDone(viewer);
    if (g_inMouseDown == 0 && g_touchViewer) {
        if (g_touchViewer == viewer && g_active.load(std::memory_order_acquire)) touchSelection(viewer);
        g_touchViewer = nullptr;
    }
    return r;
}

void __cdecl recheckGhostTool(void*)
{
    if (g_active.load(std::memory_order_acquire) && g_ghost.visible && g_ghost.viewer && onUiThread() &&
        !viewerToolInserts(g_ghost.viewer, altKeyDown())) {
        ghostHide("tool changed");
    }
}

// 40. GViewer::setTool: any tool switch (toolbar, number keys, toolbox), own or inherited tool
void onSetTool(cb::Object* view, cb::Tool* tool)
{
    me::original::setTool(view, tool);
    // getTool walks parent views that may be mid-teardown inside this call: look later, on the UI loop.
    // (A paint in between re-checks the tool itself.)
    if (g_active.load(std::memory_order_acquire) && g_ghost.visible && g_H->postToUi) {
        g_H->postToUi(g_H, &recheckGhostTool, nullptr);
    }
}

// 41. PKeyEditViewer::dtor: never keep a pointer to a dying viewer
void* onViewerDtor(cb::Viewer* viewer, uint32_t flags)
{
    if (viewer && viewer == g_hoverViewer) g_hoverViewer = nullptr;
    if (viewer && viewer == g_pressViewer) g_pressViewer = nullptr;
    if (viewer && viewer == g_touchViewer) g_touchViewer = nullptr;
    if (viewer && viewer == g_ghost.viewer) ghostForget();
    if (viewer && viewer == g_hint.viewer) hintForget();
    fxui::viewerGone(viewer);
    rt::viewerGone(viewer);
    if (viewer && viewer == g_deferredInv.viewer) { g_deferredInv.viewer = nullptr; g_deferredInv.notes.clear(); }
    return me::original::viewerDtor(viewer, flags);
}

void drawGhostPass(cb::Viewer* viewer, cb::PortDevice* portDevice, const int32_t* dirtyRect)
{
    if (!g_ghost.visible || viewer != g_ghost.viewer || !portDevice || !dirtyRect ||
        g_ghostBroken || !g_active.load(std::memory_order_acquire) || !onUiThread()) {
        return;
    }
    // Paint only what is still true; the hover / tool hooks remove the state, this is the last guard.
    if (!liveSettings().ghost) { ghostDropFromPaint("setting off"); return; }
    if (!ghostAllowedForSnap(true, g_settings.ghostOtherValues, viewerSnapIsCuantify(viewer))) {
        ghostDropFromPaint("Length Quantize is not shown");
        return;
    }
    // Select tool: Alt gone (key-up lost, Alt+Tab) -> a click would not insert any more: drop the ghost, not just skip it.
    if (!viewerToolInserts(viewer, altKeyDown())) { ghostDropFromPaint("a click would not insert (tool / Alt) at paint time"); return; }
    if (!paintGhostSeh(viewer, portDevice, dirtyRect)) ghostBreak("ghost painting", /*fromPaint=*/true);
}

// 42. PKeyEditViewer::drawEvents: runs after the real notes, before the playhead / part borders
void onDrawEvents(cb::Viewer* viewer, cb::PortDevice* portDevice, const int32_t* dirtyRect)
{
    me::original::drawEvents(viewer, portDevice, dirtyRect);
    drawGhostPass(viewer, portDevice, dirtyRect);
    if (g_active.load(std::memory_order_acquire) && onUiThread()) fxui::paintOver(viewer, portDevice, dirtyRect);
    if (g_hint.viewer && viewer == g_hint.viewer && portDevice && dirtyRect && g_active.load(std::memory_order_acquire) &&
        onUiThread() && !paintHintSeh(portDevice, dirtyRect)) {
        namesBreak("the hint painting");                          // the box is not painted again; its timer clears the state
    }
}

// 43. Binding::IntValue::setInt: the single write path of the toolbar Insert Velocity box. Shared with
// every other IntValue in Cubase: compare the pointer first, no allocation, no logging before it.
void onIntValueSetInt(cb::IntValue* self, int32_t value)
{
    mi::original::intValueSetInt(self, value);
    // One load and one compare for every other IntValue in the process, on any thread.
    if (self != g_toolbarVelBox.load(std::memory_order_acquire) || !g_active.load(std::memory_order_acquire)) return;
    // Only the user's own edits count: project / prefs loads (readers hooked above) and other threads do not.
    if (!onUiThread() || g_inPersistenceRead > 0) return;

    int32_t v = mi::intValue(self);
    bool winnerWasToolbar = g_velArbiter.winner == VelocityArbiter::Winner::Toolbar;
    g_velArbiter.onToolbarChanged();
    if (toolbarEditIsLogged(winnerWasToolbar, v, g_lastToolbarVel)) {
        g_H->log(g_H, CU_LOG_INFO, "Insert Velocity box set to %d by the user (latest wins: toolbar)", v);
    }
    g_lastToolbarVel = v;
}

// 44-45. v3: GViewer::onKeyDown / onKeyUp, run after the stock code (which holds for any view).
// (1) Alt press / release re-evaluates the hover ghost at the last pointer position over a Key Editor (also when the ghost
// is hidden: it can bring it back, and with the Select tool Alt decides whether a click inserts at all). The stock
// functions synthesize a mouse move for that only when the view has its own tool (and, for a press, matching keyboard
// focus), which the In-Place Editor may not satisfy. The ghost's key makes a repeated call a no-op. If onMouseLeave was
// skipped, the cursor no longer sits where the last hover left it: the hover is dropped instead of reviving the ghost elsewhere.
// The hovered Key Editor, or null when none is hovered or the cursor no longer sits where the last hover left it (the stale
// hover is dropped).
cb::Viewer* freshHoverViewer()
{
    if (!g_hoverViewer) return nullptr;
    POINT cur{};
    bool got = GetCursorPos(&cur) != 0;
    if (!hoverStillFresh(true, got, got ? cur.x : 0, got ? cur.y : 0, g_hoverScreen.x, g_hoverScreen.y)) {
        g_hoverViewer = nullptr;
        return nullptr;
    }
    return g_hoverViewer;
}

void ghostReevaluateAtPointer()
{
    if (!onUiThread() || g_ghostBroken || !freshHoverViewer()) return;
    ghostOnMove(g_hoverViewer, g_hoverPt);
}

void ghostFollowModifier(const int16_t* keyEvent)
{
    if (!isAltKeyEvent(keyEvent)) return;
    ghostReevaluateAtPointer();
}

// The Key Editor the pointer is over and the pointer there: the fresh hover, or the last click while the cursor has not moved
// since (a click ends the hover). Null = not over a Key Editor.
cb::Viewer* editorUnderPointer(int32_t (&pt)[2])
{
    if (cb::Viewer* hovered = freshHoverViewer()) {
        pt[0] = g_hoverPt[0];
        pt[1] = g_hoverPt[1];
        return hovered;
    }
    POINT cur{};
    const bool got = GetCursorPos(&cur) != 0;
    if (!hoverStillFresh(g_pressViewer != nullptr, got, cur.x, cur.y, g_pressScreen.x, g_pressScreen.y)) return nullptr;
    pt[0] = g_pressPt[0];
    pt[1] = g_pressPt[1];
    return g_pressViewer;
}

// The "Toggle pitch lock" key command (mod.json `commands`, bound by the user in Cubase's Key Commands). Turning it on needs
// Cuantify as Length Quantize (the Key Editor under the pointer, if the hover is fresh; without one, the global value) and a template anchor
// pitch; turning it off always works. Every toggle logs one line; a refused one also shows its reason at the pointer.
void togglePitchLock()
{
    if (g_hint.viewer) hintHide();
    if (g_pitchLockOn) {
        pitchLockOff("key command");
        ghostReevaluateAtPointer();
        return;
    }
    cb::Viewer* editor = freshHoverViewer();
    bool cuantify = false;
    if (editor) {
        cuantify = viewerSnapIsCuantify(editor);
    } else if (cb::SnapValue* ls = mi::globalSnap()) {
        cuantify = mi::snapValue(ls) == kCuantifySnapIndex;
    }
    if (cuantify) refreshAnchorPitchFromViewer(editor);
    const PitchLockToggle verdict = decidePitchLockToggle(false, cuantify, g_template.hasAnchorPitch());
    int32_t pt[2] = { 0, 0 };
    cb::Viewer* pointed = editorUnderPointer(pt);
    if (const char16_t* why = pitchLockRefusalHint(verdict, pointed != nullptr, refreshAndGetZhUi())) hintShow(pointed, pt, why);
    switch (verdict) {
    case PitchLockToggle::NotCuantify:
        g_H->log(g_H, CU_LOG_INFO, "pitch lock: not turned on (Length Quantize is not Cuantify)");
        return;
    case PitchLockToggle::NoAnchorPitch:
        g_H->log(g_H, CU_LOG_INFO, "pitch lock: not turned on (no template anchor pitch)");
        return;
    case PitchLockToggle::TurnOn:
    case PitchLockToggle::TurnOff:
        break;
    }
    g_pitchLockOn = true;
    g_H->log(g_H, CU_LOG_INFO, "pitch lock on (pitch %d)", g_template.anchorPitch);
    ghostReevaluateAtPointer();
}

void onPitchLockCommand(void*, const char*)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread()) return;
    togglePitchLock();
}

// The "Previous group" key command (mod.json `commands`): the framed group before the current one becomes the template, as
// if it had just been framed. Nothing else changes; a press while a gesture runs does nothing.
void previousGroup()
{
    if (g_hint.viewer) hintHide();
    if (g_scope.depth > 0 || g_inMouseDown > 0 || anyMouseButtonDown()) {
        g_H->log(g_H, CU_LOG_INFO, "previous group: not switched (a mouse gesture is running)");
        return;
    }
    int32_t pt[2] = { 0, 0 };
    cb::Viewer* pointed = editorUnderPointer(pt);
    bool cuantify = false;
    if (pointed) {
        cuantify = viewerSnapIsCuantify(pointed);
    } else if (cb::SnapValue* ls = mi::globalSnap()) {
        cuantify = mi::snapValue(ls) == kCuantifySnapIndex;
    }
    TemplateState next;
    const GroupRecall verdict = !cuantify                 ? GroupRecall::NotCuantify
                                : g_history.previous(next) ? GroupRecall::Done
                                                           : GroupRecall::NothingToSwitchTo;
    if (const char16_t* why = groupRecallHint(verdict, pointed != nullptr, refreshAndGetZhUi())) hintShow(pointed, pt, why);
    switch (verdict) {
    case GroupRecall::NotCuantify:
        g_H->log(g_H, CU_LOG_INFO, "previous group: not switched (Length Quantize is not Cuantify)");
        return;
    case GroupRecall::NothingToSwitchTo:
        g_H->log(g_H, CU_LOG_INFO, "previous group: not switched (no other group)");
        return;
    case GroupRecall::Done:
        break;
    }
    publishTemplateState(next);
    g_lastGroupSnapshot.clear();
    // The editor's selection stays: a repeated event for it must not capture it over the group just brought back.
    g_selSuppressor.armAdditional(g_lastSelIds);
    if (templateVelocityDiffers(next, toolbarVelocityNow())) g_velArbiter.onTemplateVelocityGiven();
    g_H->log(g_H, CU_LOG_INFO, "previous group: %zu of %zu (%zu notes, anchor pitch %d)", g_history.position(), g_history.size(),
             next.items.size(), next.anchorPitch);
    if (pointed) ghostOnMove(pointed, pt); // at once, with the pointer resting
}

void onPreviousGroupCommand(void*, const char*)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread()) return;
    previousGroup();
}

// The "Note Effects" key command: opens the popup for the range or the selected notes, and closes it again.
void onNoteEffectsCommand(void*, const char*)
{
    if (!g_active.load(std::memory_order_acquire) || !onUiThread()) return;
    if (g_hint.viewer) hintHide();
    int32_t pt[2] = { 0, 0 };
    cb::Viewer* pointed = editorUnderPointer(pt);
    const fxui::Toggled done = fxui::toggle(pointed);
    if (done == fxui::Toggled::Opened) ghostHide("note effects");
    if (done == fxui::Toggled::NothingChosen && pointed) hintShow(pointed, pt, noteEffectsHint(NoteEffectsHint::NothingChosen, refreshAndGetZhUi()));
}

bool onEffectTemplate(const std::vector<RawNote>& notes)
{
    TemplateState next;
    GroupSnapshot snapshot;
    if (!captureSelection(next, snapshot, notes, true)) return false;
    // A preview has no editor identities. Never tie a later selection edit to this shape.
    next.anchorId = 0;
    g_lastGroupSnapshot.clear();
    g_lastCapturedIds.clear();
    g_selSuppressor.armAdditional(g_lastSelIds);
    publishTemplateState(next);
    g_history.press(false);
    g_history.framed(next, {}, false);
    g_velArbiter.onTemplateVelocityGiven();
    g_H->log(g_H, CU_LOG_INFO, "note effects: stored %zu preview notes as template", notes.size());
    return true;
}

void onNoteEffectsRefused(cb::Viewer* viewer, const int32_t at[2], fxui::Refused why)
{
    const NoteEffectsHint hint = why == fxui::Refused::Recording ? NoteEffectsHint::Recording
                                 : why == fxui::Refused::Locked  ? NoteEffectsHint::Locked
                                 : why == fxui::Refused::Kept    ? NoteEffectsHint::Kept
                                                                 : NoteEffectsHint::NotWritten;
    hintShow(viewer, at, noteEffectsHint(hint, refreshAndGetZhUi()));
}

uint64_t onKeyDown(cb::Object* view, const int16_t* keyEvent)
{
    uint64_t r = me::original::keyDown(view, keyEvent);
    if (g_active.load(std::memory_order_acquire)) ghostFollowModifier(keyEvent);
    return r;
}

uint64_t onKeyUp(cb::Object* view, const int16_t* keyEvent)
{
    uint64_t r = me::original::keyUp(view, keyEvent);
    if (g_active.load(std::memory_order_acquire)) ghostFollowModifier(keyEvent);
    return r;
}

// ---------------------------------------------------------------------------
// Lifecycle (Cubays events + clean unload)
// ---------------------------------------------------------------------------
void deactivate()
{
    if (g_deactivated) return;
    g_deactivated = true;
    g_active.store(false, std::memory_order_release);

    if (g_commandSet && g_H && CU_HOST_HAS_FN(g_H, commandSetHandler)) {
        g_H->commandSetHandler(g_H, "togglePitchLock", nullptr, nullptr);
        g_H->commandSetHandler(g_H, "previousGroup", nullptr, nullptr);
        g_H->commandSetHandler(g_H, "noteEffects", nullptr, nullptr);
    }
    g_commandSet = false;

    if (g_selAdded) {
        ev::removeSelectionListener();
        g_selAdded = false;
    }

    if (g_eventToken && g_H && g_H->unsubscribe) {
        g_H->unsubscribe(g_eventToken);
        g_eventToken = 0;
    }

    // Restore stock Length Quantize value (if 25 -> 0 Quantize Link) and max (25 -> 24).
    if (cb::SnapValue* ls = mi::globalSnap()) {
        if (mi::snapValue(ls) == kCuantifySnapIndex) {
            setLengthSnapInternal(ls, kQuantizeLinkIndex);
        }
        if (mi::snapMax(ls) == kCuantifySnapIndex) {
            mi::setSnapMax(ls, kStockMaxSnapIndex);
        }
        if (g_H && g_H->log) {
            g_H->log(g_H, CU_LOG_INFO, "restored PLengthSnapValue stock max=%d value=%d", mi::snapMax(ls), mi::snapValue(ls));
        }
    }

    fxui::stop();
    rt::stop();
    ghostForget();
    hintForget();
    g_selSuppressor.clear();
    g_lastCapturedIds.clear();
    g_lastGroupSnapshot.clear();
    g_lastSelIds.clear();
    g_history.clear();
    g_directSize.clear();
    g_loggedOversized = false;
}

void onHostEvent(void*, CuEvent ev)
{
    if (ev == CU_EVENT_PROJECT_CHANGED) {
        fxui::projectChanged();
        g_selSuppressor.clear();
        g_lastCapturedIds.clear();
        g_lastGroupSnapshot.clear();
        g_lastSelIds.clear();
        g_directSize.clear();
        g_loggedOversized = false;
        // The core cannot name the active project (before 1.3.0): the groups of the one left are forgotten.
        if (g_history.size() > 0) g_H->log(g_H, CU_LOG_INFO, "previous group: %zu group(s) forgotten (project changed)", g_history.size());
        g_history.clear();
    } else if (ev == CU_EVENT_SHUTDOWN) {
        deactivate();
    }
}

// Gives the adapter every handler (each hook of the table has one) before the hooks go in.
void setAdapterHandlers()
{
    ev::Handlers evh{};
    evh.editStepUndo        = &onEditStepUndo;
    evh.editStepRedo        = &onEditStepRedo;
    evh.editStepAdded       = &onEditStepAdded;
    evh.postSelChange       = &onPostSelChange;
    evh.directSize          = &onDirectSize;
    evh.trimApply           = &onTrimApply;
    evh.velocityRun         = &onVelocityRun;
    evh.controllerPaintMove = &onControllerPaintMove;
    evh.laneSetVelocity     = &onLaneSetVelocity;
    evh.controllerCurve     = &onControllerCurve;
    evh.scaleCurveRun       = &onScaleCurveRun;
    evh.infoLineUpdate      = &onInfoLineUpdate;
    evh.listUpdate          = &onListUpdate;
    evh.lengthCommandDoIt   = &onLengthCommandDoIt;
    evh.verticalCommandDoIt = &onVerticalCommandDoIt;
    ev::setHandlers(evh);

    me::Handlers meh{};
    meh.mouseMove  = &onMouseMove;
    meh.mouseLeave = &onMouseLeave;
    meh.mouseDown  = &onMouseDown;
    meh.setTool    = &onSetTool;
    meh.viewerDtor = &onViewerDtor;
    meh.drawEvents = &onDrawEvents;
    meh.keyDown    = &onKeyDown;
    meh.keyUp      = &onKeyUp;
    me::setHandlers(meh);

    mi::Handlers mih{};
    mih.snapToString      = &onSnapToString;
    mih.snapSetInt        = &onSnapSetInt;
    mih.snapFromString    = &onSnapFromString;
    mih.getInsertLength   = &onGetInsertLength;
    mih.snapResolve       = &onSnapResolve;
    mih.getInsertVelocity = &onGetInsertVelocity;
    mih.insertRun         = &onInsertRun;
    mih.gestureStart      = &onGestureStart;
    mih.gestureMove       = &onGestureMove;
    mih.gestureDragLength = &onGestureDragLength;
    mih.paintMove         = &onPaintMove;
    mih.curveManipulation = &onCurveManipulation;
    mih.chordRun          = &onChordRun;
    mih.chordDragLength   = &onChordDragLength;
    mih.writeProject      = &onWriteProject;
    mih.writePrefs        = &onWritePrefs;
    mih.writeArchive      = &onWriteArchive;
    mih.readProject       = &onReadProject;
    mih.readPrefs         = &onReadPrefs;
    mih.readArchive       = &onReadArchive;
    mih.readEditSettings  = &onReadEditSettings;
    mih.intValueSetInt    = &onIntValueSetInt;
    mih.gesturePitch      = &onGesturePitch;
    mi::setHandlers(mih);

    er::Handlers erh{};
    erh.sizeEndManipulation = &onSizeEndManipulation;
    er::setHandlers(erh);
}

} // namespace

extern "C" CU_EXPORT int CubaysModMain(const CuHost* host)
{
    if (!host || host->apiVersion < 1 ||
        host->structSize < offsetof(CuHost, hookSymbol) + sizeof(host->hookSymbol)) {
        return 1;
    }
    g_H = host;
    ghost::setHost(host);
    g_uiThreadId = GetCurrentThreadId();
    g_deactivated = false;
    refreshAndGetZhUi();

    // 1-3. The adapter's start-up checks, all or nothing: verified build, layer-3 API, every symbol, every vtable slot
    //      and slot RVA, the global Length Quantize value (each miss is logged; nothing is installed then).
    if (!cb::init(host)) {
        return 1;
    }
    cb::SnapValue* lengthSnap = mi::globalSnap();
    const int32_t curMax = mi::snapMax(lengthSnap);

    // 4. Read the user settings (declared in mod.json; re-read at use time afterwards).
    loadSettings();

    // 4b. v2: build the scratch note once and prove its setters round-trip (a failure only switches the ghost off).
    ghostSelfCheck();

    // 5. Install all hooks (inactive until g_active is set).
    setAdapterHandlers();
    if (!cb::installHooks()) {
        return 1;
    }

    // 5b. The Range Selection tool part (its own checks and hooks; without it the rest of the mod runs on).
    startRangeTool();
    fxui::start(host, { &onNoteEffectsRefused, &onEffectTemplate });

    // 6. Subscribe to MSelection::ChangeEvent and Cubays lifecycle events.
    g_selAdded = ev::addSelectionListener(&onSelectionChange);
    if (!g_selAdded) {
        g_H->log(g_H, CU_LOG_WARN, "MSelection::ChangeEvent listener registration failed");
    }
    if (host->subscribe) {
        g_eventToken = host->subscribe(host, &onHostEvent, nullptr);
    }

    // 7. Activate and raise global Length Quantize max 24 -> 25 (Drum Editor untouched).
    g_active.store(true, std::memory_order_release);
    mi::setSnapMax(lengthSnap, kCuantifySnapIndex);
    g_H->log(g_H, CU_LOG_INFO, "raised global PLengthSnapValue max %d -> %d (lengthSnap=%p, curVal=%d)",
             curMax, mi::snapMax(lengthSnap), static_cast<void*>(lengthSnap), mi::snapValue(lengthSnap));

    logToolbarVelocityBox();

    // The key commands (declared in mod.json). An older core has no commandSetHandler: they are then unavailable.
    if (!CU_HOST_HAS_FN(host, commandSetHandler)) {
        g_H->log(g_H, CU_LOG_WARN, "key commands unavailable: this core has no commandSetHandler; no pitch lock, no previous group, no note effects");
    } else {
        const std::pair<const char*, CuCommandFn> commands[] = {
            { "togglePitchLock", &onPitchLockCommand },
            { "previousGroup",   &onPreviousGroupCommand },
            { "noteEffects",     &onNoteEffectsCommand },
        };
        for (const auto& [id, fn] : commands) {
            if (host->commandSetHandler(host, id, fn, nullptr) == 0) {
                g_H->log(g_H, CU_LOG_WARN, "key command %s is not declared in mod.json", id);
            } else {
                g_commandSet = true;
                g_H->log(g_H, CU_LOG_INFO, "key command registered: %s", id);
            }
        }
    }

    // 8. Restore saved Cuantify selection if enabled in settings.
    if (g_settings.selected) {
        setLengthSnapInternal(lengthSnap, kCuantifySnapIndex);
        g_H->log(g_H, CU_LOG_INFO, "restored saved Cuantify selection (index 25)");
    }

    g_H->log(g_H, CU_LOG_INFO,
             "active on Cubase %s (velocitySource=%s, ghost=%s, dragThresholdPx=%d, groupTemplate=%s, doubleClickFollows=%s, ghostOtherValues=%s, selected=%s)",
             host->hostVersion,
             velocitySourceName(g_settings.velocitySource),
             g_settings.ghost ? "true" : "false",
             g_settings.dragThresholdPx,
             g_settings.groupTemplate ? "true" : "false",
             g_settings.doubleClickFollows ? "true" : "false",
             g_settings.ghostOtherValues ? "true" : "false",
             g_settings.selected ? "true" : "false");
    return 0;
}

extern "C" CU_EXPORT void CubaysModExit(void)
{
    deactivate();
}
