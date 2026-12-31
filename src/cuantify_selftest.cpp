#include "cuantify_effects_selftest.h"
#include "cuantify_history.h"
#include "cuantify_logic.h"
#include "cuantify_range.h"
#include "cubase/touchpoints_json.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <vector>

namespace {

using namespace cuantify;

int g_failed = 0;
int g_passed = 0;

void check(bool cond, const char* expr, int line)
{
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)
#define CHECK_NEAR(a, b, eps) check(std::fabs((a) - (b)) <= (eps), #a " ~= " #b, __LINE__)

void testSettingsParsing()
{
    CHECK(parseBoolSetting("true", false) == true);
    CHECK(parseBoolSetting("TRUE", false) == true);
    CHECK(parseBoolSetting(" 1 ", false) == true);
    CHECK(parseBoolSetting("false", true) == false);
    CHECK(parseBoolSetting("0", true) == false);
    CHECK(parseBoolSetting("garbage", true) == true);
    CHECK(parseBoolSetting(nullptr, false) == false);

    CHECK(parseThresholdSetting("4", 0) == 4);
    CHECK(parseThresholdSetting("0", 4) == 0);
    CHECK(parseThresholdSetting("16", 4) == 16);
    CHECK(parseThresholdSetting("-5", 4) == 0);
    CHECK(parseThresholdSetting("99", 4) == 16);
    CHECK(parseThresholdSetting("bad", 4) == 4);
    CHECK(parseThresholdSetting(nullptr, 4) == 4);
}

void testTemplateCaptureRules()
{
    TemplateState tpl;
    GroupSnapshot snap;

    // Empty initially
    CHECK(!tpl.hasValue());
    CHECK(!tpl.isGroup());

    // Deselect (0 notes) does not change empty template
    CHECK(!captureSelection(tpl, snap, {}, true));
    CHECK(!tpl.hasValue());

    // Invalid / non-positive lengths are rejected (never poison template with <= 0)
    TemplateState badTpl;
    CHECK(!captureSingleNote(badTpl, 0.0, 100, 60, 0));
    CHECK(!captureSingleNote(badTpl, -120.0, 100, 60, 0));
    CHECK(!captureSingleNote(badTpl, std::nan(""), 100, 60, 0));
    CHECK(!badTpl.hasValue());

    // Single note capture
    CHECK(captureSelection(tpl, snap, { RawNote{ 480.0, 960.0, 60, 116, 101 } }, true));
    CHECK(tpl.hasValue());
    CHECK(!tpl.isGroup());
    CHECK(tpl.kind == TemplateKind::Single);
    CHECK_NEAR(tpl.anchorLengthTicks, 960.0, 1e-6);
    CHECK(tpl.anchorVelocity == 116);

    // Deselect keeps previous single template
    CHECK(!captureSelection(tpl, snap, {}, true));
    CHECK(tpl.kind == TemplateKind::Single);
    CHECK_NEAR(tpl.anchorLengthTicks, 960.0, 1e-6);

    // Multi-select with groupTemplate=false keeps previous single template
    std::vector<RawNote> chord = {
        { 1920.0, 480.0, 72, 104, 1 }, // C4
        { 1920.0, 480.0, 65, 92,  2 }, // F3 (tied earliest, lowest -> anchor!)
        { 1920.0, 480.0, 69, 86,  3 }, // A3
    };
    CHECK(!captureSelection(tpl, snap, chord, false));
    CHECK(tpl.kind == TemplateKind::Single);
    CHECK_NEAR(tpl.anchorLengthTicks, 960.0, 1e-6);

    // Multi-select with groupTemplate=true captures group, anchor = earliest & lowest
    CHECK(captureSelection(tpl, snap, chord, true));
    CHECK(tpl.isGroup());
    CHECK(tpl.items.size() == 3);
    CHECK(snap.valid());
    CHECK_NEAR(snap.notes[0].startTicks, 1920.0, 1e-6);
    CHECK(snap.notes[0].pitch == 65);
    CHECK(tpl.items[0].dp == 0 && tpl.items[0].dtTicks == 0.0 && tpl.items[0].velocity == 92);
    CHECK(tpl.items[1].dp == 4 && tpl.items[1].dtTicks == 0.0 && tpl.items[1].velocity == 86);
    CHECK(tpl.items[2].dp == 7 && tpl.items[2].dtTicks == 0.0 && tpl.items[2].velocity == 104);
    CHECK_NEAR(tpl.anchorLengthTicks, 480.0, 1e-6);
    CHECK(tpl.anchorVelocity == 92);

    // Melodic phrase with staggered starts (anchor = earliest even if higher pitch!)
    std::vector<RawNote> phrase = {
        { 1200.0, 240.0, 60, 84, 11 }, // C3 later
        { 960.0,  240.0, 67, 72, 12 }, // G3 earliest -> anchor
        { 1440.0, 120.0, 71, 42, 13 }, // B3 latest
    };
    CHECK(captureSelection(tpl, snap, phrase, true));
    CHECK(tpl.isGroup());
    CHECK(snap.notes[0].pitch == 67);
    CHECK_NEAR(snap.notes[0].startTicks, 960.0, 1e-6);
    CHECK(tpl.items[0].dp == 0  && tpl.items[0].dtTicks == 0.0   && tpl.items[0].velocity == 72);
    CHECK(tpl.items[1].dp == -7 && tpl.items[1].dtTicks == 240.0 && tpl.items[1].velocity == 84);
    CHECK(tpl.items[2].dp == 4  && tpl.items[2].dtTicks == 480.0 && tpl.items[2].velocity == 42);

    // Updating one item by ID preserves the group
    CHECK(updateGroupSnapshotNote(tpl, snap, 13, 1440.0, 71, 360.0, 99));
    CHECK(tpl.isGroup());
    CHECK_NEAR(tpl.items[2].lengthTicks, 360.0, 1e-6);
    CHECK(tpl.items[2].velocity == 99);

    // Left-edge resize moving a later note earlier than the previous anchor re-normalizes anchor
    CHECK(updateGroupSnapshotNote(tpl, snap, 11, 480.0, 60, 960.0, 88));
    CHECK(tpl.isGroup());
    CHECK(snap.notes[0].pitch == 60);
    CHECK_NEAR(snap.notes[0].startTicks, 480.0, 1e-6);
    CHECK(tpl.items[0].dp == 0 && tpl.items[0].dtTicks == 0.0 && tpl.items[0].lengthTicks == 960.0);
    CHECK(tpl.items[1].dp == 7 && tpl.items[1].dtTicks == 480.0);
}

// Regression: strict weak ordering under near-tied floating-point timestamps and long chains.
void testNearTiedStartsStrictWeakOrdering()
{
    // The exact cycle-inducing triple in all 6 permutations.
    std::vector<RawNote> base = {
        { 0.0,    480.0, 70, 100, 1 },
        { 0.8e-6, 480.0, 65, 90,  2 },
        { 1.6e-6, 480.0, 60, 80,  3 },
    };
    int perm[3] = { 0, 1, 2 };
    do {
        std::vector<RawNote> input = { base[perm[0]], base[perm[1]], base[perm[2]] };
        TemplateState tpl;
        GroupSnapshot snap;
        CHECK(captureSelection(tpl, snap, input, true));
        CHECK(tpl.isGroup());
        CHECK(tpl.items.size() == 3);
        // Cluster 0 contains {0.0 (70), 0.8e-6 (65)} -> lowest pitch in cluster 0 is 65 (anchor).
        // Cluster 1 contains {1.6e-6 (60)}. Order must be identical across all 6 input permutations.
        CHECK(snap.notes[0].pitch == 65);
        CHECK(snap.notes[1].pitch == 70);
        CHECK(snap.notes[2].pitch == 60);
        CHECK_NEAR(tpl.items[0].dtTicks, 0.0, 1e-9);
    } while (std::next_permutation(perm, perm + 3));

    // Large chain of 200 notes spaced by 0.5e-6 ticks in reverse pitch order (would break intransitive sort).
    std::vector<RawNote> chain;
    chain.reserve(200);
    for (int i = 0; i < 200; ++i) {
        chain.push_back(RawNote{
            static_cast<double>(i) * 0.5e-6,
            240.0,
            127 - (i % 100),
            100,
            static_cast<uint64_t>(i + 1)
        });
    }
    // Reverse and interleave to stress std::sort partitioning.
    std::reverse(chain.begin(), chain.end());
    TemplateState chainTpl;
    GroupSnapshot chainSnap;
    CHECK(captureSelection(chainTpl, chainSnap, chain, true));
    CHECK(chainTpl.isGroup());
    CHECK(chainTpl.items.size() == 200);
    // Anchor must come from the earliest cluster {0.0, 0.5e-6, 1.0e-6} -> pitches {127, 126, 125} -> lowest is 125.
    CHECK(chainSnap.notes[0].pitch == 125);
    CHECK(chainTpl.items[0].dp == 0);
    CHECK_NEAR(chainTpl.items[0].dtTicks, 0.0, 1e-9);
}

// Regression: sequential per-note left-edge resize of a chord + moved/transposed group updates.
void testSequentialBatchLeftEdgeResizeAndMove()
{
    TemplateState tpl;
    GroupSnapshot snap;
    std::vector<RawNote> chord = {
        { 480.0, 480.0, 60, 100, 501 }, // C3
        { 480.0, 480.0, 64, 95,  502 }, // E3
        { 480.0, 480.0, 67, 90,  503 }, // G3
    };
    CHECK(captureSelection(tpl, snap, chord, true));

    // Left-edge drag by -240 ticks (start 480 -> 240, len 480 -> 720), delivered sequentially note by note.
    CHECK(updateGroupSnapshotNote(tpl, snap, 501, 240.0, 60, 720.0, 100));
    CHECK(updateGroupSnapshotNote(tpl, snap, 502, 240.0, 64, 720.0, 95));
    CHECK(updateGroupSnapshotNote(tpl, snap, 503, 240.0, 67, 720.0, 90));

    CHECK(tpl.isGroup());
    CHECK(tpl.items.size() == 3);
    CHECK_NEAR(tpl.anchorLengthTicks, 720.0, 1e-6);
    CHECK(tpl.items[0].dp == 0 && tpl.items[0].dtTicks == 0.0 && std::fabs(tpl.items[0].lengthTicks - 720.0) < 1e-6);
    CHECK(tpl.items[1].dp == 4 && tpl.items[1].dtTicks == 0.0 && std::fabs(tpl.items[1].lengthTicks - 720.0) < 1e-6);
    CHECK(tpl.items[2].dp == 7 && tpl.items[2].dtTicks == 0.0 && std::fabs(tpl.items[2].lengthTicks - 720.0) < 1e-6);

    // Moved (+1920 ticks) and transposed (+5 semitones) group still updates cleanly by note ID.
    CHECK(updateGroupSnapshotNote(tpl, snap, 501, 2160.0, 65, 960.0, 110));
    CHECK(updateGroupSnapshotNote(tpl, snap, 502, 2160.0, 69, 960.0, 105));
    CHECK(updateGroupSnapshotNote(tpl, snap, 503, 2160.0, 72, 960.0, 100));
    CHECK_NEAR(tpl.anchorLengthTicks, 960.0, 1e-6);
    CHECK(tpl.anchorVelocity == 110);
    CHECK(tpl.items[0].dp == 0 && tpl.items[1].dp == 4 && tpl.items[2].dp == 7);
    CHECK(tpl.items[0].dtTicks == 0.0 && tpl.items[1].dtTicks == 0.0 && tpl.items[2].dtTicks == 0.0);
}

// Regression: multi-view SelectionSuppressor persists across synced ChangeEvents.
void testSelectionSuppressorPersistence()
{
    SelectionSuppressor sup;
    CHECK(!sup.isActive());
    CHECK(!sup.matchesAndMaintain({ 10, 20, 30 }));

    // Arm after a 3-note group stamp (or 2 surviving notes after pitch drop).
    sup.arm({ 30, 10, 20 });
    CHECK(sup.isActive());

    // 1st ChangeEvent (PKeyEditViewer) in one order -> suppressed, stays armed!
    CHECK(sup.matchesAndMaintain({ 10, 20, 30 }));
    CHECK(sup.isActive());

    // 2nd ChangeEvent (PMidiControllerView Velocity Lane) in another order -> STILL suppressed!
    CHECK(sup.matchesAndMaintain({ 20, 30, 10 }));
    CHECK(sup.isActive());

    // 3rd ChangeEvent (extra CC lane) -> STILL suppressed!
    CHECK(sup.matchesAndMaintain({ 30, 20, 10 }));
    CHECK(sup.isActive());

    // User clicks a different selection -> NOT suppressed, and disarms cleanly.
    CHECK(!sup.matchesAndMaintain({ 10, 20 }));
    CHECK(!sup.isActive());
    CHECK(!sup.matchesAndMaintain({ 10, 20, 30 }));

    // Arming with empty list leaves inactive.
    sup.arm({});
    CHECK(!sup.isActive());

    // Regression: multi-viewer Undo/Redo arms multiple distinct ID sets simultaneously.
    sup.clear();
    sup.armAdditional({ 100, 101 });         // Key Editor post-undo selection
    sup.armAdditional({ 200, 201, 202 });    // List Editor / 2nd Key Editor post-undo selection
    sup.armAdditional({ 101, 100 });         // duplicate in different order -> deduplicated
    sup.armAdditional({});                   // empty ignored
    CHECK(sup.isActive());
    CHECK(sup.setCount() == 2);

    // Deferred ChangeEvents from both viewers and their synced velocity lanes are all suppressed.
    CHECK(sup.matchesAndMaintain({ 101, 100 }));
    CHECK(sup.isActive());
    CHECK(sup.matchesAndMaintain({ 202, 200, 201 }));
    CHECK(sup.isActive());
    CHECK(sup.matchesAndMaintain({ 100, 101 }));
    CHECK(sup.isActive());

    // Any unrelated selection clears all armed sets.
    CHECK(!sup.matchesAndMaintain({ 999 }));
    CHECK(!sup.isActive());
    CHECK(sup.setCount() == 0);
}

// Regression: same-membership refresh ChangeEvents do not recapture.
void testSelectionIdCache()
{
    SelectionIdCache cache;
    CHECK(cache.empty());
    CHECK(!cache.matches({ 10, 20 }));

    // Capture {10, 20, 30}
    cache.set({ 30, 10, 20, 10 });
    CHECK(!cache.empty());
    // Same membership in any order matches -> refresh skipped
    CHECK(cache.matches({ 10, 20, 30 }));
    CHECK(cache.matches({ 20, 30, 10 }));
    // Different membership does not match -> allows recapture
    CHECK(!cache.matches({ 10, 20 }));
    CHECK(!cache.matches({ 10, 20, 31 }));
    CHECK(!cache.matches({}));

    // Deselect clears cache so re-selecting the same note later recaptures it
    cache.clear();
    CHECK(cache.empty());
    CHECK(!cache.matches({ 10, 20, 30 }));
}

// Regression: selection exceeding kMaxGroupTemplateNotes leaves existing template unchanged.
void testOversizedSelectionLeavesTemplateUnchanged()
{
    TemplateState tpl;
    GroupSnapshot snap;
    CHECK(captureSingleNote(tpl, 480.0, 112, 60, 0));

    // Exactly kMaxGroupTemplateNotes (256) succeeds.
    std::vector<RawNote> atCap;
    atCap.reserve(kMaxGroupTemplateNotes);
    for (size_t i = 0; i < kMaxGroupTemplateNotes; ++i) {
        atCap.push_back(RawNote{ static_cast<double>(i) * 120.0, 120.0, 60, 80, static_cast<uint64_t>(i + 1) });
    }
    CHECK(captureSelection(tpl, snap, atCap, true));
    CHECK(tpl.isGroup());
    CHECK(tpl.items.size() == kMaxGroupTemplateNotes);

    // Reset to a distinct single-note template, then select 257 notes -> must leave template untouched.
    CHECK(captureSingleNote(tpl, 960.0, 77, 60, 0));
    std::vector<RawNote> overCap = atCap;
    overCap.push_back(RawNote{ 99999.0, 120.0, 62, 80, 9999 });
    CHECK(!captureSelection(tpl, snap, overCap, true));
    CHECK(tpl.kind == TemplateKind::Single);
    CHECK_NEAR(tpl.anchorLengthTicks, 960.0, 1e-6);
    CHECK(tpl.anchorVelocity == 77);
}

void testGroupStampAndPitchDrop()
{
    TemplateState tpl;
    GroupSnapshot snap;
    std::vector<RawNote> notes = {
        { 0.0,   480.0, 60, 90,  1 }, // anchor
        { 120.0, 240.0, 72, 110, 2 }, // +12 st
        { 240.0, 120.0, 48, 50,  3 }, // -12 st
    };
    CHECK(captureSelection(tpl, snap, notes, true));

    // Normal stamp at C3 (60), template velocities
    GroupStampResult r1 = buildGroupStamp(tpl, 3840.0, plainGroupPitches(tpl, 60), true, 100);
    CHECK(r1.droppedPitch == 0);
    CHECK(r1.notes.size() == 3);
    CHECK(r1.notes[0].isAnchor && r1.notes[0].pitch == 60 && r1.notes[0].startTicks == 3840.0 && r1.notes[0].velocity == 90);
    CHECK(!r1.notes[1].isAnchor && r1.notes[1].pitch == 72 && r1.notes[1].startTicks == 3960.0 && r1.notes[1].velocity == 110);
    CHECK(!r1.notes[2].isAnchor && r1.notes[2].pitch == 48 && r1.notes[2].startTicks == 4080.0 && r1.notes[2].velocity == 50);

    // Copy velocity OFF -> all notes get stockVelocity
    GroupStampResult r2 = buildGroupStamp(tpl, 0.0, plainGroupPitches(tpl, 60), false, 77);
    CHECK(r2.notes.size() == 3);
    CHECK(r2.notes[0].velocity == 77 && r2.notes[1].velocity == 77 && r2.notes[2].velocity == 77);

    // High pitch drop (> 127)
    GroupStampResult rHigh = buildGroupStamp(tpl, 0.0, plainGroupPitches(tpl, 120), true, 100);
    CHECK(rHigh.droppedPitch == 1);
    CHECK(rHigh.notes.size() == 2);
    CHECK(rHigh.notes[0].pitch == 120 && rHigh.notes[1].pitch == 108);

    // Low pitch drop (< 0)
    GroupStampResult rLow = buildGroupStamp(tpl, 0.0, plainGroupPitches(tpl, 5), true, 100);
    CHECK(rLow.droppedPitch == 1);
    CHECK(rLow.notes.size() == 2);
    CHECK(rLow.notes[0].pitch == 5 && rLow.notes[1].pitch == 17);
}

void testDeltaResizeAndRelativeDrags()
{
    // Grow by +240 ticks
    double dUp = computeGroupResizeDelta(720.0, 480.0);
    CHECK_NEAR(dUp, 240.0, 1e-6);
    CHECK_NEAR(applyGroupLengthDelta(480.0, dUp), 720.0, 1e-6);
    CHECK_NEAR(applyGroupLengthDelta(120.0, dUp), 360.0, 1e-6);

    // Shrink by -360 ticks: short note clamps at 1/128 = 15 ticks (no drift on drag back!)
    double dDown = computeGroupResizeDelta(120.0, 480.0);
    CHECK_NEAR(dDown, -360.0, 1e-6);
    CHECK_NEAR(applyGroupLengthDelta(120.0, dDown), 15.0, 1e-6);
    CHECK_NEAR(applyGroupLengthDelta(480.0, dDown), 120.0, 1e-6);

    // Drag back out to delta = 0 -> short note returns to exact 120 ticks (no floor drift)
    CHECK_NEAR(applyGroupLengthDelta(120.0, computeGroupResizeDelta(480.0, 480.0)), 120.0, 1e-6);

    // Alt-pitch preservation & out-of-range drop check (matches buildGroupStamp)
    CHECK(pitchInRange(0) && pitchInRange(127) && !pitchInRange(-1) && !pitchInRange(128));
    CHECK(computeRelativePitch(64, 4) == 68);
    CHECK(computeRelativePitch(125, 7) == 127);
    CHECK(computeRelativePitch(2, -7) == 0);

    // Vertical velocity-drag relative preservation & 1..127 clamp
    CHECK(computeRelativeVelocity(80, 110, 100) == 90);
    CHECK(computeRelativeVelocity(120, 115, 100) == 127);
    CHECK(computeRelativeVelocity(10, 50, 100) == 1);
}

void testLengthSnapLabels()
{
    // Menu item: "Quantize Link (Cuantify)" / zh "\u91CF\u5316\u94FE\u63A5 (Cuantify)"; closed toolbar box: plain "Cuantify" in both languages.
    CHECK(formatLengthSnapLabelU16(true, false)  == u"Quantize Link (Cuantify)");
    CHECK(formatLengthSnapLabelU16(true, true)   == u"\u91CF\u5316\u94FE\u63A5 (Cuantify)");
    CHECK(formatLengthSnapLabelU16(false, false) == u"Cuantify");
    CHECK(formatLengthSnapLabelU16(false, true)  == u"Cuantify");
}

void testDragThresholdLatch()
{
    DragThresholdLatch latch;
    latch.reset(100);

    // <= 4 px stays locked
    CHECK(!latch.allowDrag(100, 4));
    CHECK(!latch.allowDrag(104, 4));
    CHECK(!latch.allowDrag(96, 4));

    // Shift-move shifts reference without unlocking
    latch.onShiftMove(200);
    CHECK(!latch.allowDrag(204, 4));
    CHECK(!latch.allowDrag(196, 4));

    // > 4 px unlocks and latches even when dragging back to refX
    CHECK(latch.allowDrag(205, 4));
    CHECK(latch.allowDrag(200, 4));
    CHECK(latch.allowDrag(199, 4));

    // Threshold 0 disables deadzone immediately
    latch.reset(50);
    CHECK(latch.allowDrag(50, 0));
}

void testVelocitySourceSetting()
{
    CHECK(parseVelocitySource("latest", VelocitySource::Toolbar) == VelocitySource::Latest);
    CHECK(parseVelocitySource("template", VelocitySource::Latest) == VelocitySource::Template);
    CHECK(parseVelocitySource(" Toolbar ", VelocitySource::Latest) == VelocitySource::Toolbar);
    CHECK(parseVelocitySource("TEMPLATE", VelocitySource::Latest) == VelocitySource::Template);
    CHECK(parseVelocitySource("garbage", VelocitySource::Template) == VelocitySource::Template);
    CHECK(parseVelocitySource("", VelocitySource::Toolbar) == VelocitySource::Toolbar);
    CHECK(parseVelocitySource(nullptr, VelocitySource::Latest) == VelocitySource::Latest);
    CHECK(std::string(velocitySourceName(VelocitySource::Latest)) == "latest");
    CHECK(std::string(velocitySourceName(VelocitySource::Template)) == "template");
    CHECK(std::string(velocitySourceName(VelocitySource::Toolbar)) == "toolbar");

    // Nothing stored -> default (latest)
    CHECK(resolveVelocitySource(nullptr, nullptr) == VelocitySource::Latest);
    // Old copyVelocity=false -> toolbar; copyVelocity=true -> the default, latest
    CHECK(resolveVelocitySource(nullptr, "false") == VelocitySource::Toolbar);
    CHECK(resolveVelocitySource(nullptr, "0") == VelocitySource::Toolbar);
    CHECK(resolveVelocitySource(nullptr, "true") == VelocitySource::Latest);
    CHECK(resolveVelocitySource(nullptr, "garbage") == VelocitySource::Latest);
    // A stored velocitySource wins over the old key
    CHECK(resolveVelocitySource("template", "false") == VelocitySource::Template);
    CHECK(resolveVelocitySource("latest", "false") == VelocitySource::Latest);
    CHECK(resolveVelocitySource("toolbar", "true") == VelocitySource::Toolbar);
    // An invalid stored value falls back to the old key
    CHECK(resolveVelocitySource("garbage", "false") == VelocitySource::Toolbar);
    CHECK(resolveVelocitySource("garbage", nullptr) == VelocitySource::Latest);

    // Defaults of the Settings struct
    Settings st;
    CHECK(st.velocitySource == VelocitySource::Latest);
    CHECK(st.ghost == true);
    CHECK(st.groupTemplate == true);
    CHECK(st.dragThresholdPx == 4);
    CHECK(st.doubleClickFollows == false); // a double-click insert is stock unless the user switches it on
    CHECK(st.ghostOtherValues == true);
}

void testVelocityArbiterLatestWins()
{
    VelocityArbiter a;
    // Fresh start: nothing given to a note yet -> the toolbar box governs
    CHECK(a.winner == VelocityArbiter::Winner::Toolbar);
    CHECK(!a.useTemplateVelocity(VelocitySource::Latest, true));
    // No template: never the template's velocity, whatever the source
    CHECK(!a.useTemplateVelocity(VelocitySource::Template, false));
    CHECK(!a.useTemplateVelocity(VelocitySource::Latest, false));

    // The user gives a velocity to a note -> template wins (latest), until the box is changed
    a.onTemplateVelocityGiven();
    CHECK(a.useTemplateVelocity(VelocitySource::Latest, true));
    a.onToolbarChanged();
    CHECK(!a.useTemplateVelocity(VelocitySource::Latest, true));
    a.onTemplateVelocityGiven();
    CHECK(a.useTemplateVelocity(VelocitySource::Latest, true));
    a.onToolbarChanged();
    a.onToolbarChanged(); // same side twice stays put
    CHECK(!a.useTemplateVelocity(VelocitySource::Latest, true));

    // Fixed sources ignore the ordering entirely
    a.onTemplateVelocityGiven();
    CHECK(a.useTemplateVelocity(VelocitySource::Template, true));
    CHECK(!a.useTemplateVelocity(VelocitySource::Toolbar, true));
    a.onToolbarChanged();
    CHECK(a.useTemplateVelocity(VelocitySource::Template, true));
    CHECK(!a.useTemplateVelocity(VelocitySource::Toolbar, true));

    // Demo steps 7-9: box 60 then draw (60), note velocity 90 then draw (90), template mode, toolbar mode
    VelocityArbiter d;
    d.onToolbarChanged();                                        // box set to 60
    CHECK(!d.useTemplateVelocity(VelocitySource::Latest, true)); // new note takes the box (60)
    d.onTemplateVelocityGiven();                                 // a note's velocity set to 90
    CHECK(d.useTemplateVelocity(VelocitySource::Latest, true));  // new note takes the template (90)
    d.onToolbarChanged();                                        // box changed afterwards
    CHECK(d.useTemplateVelocity(VelocitySource::Template, true));
    CHECK(!d.useTemplateVelocity(VelocitySource::Toolbar, true));
}

void testGroupStampVelocityChoice()
{
    TemplateState tpl;
    GroupSnapshot snap;
    std::vector<RawNote> grp = {
        { 0.0,   240.0, 60, 90, 1 },
        { 120.0, 240.0, 64, 70, 2 },
    };
    CHECK(captureSelection(tpl, snap, grp, true));
    GroupStampResult tv = buildGroupStamp(tpl, 0.0, plainGroupPitches(tpl, 60), true, 33);
    CHECK(tv.notes.size() == 2 && tv.notes[0].velocity == 90 && tv.notes[1].velocity == 70);
    GroupStampResult bv = buildGroupStamp(tpl, 0.0, plainGroupPitches(tpl, 60), false, 33);
    CHECK(bv.notes.size() == 2 && bv.notes[0].velocity == 33 && bv.notes[1].velocity == 33);
}

void testSelectionVelocityRule()
{
    // A note Cubase just inserted with the box velocity (100) and auto-selected: nothing was given to it.
    TemplateState one;
    CHECK(captureSingleNote(one, 480.0, 100, 60, 0));
    CHECK(!templateVelocityDiffers(one, 100));
    // The user selects a note with another velocity: the template side comes in front.
    CHECK(templateVelocityDiffers(one, 60));
    // Groups: any differing velocity counts, all equal does not.
    TemplateState grp;
    GroupSnapshot snap;
    std::vector<RawNote> same = { { 0.0, 240.0, 60, 90, 1 }, { 0.0, 240.0, 64, 90, 2 } };
    CHECK(captureSelection(grp, snap, same, true));
    CHECK(!templateVelocityDiffers(grp, 90));
    CHECK(templateVelocityDiffers(grp, 91));
    std::vector<RawNote> mixed = { { 0.0, 240.0, 60, 90, 1 }, { 0.0, 240.0, 64, 70, 2 } };
    CHECK(captureSelection(grp, snap, mixed, true));
    CHECK(templateVelocityDiffers(grp, 90));
    // No template, unknown box value
    TemplateState none;
    CHECK(!templateVelocityDiffers(none, 100));
    CHECK(templateVelocityDiffers(one, -1) == (clampVelocity(100) != clampVelocity(-1)));
}

void testGhostPlan()
{
    // No template yet: one note, stock length (0 = ask the viewer), toolbar velocity
    TemplateState none;
    GhostPlan p0 = buildGhostPlan(none, 64, plainGroupPitches(none, 64), false, 77);
    CHECK(p0.notes.size() == 1);
    CHECK(p0.notes[0].isAnchor && p0.notes[0].pitch == 64 && p0.notes[0].velocity == 77);
    CHECK(p0.notes[0].dtTicks == 0.0 && p0.notes[0].lengthTicks == 0.0);
    // Even when the source says template, no template -> the toolbar velocity
    GhostPlan p0b = buildGhostPlan(none, 64, plainGroupPitches(none, 64), true, 77);
    CHECK(p0b.notes.size() == 1 && p0b.notes[0].velocity == 77);

    // Single note template
    TemplateState single;
    CHECK(captureSingleNote(single, 960.0, 116, 60, 0));
    GhostPlan p1 = buildGhostPlan(single, 60, plainGroupPitches(single, 60), true, 80);
    CHECK(p1.notes.size() == 1);
    CHECK_NEAR(p1.notes[0].lengthTicks, 960.0, 1e-9);
    CHECK(p1.notes[0].pitch == 60 && p1.notes[0].velocity == 116);
    GhostPlan p1b = buildGhostPlan(single, 60, plainGroupPitches(single, 60), false, 80);
    CHECK(p1b.notes.size() == 1 && p1b.notes[0].velocity == 80 && p1b.notes[0].lengthTicks == 960.0);

    // Group: three notes, melodic (anchor = earliest note), hover at pitch 60
    TemplateState grp;
    GroupSnapshot snap;
    std::vector<RawNote> notes = {
        { 960.0,  240.0, 67, 72, 1 }, // anchor
        { 1200.0, 240.0, 60, 84, 2 }, // +240 ticks, -7
        { 1440.0, 120.0, 71, 42, 3 }, // +480 ticks, +4
    };
    CHECK(captureSelection(grp, snap, notes, true));
    GhostPlan p2 = buildGhostPlan(grp, 60, plainGroupPitches(grp, 60), true, 100);
    CHECK(p2.notes.size() == 3 && p2.droppedPitch == 0);
    CHECK(p2.notes[0].isAnchor && p2.notes[0].pitch == 60 && p2.notes[0].dtTicks == 0.0);
    CHECK(p2.notes[1].pitch == 53 && p2.notes[1].dtTicks == 240.0 && p2.notes[1].velocity == 84);
    CHECK(p2.notes[2].pitch == 64 && p2.notes[2].dtTicks == 480.0 && p2.notes[2].lengthTicks == 120.0);
    CHECK(p2.notes[0].velocity == 72 && p2.notes[2].velocity == 42);
    GhostPlan p2b = buildGhostPlan(grp, 60, plainGroupPitches(grp, 60), false, 99);
    CHECK(p2b.notes.size() == 3);
    for (const auto& n : p2b.notes) CHECK(n.velocity == 99);

    // Out-of-range drop: hover near the top, the +4 note would be 128 -> not shown, the others stay
    GhostPlan p3 = buildGhostPlan(grp, 124, plainGroupPitches(grp, 124), true, 100);
    CHECK(p3.notes.size() == 2 && p3.droppedPitch == 1);
    for (const auto& n : p3.notes) CHECK(n.pitch >= 0 && n.pitch <= 127);
    // Hover near the bottom: the -7 note would be below 0
    GhostPlan p4 = buildGhostPlan(grp, 3, plainGroupPitches(grp, 3), true, 100);
    CHECK(p4.notes.size() == 2 && p4.droppedPitch == 1);
    CHECK(p4.notes[0].isAnchor && p4.notes[0].pitch == 3);
    // Exactly at the edges stays
    GhostPlan p5 = buildGhostPlan(grp, 7, plainGroupPitches(grp, 7), true, 100);
    CHECK(p5.notes.size() == 3 && p5.notes[1].pitch == 0);
    GhostPlan p6 = buildGhostPlan(grp, 123, plainGroupPitches(grp, 123), true, 100);
    CHECK(p6.notes.size() == 3 && p6.notes[2].pitch == 127);
    // Anchor itself outside 0..127: nothing at all
    CHECK(buildGhostPlan(grp, 128, plainGroupPitches(grp, 128), true, 100).notes.empty());
    CHECK(buildGhostPlan(single, -1, plainGroupPitches(single, -1), true, 100).notes.empty());
    CHECK(buildGhostPlan(none, 200, plainGroupPitches(none, 200), false, 100).notes.empty());
}

// A model of Cubase's snap for a non-zero delta (search order 0..11 in the direction of the move, then the other way; an octave at a
// time back into 0..127). `scales` = pitch classes of the scale from a project time on; an empty set gives no answer.
struct ModelScale {
    struct From { double time; std::vector<int32_t> classes; };
    std::vector<From> scales;
    int calls = 0;
    std::vector<int32_t> visible;    // the rows a folded keyboard shows; empty = all

    bool has(double time, int32_t pitch) const
    {
        if (!visible.empty() && std::find(visible.begin(), visible.end(), pitch) == visible.end()) return false;
        const From* at = &scales.front();
        for (const From& f : scales) {
            if (f.time <= time) at = &f;
        }
        return std::find(at->classes.begin(), at->classes.end(), pitch % 12) != at->classes.end();
    }
    static bool snap(void* user, int32_t& pitch, double projTime, int32_t delta)
    {
        ModelScale& m = *static_cast<ModelScale*>(user);
        ++m.calls;
        if (delta == 0) {
            for (int32_t k = 0; k < 24; ++k) {
                const int32_t q = pitch + (k % 2 ? (k + 1) / 2 : -(k / 2));
                if (q >= 0 && q <= 127 && m.has(projTime, q)) {
                    pitch = q;
                    return true;
                }
            }
            return false;
        }
        const int32_t dir = delta > 0 ? 1 : -1;
        for (int32_t octave = 0; octave < 12; ++octave) {
            const int32_t base = pitch - dir * octave * 12;
            if (base < 0 || base > 127) continue;
            for (int32_t k = 0; k < 23; ++k) {
                const int32_t q = base + dir * (k < 12 ? k : 11 - k);
                if (q >= 0 && q <= 127 && m.has(projTime, q)) {
                    pitch = q;
                    return true;
                }
            }
        }
        pitch -= delta;
        return false;
    }
};
bool noAnswer(void*, int32_t& pitch, double, int32_t delta) { pitch -= delta; return false; }
bool wrongWay(void*, int32_t& pitch, double, int32_t delta) { pitch -= 2 * delta; return true; }
bool standsStill(void*, int32_t& pitch, double, int32_t delta) { pitch -= delta; return true; }

TemplateState chordTemplate(const std::vector<int32_t>& pitches, double gap = 0.0)
{
    std::vector<RawNote> notes;
    for (size_t i = 0; i < pitches.size(); ++i) {
        notes.push_back({ gap * static_cast<double>(i), 240.0, pitches[i], 100, static_cast<uint64_t>(i) + 1 });
    }
    TemplateState tpl;
    GroupSnapshot snap;
    CHECK(captureSelection(tpl, snap, notes, true));
    return tpl;
}
std::vector<GroupNotePlace> placesAt(const TemplateState& tpl, double start, int32_t displayOffset = 0)
{
    std::vector<GroupNotePlace> places;
    for (const auto& item : tpl.items) places.push_back({ true, start + item.dtTicks, displayOffset });
    return places;
}
std::vector<int32_t> onScale(const TemplateState& tpl, int32_t row, ModelScale& m, double start = 0.0)
{
    return scaleGroupPitches(tpl, row, placesAt(tpl, start), false, &ModelScale::snap, &m);
}

void testScaleGroupPitches()
{
    using P = std::vector<int32_t>;
    const P cMajor{ 0, 2, 4, 5, 7, 9, 11 };
    ModelScale major{ { { 0.0, cMajor } } };
    const TemplateState ceg = chordTemplate({ 60, 64, 67 });
    const TemplateState dfa = chordTemplate({ 62, 65, 69 });

    // the worked examples, both ways
    CHECK(onScale(ceg, 62, major) == (P{ 62, 65, 69 }));
    CHECK(onScale(dfa, 60, major) == (P{ 60, 64, 67 }));
    CHECK(onScale(ceg, 59, major) == (P{ 59, 62, 65 }));
    CHECK(onScale(ceg, 71, major) == (P{ 71, 74, 77 }));
    // the framed row and whole octaves in the group's own scale: the same shape, every other note asked once
    major.calls = 0;
    CHECK(onScale(ceg, 60, major) == (P{ 60, 64, 67 }));
    CHECK(onScale(ceg, 72, major) == (P{ 72, 76, 79 }) && onScale(ceg, 36, major) == (P{ 36, 40, 43 }));
    CHECK(major.calls == 6);
    CHECK(onScale(ceg, 74, major) == (P{ 74, 77, 81 }) && onScale(ceg, 47, major) == (P{ 47, 50, 53 }));
    // notes outside the scale land in it on every row (on a tie upwards), the framed one and the octaves included
    const TemplateState cEflatG = chordTemplate({ 60, 63, 67 });
    CHECK(onScale(cEflatG, 60, major) == (P{ 60, 64, 67 }) && onScale(cEflatG, 72, major) == (P{ 72, 76, 79 }));
    CHECK(onScale(cEflatG, 62, major) == (P{ 62, 64, 69 }) && onScale(cEflatG, 59, major) == (P{ 59, 62, 65 }));

    // stamps elsewhere do not count: the row decides
    TemplateState used = ceg;
    CHECK(setAnchorNote(used, 62, 77, 3) && used.anchorPitch == 62 && used.framedPitch == 60);
    CHECK(onScale(used, 64, major) == onScale(ceg, 64, major) && onScale(used, 62, major) == (P{ 62, 65, 69 }));
    used.anchorPitch = 65; // a pitch-only edit
    CHECK(onScale(used, 60, major) == (P{ 60, 64, 67 }));

    // equal to repeated arrow-key steps of the whole group, for every row of the scale
    const std::vector<P> scales{ cMajor, { 9, 11, 0, 2, 4, 5, 8 }, { 0, 2, 4, 7, 9 }, { 0, 3, 5, 6, 7, 10 } };
    int cases = 0, different = 0;
    for (const P& classes : scales) {
        ModelScale m{ { { 0.0, classes } } };
        P rows;
        for (int32_t p = 36; p < 85; ++p) {
            if (m.has(0.0, p)) rows.push_back(p);
        }
        for (size_t i = 0; i + 4 < rows.size(); ++i) {
            if (rows[i + 4] >= 72 || rows[i] < 48) continue;
            const P chord{ rows[i], rows[i + 2], rows[i + 4] };
            const TemplateState tpl = chordTemplate(chord);
            for (int32_t row : rows) {
                P arrows = chord;
                while (arrows[0] != row) {
                    const int32_t dir = row > arrows[0] ? 1 : -1;
                    for (int32_t& p : arrows) {
                        p += dir;
                        ModelScale::snap(&m, p, 0.0, dir);
                    }
                }
                ++cases;
                if (onScale(tpl, row, m) != arrows) ++different;
            }
        }
    }
    CHECK(cases > 800 && different == 0);

    // each note at its own time: C major until 480, D flat major after
    const P dFlatMajor{ 1, 3, 5, 6, 8, 10, 0 };
    ModelScale change{ { { 0.0, cMajor }, { 480.0, dFlatMajor } } };
    const TemplateState arpeggio = chordTemplate({ 60, 64, 67 }, 240.0);
    CHECK(onScale(arpeggio, 62, change, 0.0) == (P{ 62, 65, 70 }));       // 0, 240: C major; 480: D flat major (G, A flat, B flat)
    CHECK(onScale(arpeggio, 62, change, 240.0) == (P{ 62, 66, 70 }));     // the second note is behind the change now
    // the framed row and an octave away under another chord: C minor has no E, the notes before the change keep theirs
    ModelScale toMinor{ { { 0.0, cMajor }, { 960.0, { 0, 2, 3, 5, 7, 8, 10 } } } };
    CHECK(onScale(ceg, 60, toMinor, 960.0) == (P{ 60, 65, 67 }) && onScale(ceg, 72, toMinor, 960.0) == (P{ 72, 77, 79 }));
    CHECK(onScale(ceg, 48, toMinor, 0.0) == (P{ 48, 52, 55 }) && onScale(arpeggio, 60, toMinor, 720.0) == (P{ 60, 65, 67 }));
    // a wide-open scale at a time without a chord: plain intervals
    ModelScale open{ { { 0.0, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 } } } };
    CHECK(onScale(ceg, 62, open) == plainGroupPitches(ceg, 62));

    // plain intervals: no answer, the wrong way, no move, no place, no function
    CHECK(scaleGroupPitches(ceg, 62, placesAt(ceg, 0.0), false, &noAnswer, nullptr) == (P{ 62, 66, 69 }));
    CHECK(scaleGroupPitches(ceg, 62, placesAt(ceg, 0.0), false, &wrongWay, nullptr) == (P{ 62, 66, 69 }));
    CHECK(scaleGroupPitches(ceg, 62, placesAt(ceg, 0.0), false, &standsStill, nullptr) == (P{ 62, 66, 69 }));
    CHECK(scaleGroupPitches(cEflatG, 60, placesAt(cEflatG, 0.0), false, &noAnswer, nullptr) == (P{ 60, 63, 67 }));
    ModelScale nothing{ { { 0.0, {} } } };
    CHECK(onScale(ceg, 62, nothing) == (P{ 62, 66, 69 }));
    std::vector<GroupNotePlace> oneMissing = placesAt(ceg, 0.0);
    oneMissing[1].usable = false;
    CHECK(scaleGroupPitches(ceg, 62, oneMissing, false, &ModelScale::snap, &major) == (P{ 62, 66, 69 }));
    CHECK(scaleGroupPitches(ceg, 62, {}, false, &ModelScale::snap, &major) == (P{ 62, 66, 69 }));
    CHECK(scaleGroupPitches(ceg, 62, placesAt(ceg, 0.0), false, nullptr, nullptr) == (P{ 62, 66, 69 }));

    // the edges: Cubase wraps by an octave there, the note then keeps its plain interval (and is dropped when that is outside)
    int32_t wrapped = 128;
    CHECK(ModelScale::snap(&major, wrapped, 0.0, 1) && wrapped < 127);
    const TemplateState high = chordTemplate({ 115, 119, 122 });          // G, B, D
    CHECK(onScale(high, 119, major) == (P{ 119, 122, 125 }));             // B, D, F
    CHECK(onScale(high, 122, major) == (P{ 122, 125, 129 }));             // D, F; the third has no row above G8
    CHECK(buildGroupStamp(high, 0.0, onScale(high, 122, major), true, 100).droppedPitch == 1);
    const TemplateState low = chordTemplate({ 7, 2 }, 240.0);             // G, D below it
    CHECK(onScale(low, 4, major) == (P{ 4, -1 }));                        // E; D, C, then nothing: plain, dropped

    const TemplateState edge = chordTemplate({ 110, 114, 127 });          // the octave above leaves the range: plain, dropped
    CHECK(onScale(edge, 122, major) == (P{ 122, 127, 139 }));

    // transposed display: the scale holds for the displayed pitches
    CHECK(scaleGroupPitches(ceg, 61, placesAt(ceg, 0.0, 1), false, &ModelScale::snap, &major) == (P{ 61, 66, 68 }));   // shown C#-F-G# -> D-G-A
    CHECK(scaleGroupPitches(ceg, 60, placesAt(ceg, 0.0, 1), false, &ModelScale::snap, &major) == (P{ 60, 64, 68 }));   // shown C#-F-G#: F stays, G# -> A

    // keyboard folded to the rows with events (C3 E3 G3 C4): the snap knows only these. An octave away and on the framed row every
    // note keeps its interval and Cubase is not asked; other rows go by the visible rows, like the arrow keys there
    ModelScale rows = major;
    rows.visible = { 60, 64, 67, 72 };
    const auto folded = [&](const TemplateState& tpl, int32_t row) {
        return scaleGroupPitches(tpl, row, placesAt(tpl, 0.0), true, &ModelScale::snap, &rows);
    };
    CHECK(onScale(ceg, 72, rows) == (P{ 72, 72, 72 }));                   // what asking there would give
    rows.calls = 0;
    CHECK(folded(ceg, 72) == (P{ 72, 76, 79 }) && folded(ceg, 48) == (P{ 48, 52, 55 }));
    CHECK(folded(ceg, 60) == (P{ 60, 64, 67 }) && folded(cEflatG, 60) == (P{ 60, 63, 67 }) && folded(cEflatG, 72) == (P{ 72, 75, 79 }));
    CHECK(rows.calls == 0);
    CHECK(folded(ceg, 64) == (P{ 64, 67, 72 }) && folded(ceg, 64) == onScale(ceg, 64, rows));
    // unfolded the same rows land in the scale
    CHECK(onScale(ceg, 72, major) == (P{ 72, 76, 79 }) && onScale(cEflatG, 60, major) == (P{ 60, 64, 67 }));
    CHECK(onScale(cEflatG, 72, major) == (P{ 72, 76, 79 }) && onScale(ceg, 64, major) == (P{ 64, 67, 71 }));

    // singles have no group pitches; a missing entry stamps nothing
    TemplateState single;
    CHECK(captureSingleNote(single, 480.0, 100, 60, 1) && single.framedPitch == 60);
    CHECK(onScale(single, 62, major).empty() && plainGroupPitches(single, 62).empty());
    CHECK(buildGroupStamp(ceg, 0.0, {}, true, 100).notes.empty());

    // ghost and stamp on the same pitches
    const P moved = onScale(ceg, 62, major);
    const GhostPlan ghost = buildGhostPlan(ceg, 62, moved, true, 100);
    const GroupStampResult stamp = buildGroupStamp(ceg, 0.0, moved, true, 100);
    CHECK(ghost.notes.size() == 3 && stamp.notes.size() == 3);
    for (size_t i = 0; i < 3; ++i) CHECK(ghost.notes[i].pitch == moved[i] && stamp.notes[i].pitch == moved[i] && stamp.notes[i].item == i);

    // conversion noise around a chord change does not move the question to the other side
    CHECK(scaleTime(1919.9999999998) == 1920.0 && scaleTime(1920.0000000002) == 1920.0 && scaleTime(1919.99) == 1919.99);

    // a hover's answer is used again only for a large group, in the same cell and row, for a moment
    HoverAsk last;
    last.atMs = 1000; last.viewerKey = 1; last.ctxKey = 2; last.tplSeq = 3; last.snapped = 2.5; last.anchorPitch = 62; last.scaleOn = true;
    HoverAsk now = last;
    now.atMs = 1000 + kHoverAskMaxAgeMs;
    CHECK(hoverAnswerStillGood(last, now, 256) && !hoverAnswerStillGood(last, now, kHoverAskAlwaysNotes));
    CHECK(!hoverAnswerStillGood(HoverAsk{}, now, 256));
    ++now.atMs;
    CHECK(!hoverAnswerStillGood(last, now, 256));
    auto differs = [&](auto change) { HoverAsk n = last; change(n); return !hoverAnswerStillGood(last, n, 256); };
    CHECK(differs([](HoverAsk& n) { n.viewerKey = 9; }) && differs([](HoverAsk& n) { n.ctxKey = 9; }) && differs([](HoverAsk& n) { n.tplSeq = 9; }));
    CHECK(differs([](HoverAsk& n) { n.snapped = 2.625; }) && differs([](HoverAsk& n) { n.anchorPitch = 64; }));
    CHECK(differs([](HoverAsk& n) { n.scaleOn = false; }) && differs([](HoverAsk& n) { n.pitchLock = true; }) && differs([](HoverAsk& n) { n.transposed = true; }) && differs([](HoverAsk& n) { n.folded = true; }));

    // the ghost is another one when only the group's pitches changed
    CHECK(makeGhostKey(0.0, 62, kNoAnchorPitch, true, 1, 25, true, 40, 1, 0.0, moved) ==
          makeGhostKey(0.0, 62, kNoAnchorPitch, true, 1, 25, true, 40, 1, 0.0, moved));
    CHECK(!(makeGhostKey(0.0, 62, kNoAnchorPitch, true, 1, 25, true, 40, 1, 0.0, moved) ==
            makeGhostKey(0.0, 62, kNoAnchorPitch, true, 1, 25, true, 40, 1, 0.0, plainGroupPitches(ceg, 62))));
}

void testGhostGeometry()
{
    // Row height: (int)(zoom * 10 * 7/12 + 0.5)
    CHECK(keyRowHeight(1.0) == 6);
    CHECK(keyRowHeight(2.0) == 12);
    CHECK(keyRowHeight(0.1) == 1);   // never below 1
    CHECK(keyRowHeight(0.0) == 6);   // invalid zoom -> default zoom
    CHECK(keyRowHeight(std::nan("")) == 6);

    // Rect: width >= 1, right edge +1, top = bottom - rowH
    PxRect a = ghostRect(100, 160, 500, 6);
    CHECK(a.l == 100 && a.r == 161 && a.b == 500 && a.t == 494);
    PxRect tiny = ghostRect(100, 100, 500, 6);   // zero width -> 1 px, then +1
    CHECK(tiny.l == 100 && tiny.r == 102);
    PxRect neg = ghostRect(100, 90, 500, 6);     // end before start -> 1 px, then +1
    CHECK(neg.r == 102);

    // Hover position -> ghost rects of a stamped group: same row height, offsets shift only x
    PxRect g0 = ghostRect(100, 220, 500, 6);
    PxRect g1 = ghostRect(220, 340, 524, 6);
    CHECK(g0.t == 494 && g1.t == 518);

    // Intersection with the dirty rect (inflated)
    PxRect dirtyHit{ 150, 490, 400, 520 };
    PxRect dirtyNear{ 163, 490, 400, 520 };
    PxRect dirtyMiss{ 170, 490, 400, 520 };
    PxRect dirtyFar{ 0, 0, 90, 100 };
    CHECK(rectsIntersect(a, dirtyHit, 0));
    CHECK(!rectsIntersect(a, dirtyMiss, 0));
    CHECK(rectsIntersect(a, dirtyNear, 4));
    CHECK(!rectsIntersect(a, dirtyFar, 4));
    PxRect u = unionRect(g0, g1);
    CHECK(u.l == 100 && u.r == 341 && u.t == 494 && u.b == 524);
    PxRect infl = inflateRect(a, 2);
    CHECK(infl.l == 98 && infl.t == 492 && infl.r == 163 && infl.b == 502);
    PxRect expectA{ 100, 494, 161, 500 };
    CHECK(a == expectA);
}

// Template anchor pitch capture (v3 pitch lock): every capture path stores the anchor's stored pitch.
void testTemplateAnchorPitch()
{
    TemplateState tpl;
    GroupSnapshot snap;
    CHECK(tpl.anchorPitch == kNoAnchorPitch && !tpl.hasAnchorPitch() && tpl.anchorId == 0);

    // Direct single capture, clamped into 0..127
    CHECK(captureSingleNote(tpl, 480.0, 100, 72, 41));
    CHECK(tpl.anchorPitch == 72 && tpl.hasAnchorPitch() && tpl.anchorId == 41);
    CHECK(captureSingleNote(tpl, 480.0, 100, 200, 0));
    CHECK(tpl.anchorPitch == 127);
    CHECK(captureSingleNote(tpl, 480.0, 100, -3, 0));
    CHECK(tpl.anchorPitch == 0 && tpl.hasAnchorPitch());

    // A rejected capture leaves the previous anchor pitch alone
    CHECK(captureSingleNote(tpl, 480.0, 100, 55, 0));
    CHECK(!captureSingleNote(tpl, 0.0, 100, 90, 0));
    CHECK(tpl.anchorPitch == 55);

    // Single selected note
    CHECK(captureSelection(tpl, snap, { RawNote{ 0.0, 240.0, 64, 90, 1 } }, true));
    CHECK(tpl.kind == TemplateKind::Single && tpl.anchorPitch == 64 && tpl.anchorId == 1);

    // Group: the anchor is the earliest note (lowest pitch when tied), not the lowest or highest overall
    std::vector<RawNote> chord = {
        { 480.0, 240.0, 72, 90, 1 },
        { 480.0, 240.0, 65, 90, 2 }, // tied earliest, lowest -> anchor
        { 480.0, 240.0, 69, 90, 3 },
    };
    CHECK(captureSelection(tpl, snap, chord, true));
    CHECK(tpl.isGroup() && tpl.anchorPitch == 65 && tpl.anchorId == 2);
    std::vector<RawNote> phrase = {
        { 1200.0, 240.0, 60, 84, 11 },
        { 960.0,  240.0, 67, 72, 12 }, // earliest -> anchor, although not the lowest
        { 1440.0, 120.0, 71, 42, 13 },
    };
    CHECK(captureSelection(tpl, snap, phrase, true));
    CHECK(tpl.isGroup() && tpl.anchorPitch == 67);

    // Re-normalizing after an edit follows the new anchor
    CHECK(updateGroupSnapshotNote(tpl, snap, 11, 480.0, 61, 960.0, 88));
    CHECK(tpl.isGroup() && tpl.anchorPitch == 61);

    // A selection that is rejected (groupTemplate off) keeps the old anchor pitch
    CHECK(!captureSelection(tpl, snap, chord, false));
    CHECK(tpl.anchorPitch == 61);

    // The lock decision: lock on + template with an anchor pitch
    TemplateState none;
    CHECK(lockedAnchorPitch(tpl, true) == 61);
    CHECK(lockedAnchorPitch(tpl, false) == kNoAnchorPitch);        // lock off: stock
    CHECK(lockedAnchorPitch(none, true) == kNoAnchorPitch);        // no template: stock
    CHECK(captureSingleNote(tpl, 480.0, 100, 0, 0));
    CHECK(lockedAnchorPitch(tpl, true) == 0);                      // pitch 0 is a valid lock
}

// The stamp anchor rule: earliest note; notes starting within 1e-6 ticks of it tie; lowest pitch wins the tie.
void testSelectionAnchorPitch()
{
    CHECK(selectionAnchorPitch({}) == kNoAnchorPitch);
    CHECK(selectionAnchorPitch({ { 0.0, 0.0, 60, 90, 1 } }) == kNoAnchorPitch); // unusable (zero length)
    CHECK(selectionAnchorPitch({ { 100.0, 240.0, 70, 90, 1 } }) == 70);

    // Earliest wins over lower pitch
    CHECK(selectionAnchorPitch({ { 480.0, 240.0, 50, 90, 1 }, { 240.0, 240.0, 80, 90, 2 } }) == 80);
    // Exact tie: lowest pitch
    CHECK(selectionAnchorPitch({ { 480.0, 240.0, 72, 90, 1 }, { 480.0, 240.0, 65, 90, 2 }, { 480.0, 240.0, 69, 90, 3 } }) == 65);
    // Near tie (within 1e-6 ticks of the earliest): still tied, lowest pitch wins
    CHECK(selectionAnchorPitch({ { 480.0, 240.0, 72, 90, 1 }, { 480.0 + 0.5e-6, 240.0, 60, 90, 2 } }) == 60);
    // Later than the tie window: not tied
    CHECK(selectionAnchorPitch({ { 480.0, 240.0, 72, 90, 1 }, { 480.0 + 2e-6, 240.0, 60, 90, 2 } }) == 72);

    // Agrees with captureSelection's anchor on every set used above (the two must never drift apart)
    std::vector<std::vector<RawNote>> sets = {
        { { 480.0, 240.0, 50, 90, 1 }, { 240.0, 240.0, 80, 90, 2 } },
        { { 480.0, 240.0, 72, 90, 1 }, { 480.0, 240.0, 65, 90, 2 }, { 480.0, 240.0, 69, 90, 3 } },
        { { 480.0, 240.0, 72, 90, 1 }, { 480.0 + 0.5e-6, 240.0, 60, 90, 2 } },
        { { 480.0, 240.0, 72, 90, 1 }, { 480.0 + 2e-6, 240.0, 60, 90, 2 } },
        { { 0.0, 120.0, 60, 90, 5 }, { 0.0, 120.0, 60, 90, 4 }, { 0.0, 120.0, 64, 90, 6 } },
    };
    for (const auto& set : sets) {
        TemplateState t;
        GroupSnapshot snap;
        CHECK(captureSelection(t, snap, set, true));
        CHECK(t.anchorPitch == selectionAnchorPitch(set));
    }
}

// Anchor pitch follows the notes last touched: pitch-only edits and click-inserts.
void testAnchorPitchFollowsLastTouched()
{
    // Group {C, E, G} selected, anchor = C (id 1)
    std::vector<RawNote> chord = {
        { 480.0, 240.0, 60, 90, 1 },
        { 480.0, 240.0, 64, 90, 2 },
        { 480.0, 240.0, 67, 90, 3 },
    };
    TemplateState tpl;
    GroupSnapshot snap;
    CHECK(captureSelection(tpl, snap, chord, true));
    CHECK(tpl.anchorPitch == 60 && tpl.anchorId == 1);

    // Transpose the whole group up a fifth: same ids, same count -> the lock pitch follows
    std::vector<RawNote> up = chord;
    for (auto& n : up) n.pitch += 7;
    CHECK(refreshAnchorPitch(tpl, up));
    CHECK(tpl.anchorPitch == 67);
    CHECK(lockedAnchorPitch(tpl, true) == 67);
    CHECK(!refreshAnchorPitch(tpl, up));                       // nothing new: no change reported
    CHECK(tpl.isGroup() && tpl.items.size() == 3 && tpl.items[1].dp == 4); // shape untouched (pitch-only refresh)

    // Moved down an octave
    std::vector<RawNote> down = chord;
    for (auto& n : down) n.pitch -= 12;
    CHECK(refreshAnchorPitch(tpl, down) && tpl.anchorPitch == 48);

    // Not the template's notes: other ids, other count, empty, or no template -> untouched
    std::vector<RawNote> other = { { 480.0, 240.0, 90, 90, 11 }, { 480.0, 240.0, 94, 90, 12 }, { 480.0, 240.0, 97, 90, 13 } };
    CHECK(!refreshAnchorPitch(tpl, other) && tpl.anchorPitch == 48);
    std::vector<RawNote> fewer = { chord[0], chord[1] };
    CHECK(!refreshAnchorPitch(tpl, fewer) && tpl.anchorPitch == 48);
    std::vector<RawNote> more = chord;
    more.push_back({ 480.0, 240.0, 30, 90, 4 });
    CHECK(!refreshAnchorPitch(tpl, more) && tpl.anchorPitch == 48);
    CHECK(!refreshAnchorPitch(tpl, {}) && tpl.anchorPitch == 48);
    TemplateState none;
    CHECK(!refreshAnchorPitch(none, chord) && none.anchorPitch == kNoAnchorPitch);

    // The stamp rule picks the anchor: a note moved to start earlier than the old anchor becomes it
    std::vector<RawNote> reorder = chord;
    reorder[2].startTicks = 240.0;      // G starts first now
    reorder[2].pitch = 70;
    CHECK(refreshAnchorPitch(tpl, reorder) && tpl.anchorPitch == 70);

    // Single note template: its own pitch edit refreshes
    TemplateState one;
    CHECK(captureSingleNote(one, 480.0, 100, 64, 9));
    CHECK(one.anchorPitch == 64 && one.anchorId == 9);
    CHECK(refreshAnchorPitch(one, { { 0.0, 480.0, 71, 100, 9 } }) && one.anchorPitch == 71);
    CHECK(!refreshAnchorPitch(one, { { 0.0, 480.0, 40, 100, 8 } }) && one.anchorPitch == 71); // another note: not an edit of it

    // Click-insert (single or stamped group, Shift or not): the inserted anchor's final pitch is the lock pitch
    CHECK(setAnchorNote(tpl, 55, 77, 3));
    CHECK(tpl.anchorPitch == 55 && tpl.anchorId == 77);
    CHECK(tpl.isGroup() && tpl.items.size() == 3);             // template shape stays
    CHECK(lockedAnchorPitch(tpl, true) == 55);
    CHECK(setAnchorNote(tpl, 300, 77, 3) && tpl.anchorPitch == 127); // clamped
    CHECK(!setAnchorNote(none, 55, 77, 3) && none.anchorPitch == kNoAnchorPitch); // no template: nothing to set
    // A transposed stamped group (the stamp's own notes {77, ...}) then follows again
    std::vector<RawNote> stamped = {
        { 960.0, 240.0, 55, 90, 77 }, { 960.0, 240.0, 59, 90, 78 }, { 960.0, 240.0, 62, 90, 79 },
    };
    for (auto& n : stamped) n.pitch += 2;
    CHECK(setAnchorNote(tpl, 55, 77, 3) && refreshAnchorPitch(tpl, stamped) && tpl.anchorPitch == 57);

    // A stamp that dropped out-of-range extras: 2 of the template's 3 notes stayed in the part and are selected.
    // The set is the stamped notes (anchorSetSize 2), not the template, so transposing them moves the lock.
    TemplateState dropped;
    CHECK(captureSelection(dropped, snap, chord, true) && dropped.items.size() == 3);
    CHECK(setAnchorNote(dropped, 120, 91, 2));
    CHECK(dropped.anchorSetSize == 2 && dropped.items.size() == 3);
    std::vector<RawNote> stampedTwo = { { 960.0, 240.0, 120, 90, 91 }, { 960.0, 240.0, 124, 90, 92 } };
    CHECK(!refreshAnchorPitch(dropped, { stampedTwo[0] }));               // one of them only: not the set
    CHECK(!refreshAnchorPitch(dropped, chord));                            // the template's 3 notes: not the set
    for (auto& n : stampedTwo) n.pitch -= 5;
    CHECK(refreshAnchorPitch(dropped, stampedTwo) && dropped.anchorPitch == 115);

    // Chord tool insert: the anchor is the chord's earliest note, lowest pitch on a tie, and the set is the chord
    TemplateState withTpl;
    CHECK(captureSingleNote(withTpl, 480.0, 100, 40, 5));
    std::vector<RawNote> chordInserted = {
        { 960.0, 240.0, 67, 90, 21 }, { 960.0, 240.0, 60, 90, 22 }, { 960.0, 240.0, 64, 90, 23 },
    };
    CHECK(setAnchorFromSelection(withTpl, chordInserted));
    CHECK(withTpl.anchorPitch == 60 && withTpl.anchorId == 22 && withTpl.anchorSetSize == 3);
    CHECK(withTpl.kind == TemplateKind::Single && withTpl.anchorLengthTicks == 480.0); // the Chord tool never replaces the template
    std::vector<RawNote> chordUp = chordInserted;
    for (auto& n : chordUp) n.pitch += 3;
    CHECK(refreshAnchorPitch(withTpl, chordUp) && withTpl.anchorPitch == 63);
    CHECK(!setAnchorFromSelection(withTpl, {}) && withTpl.anchorPitch == 63);
    CHECK(!setAnchorFromSelection(none, chordInserted) && none.anchorPitch == kNoAnchorPitch);

    // Fewer notes than the chord: not the set
    CHECK(!refreshAnchorPitch(withTpl, { chordUp[0], chordUp[1] }));
}

// Which clicks insert (ghost + pitch lock) and the modifier mask the pinned gesture shows to the stock onMove.
void testInsertToolAndLockedGestureMods()
{
    // Draw tool: always; Object Selection tool: only with Alt held (raw Alt bit, no Tool Modifiers entry); anything else: never
    CHECK(toolInsertsOnClick(true, false, false));
    CHECK(toolInsertsOnClick(true, false, true));
    CHECK(!toolInsertsOnClick(false, true, false));
    CHECK(toolInsertsOnClick(false, true, true));
    CHECK(!toolInsertsOnClick(false, false, true));
    CHECK(!toolInsertsOnClick(false, false, false));

    // Ghost for other Length Quantize values: `ghost` is the master switch; only Cuantify needs no extra setting
    CHECK(ghostAllowedForSnap(true, true, true));
    CHECK(ghostAllowedForSnap(true, false, true));         // Cuantify: as before
    CHECK(ghostAllowedForSnap(true, true, false));         // other value, option on: stock ghost
    CHECK(!ghostAllowedForSnap(true, false, false));       // other value, option off: none
    CHECK(!ghostAllowedForSnap(false, true, true));        // master off: none anywhere
    CHECK(!ghostAllowedForSnap(false, true, false));

    // Double-click insert setting: only Select tool without Alt is a double-click insert; it is the only one switched off
    // (classified by the gesture state's Alt counter: 1 = Select tool with Alt at mouse-down, 0 = anything else)
    CHECK(insertGestureFollowsCuantify(true, true, 0));    // setting on: everything follows
    CHECK(insertGestureFollowsCuantify(true, false, 0));
    CHECK(!insertGestureFollowsCuantify(false, true, 0));  // off: Select tool, no Alt at mouse-down -> stock
    CHECK(insertGestureFollowsCuantify(false, true, 1));   // Select + Alt keeps following
    CHECK(insertGestureFollowsCuantify(false, false, 0));  // Draw tool / other tools keep following
    CHECK(insertGestureFollowsCuantify(false, false, 1));

    // Default setting: the double-click is stock, and the note it leaves replaces an earlier group template
    CHECK(!insertGestureFollowsCuantify(Settings{}.doubleClickFollows, true, 0));
    CHECK(insertGestureFollowsCuantify(Settings{}.doubleClickFollows, true, 1));
    CHECK(insertGestureFollowsCuantify(Settings{}.doubleClickFollows, false, 0));
    TemplateState tpl;
    GroupSnapshot snap;
    CHECK(captureSelection(tpl, snap, { { 0.0, 960.0, 60, 110, 1 }, { 0.0, 960.0, 64, 110, 2 } }, true) && tpl.isGroup());
    CHECK(captureSingleNote(tpl, 120.0, 40, 72, 3));       // what onInsertRun records after a single-note insert
    CHECK(!tpl.isGroup() && tpl.anchorLengthTicks == 120.0 && tpl.anchorVelocity == 40 && tpl.anchorPitch == 72);
    CHECK(tpl.anchorId == 3 && tpl.anchorSetSize == 1);

    // Pinned gesture: Alt off, every other bit as it is (Shift is no longer forced)
    CHECK(kModShift == 1 && kModAlt == 2);
    CHECK(pitchLockedGestureMods(0) == 0);                 // stock drag length
    CHECK(pitchLockedGestureMods(1) == 1);                 // a Shift the user holds keeps its stock meaning
    CHECK(pitchLockedGestureMods(2) == 0);                 // Alt held: no pitch drag
    CHECK(pitchLockedGestureMods(3) == 1);
    CHECK(pitchLockedGestureMods(4) == 4);                 // Ctrl kept
    CHECK(pitchLockedGestureMods(7) == 5);
    CHECK(pitchLockedGestureMods(8) == 8);                 // Win kept
}

void testSnapSlotRules()
{
    CHECK(snapFlagsAreMenuEnum(0x800u));
    CHECK(snapFlagsAreMenuEnum(0x1800u));
    CHECK(!snapFlagsAreMenuEnum(0x7FFu));

    // setInt: the user's pick of Cuantify / another value is stored; own writes, persistence reads and menu swaps are not
    CHECK(classifySnapChange(false, false, 0, 25, false) == SnapChange::Selected);
    CHECK(classifySnapChange(false, false, 0, 5, true) == SnapChange::Deselected);
    CHECK(classifySnapChange(false, false, 0, 25, true) == SnapChange::NoChange);
    CHECK(classifySnapChange(false, false, 0, 0, false) == SnapChange::NoChange);
    CHECK(classifySnapChange(true, false, 0, 25, false) == SnapChange::Ignore);
    CHECK(classifySnapChange(false, true, 0, 25, false) == SnapChange::Ignore);
    CHECK(classifySnapChange(false, false, kSnapFlagMenuEnum, 25, false) == SnapChange::Ignore);
    CHECK(snapChangeHidesGhost(true, 0));
    CHECK(!snapChangeHidesGhost(true, kSnapFlagMenuEnum));
    CHECK(!snapChangeHidesGhost(false, 0));

    // fromString: index 25 comes back only when fromString left 0 and called no setInt
    CHECK(fromStringRestoresCuantify(0, 7, 7));
    CHECK(!fromStringRestoresCuantify(0, 7, 8));
    CHECK(!fromStringRestoresCuantify(5, 7, 7));
    CHECK(reapplyCuantifyAfterRead(true, 0));
    CHECK(!reapplyCuantifyAfterRead(true, 25));
    CHECK(!reapplyCuantifyAfterRead(false, 0));
}

void testInsertScopeRules()
{
    CHECK(insertLengthFromTemplate(true, false, 0.0, true));
    CHECK(insertLengthFromTemplate(true, false, -1.0, true));
    CHECK(!insertLengthFromTemplate(false, false, 0.0, true));   // no insert scope (CC curves, List drags): stock
    CHECK(!insertLengthFromTemplate(true, true, 0.0, true));     // after the drag threshold unlocked: stock drag
    CHECK(!insertLengthFromTemplate(true, false, 12.0, true));   // not the first call
    CHECK(!insertLengthFromTemplate(true, false, 0.0, false));   // no template yet
    CHECK_NEAR(sanitizeStockInsertLength(240.0, false), 240.0, 0.0);
    CHECK_NEAR(sanitizeStockInsertLength(0.0, false), kMinStampNoteTicks, 0.0);
    CHECK_NEAR(sanitizeStockInsertLength(-3.0, true), kMinLinearPartSeconds, 0.0);
    CHECK_NEAR(sanitizeStockInsertLength(std::nan(""), true), kMinLinearPartSeconds, 0.0);
    CHECK_NEAR(sanitizeStockInsertLength(INFINITY, false), kMinStampNoteTicks, 0.0);
    CHECK(insertVelocityFromTemplate(true, true, true, true));
    CHECK(!insertVelocityFromTemplate(false, true, true, true));
    CHECK(!insertVelocityFromTemplate(true, false, true, true));
    CHECK(!insertVelocityFromTemplate(true, true, false, true));
    CHECK(!insertVelocityFromTemplate(true, true, true, false));
    CHECK(chordVelocityOverrides(true) && !chordVelocityOverrides(false));
}

void testStampedExtraPlans()
{
    using Step = ExtraPlan::Step;
    // no note: nothing
    CHECK(planExtraUpdate(false, true, 65, true, true).step == Step::Skip);
    // nothing moved: nothing
    CHECK(planExtraUpdate(true, true, 63, false, false).step == Step::Skip);
    // pitch moved, extra stays in range: pitch follows, no velocity change
    ExtraPlan a = planExtraUpdate(true, true, 65, true, false);
    CHECK(a.step == Step::Update && a.setPitch && !a.setVelocity && a.targetPitch == 65);
    // velocity only
    ExtraPlan b = planExtraUpdate(true, true, 63, false, true);
    CHECK(b.step == Step::Update && !b.setPitch && b.setVelocity);
    // both
    ExtraPlan c = planExtraUpdate(true, true, 59, true, true);
    CHECK(c.step == Step::Update && c.setPitch && c.setVelocity && c.targetPitch == 59);
    // leaves the range: dropped once, then skipped while it stays out
    CHECK(planExtraUpdate(true, true, 137, true, false).step == Step::Drop);
    CHECK(planExtraUpdate(true, true, -1, true, false).step == Step::Drop);
    CHECK(planExtraUpdate(true, false, 138, true, false).step == Step::Skip);
    // comes back: restored with its target pitch (velocity is the restore's own job)
    ExtraPlan d = planExtraUpdate(true, false, 122, true, true);
    CHECK(d.step == Step::Restore && d.targetPitch == 122);
    // out of the part and nothing else moved in pitch: velocity change does not touch it
    CHECK(planExtraUpdate(true, false, 137, false, true).step == Step::Skip);

    // chord audition membership
    CHECK(isChordAuditionMember(true, true, 0.0, 64, 64));
    CHECK(!isChordAuditionMember(true, true, 120.0, 64, 64));   // starts later
    CHECK(!isChordAuditionMember(false, true, 0.0, 64, 64));    // out of the part
    CHECK(!isChordAuditionMember(true, false, 0.0, 64, 64));
    CHECK(!isChordAuditionMember(true, true, 0.0, 64, 60));     // failed drop left it on the anchor pitch
    CHECK(!isChordAuditionMember(true, true, 0.0, 130, 130));   // out of range
    CHECK(extraLengthNeedsUpdate(10.0, 10.000002));
    CHECK(!extraLengthNeedsUpdate(10.0, 10.0000005));
}

void testPitchLockAndToolbar()
{
    CHECK(decidePitchLockToggle(true, false, false) == PitchLockToggle::TurnOff);   // off always works
    CHECK(decidePitchLockToggle(false, false, true) == PitchLockToggle::NotCuantify);
    CHECK(decidePitchLockToggle(false, true, false) == PitchLockToggle::NoAnchorPitch);
    CHECK(decidePitchLockToggle(false, true, true) == PitchLockToggle::TurnOn);

    // a refused toggle over a Key Editor says why, in the UI language; anything else shows nothing
    using V = PitchLockToggle;
    for (bool zh : { false, true }) {
        const char16_t* notCuantify = pitchLockRefusalHint(V::NotCuantify, true, zh);
        const char16_t* noNote      = pitchLockRefusalHint(V::NoAnchorPitch, true, zh);
        CHECK(notCuantify && noNote && std::u16string(notCuantify) != noNote);
        CHECK(notCuantify && std::u16string(notCuantify).find(u"Cuantify") != std::u16string::npos);
        CHECK(!pitchLockRefusalHint(V::TurnOn, true, zh) && !pitchLockRefusalHint(V::TurnOff, true, zh));
        CHECK(!pitchLockRefusalHint(V::NotCuantify, false, zh) && !pitchLockRefusalHint(V::NoAnchorPitch, false, zh));
    }
    CHECK(std::u16string(pitchLockRefusalHint(V::NoAnchorPitch, true, false)) == u"Pitch lock: no template note");
    CHECK(std::u16string(pitchLockRefusalHint(V::NoAnchorPitch, true, true)) == u"音高锁定：没有模板音符");
    CHECK(pitchLockRefusalHint(decidePitchLockToggle(false, false, false), true, false) ==
          pitchLockRefusalHint(V::NotCuantify, true, false));                       // Length Quantize is named first

    // its box: above the pointer, inside the visible area, which it finds from the area repainted first
    const PxRect all{ -1000, -1000, 5000, 5000 };
    CHECK(hintBox(500, 300, 200, 10.0f, all) == (PxRect{ 492, 274, 700, 292 }));
    CHECK(hintBox(500, 300, 200, 10.0f, PxRect{ 0, 0, 600, 900 }) == (PxRect{ 392, 274, 600, 292 }));       // near the right edge
    CHECK(hintBox(500, 300, 200, 10.0f, PxRect{ 498, 0, 900, 900 }) == (PxRect{ 498, 274, 706, 292 }));     // at the left edge
    CHECK(hintBox(500, 300, 200, 10.0f, PxRect{ 0, 290, 900, 900 }) == (PxRect{ 492, 324, 700, 342 }));     // at the top: below it
    CHECK(hintBox(500, 300, 200, 10.0f, PxRect{ 450, 0, 550, 900 }).l == 450);                              // too narrow: its start
    // every place it may take lies in that area, so the clip of its repaint is all it needs to know
    const PxRect area = hintArea(500, 300, 200, 10.0f);
    for (int32_t l = 200; l <= 500; l += 10) {
        for (int32_t t : { 200, 280, 300 }) {
            const PxRect visible{ l, t, l + 300, t + 300 };
            const PxRect seen{ std::max(area.l, visible.l), std::max(area.t, visible.t), std::min(area.r, visible.r), std::min(area.b, visible.b) };
            const PxRect b = hintBox(500, 300, 200, 10.0f, seen);
            CHECK(b == hintBox(500, 300, 200, 10.0f, visible));
            CHECK(b.l >= area.l && b.r <= area.r && b.t >= area.t && b.b <= area.b);
        }
    }

    CHECK(toolbarEditIsLogged(false, 40, 40));   // winner flipped to the toolbar
    CHECK(toolbarEditIsLogged(true, 41, 40));    // value changed
    CHECK(!toolbarEditIsLogged(true, 40, 40));   // same value, toolbar already ahead
}

void testSettingsFromTexts()
{
    Settings prev;
    prev.selected = true;
    SettingTexts none;
    Settings d = settingsFromTexts(prev, none);
    CHECK(d.selected && d.ghost && d.groupTemplate && !d.doubleClickFollows && d.ghostOtherValues);
    CHECK(d.dragThresholdPx == kDefaultDragThreshPx && d.velocitySource == VelocitySource::Latest);
    CHECK(!userSettingsDiffer(d, prev));

    SettingTexts t;
    t.velocitySource = "template"; t.ghost = "false"; t.dragThresholdPx = "99"; t.groupTemplate = "off";
    t.doubleClickFollows = "0"; t.ghostOtherValues = "no";
    Settings s = settingsFromTexts(prev, t);
    CHECK(s.velocitySource == VelocitySource::Template && !s.ghost && s.dragThresholdPx == kMaxDragThreshPx);
    CHECK(!s.groupTemplate && !s.doubleClickFollows && !s.ghostOtherValues && s.selected);
    CHECK(userSettingsDiffer(s, prev));

    // doubleClickFollows is off by default (1.2.1); a stored value wins, an unreadable one gives the default
    SettingTexts dbl;
    for (const char* on : { "true", "1" }) {
        dbl.doubleClickFollows = on;
        Settings kept = settingsFromTexts(prev, dbl);
        CHECK(kept.doubleClickFollows && userSettingsDiffer(kept, prev));
    }
    dbl.doubleClickFollows = "false";
    CHECK(!settingsFromTexts(prev, dbl).doubleClickFollows);
    dbl.doubleClickFollows = "garbage";
    CHECK(!settingsFromTexts(prev, dbl).doubleClickFollows);
    Settings onlySelected = prev;
    onlySelected.selected = false;
    CHECK(!userSettingsDiffer(onlySelected, prev));      // `selected` is the mod's own, not a user setting

    // legacy v1 key
    SettingTexts legacy;
    legacy.copyVelocity = "false";
    CHECK(settingsFromTexts(prev, legacy).velocitySource == VelocitySource::Toolbar);
    legacy.velocitySource = "template";
    CHECK(settingsFromTexts(prev, legacy).velocitySource == VelocitySource::Template);
    CHECK(shouldMigrateLegacyVelocity(false, true));
    CHECK(!shouldMigrateLegacyVelocity(true, true));
    CHECK(!shouldMigrateLegacyVelocity(false, false));
}

void testSelectionEventRules()
{
    SelectionSuppressor sup;
    SelectionIdCache cache;
    const std::vector<uint64_t> ids{ 1, 2, 3 };

    CHECK(classifySelectionEvent(0, false, false, {}, sup, cache) == SelectionEvent::Cleared);
    CHECK(classifySelectionEvent(-1, false, false, {}, sup, cache) == SelectionEvent::Cleared);
    CHECK(classifySelectionEvent(300, false, true, {}, sup, cache) == SelectionEvent::OversizedCap);
    CHECK(classifySelectionEvent(2, false, false, {}, sup, cache) == SelectionEvent::NotUsable);   // CC events only
    CHECK(classifySelectionEvent(3, true, false, ids, sup, cache) == SelectionEvent::Changed);

    cache.set(ids);
    CHECK(classifySelectionEvent(3, true, false, { 3, 1, 2 }, sup, cache) == SelectionEvent::SameMembership);
    CHECK(classifySelectionEvent(2, true, false, { 1, 2 }, sup, cache) == SelectionEvent::Changed);

    // the suppressor wins over the cache and stays armed on a match; a miss disarms it
    sup.arm({ 1, 2, 3 });
    CHECK(classifySelectionEvent(3, true, false, ids, sup, cache) == SelectionEvent::Suppressed);
    CHECK(sup.isActive());
    CHECK(classifySelectionEvent(3, true, false, { 3, 2, 1 }, sup, cache) == SelectionEvent::Suppressed);
    CHECK(classifySelectionEvent(1, true, false, { 9 }, sup, cache) == SelectionEvent::Changed);
    CHECK(!sup.isActive());
    // suppression is not consulted for the empty / oversized / unusable outcomes
    sup.arm({ 1 });
    CHECK(classifySelectionEvent(0, false, false, {}, sup, cache) == SelectionEvent::Cleared);
    CHECK(sup.isActive());

    // finishInteractiveEdit
    CHECK(finishEditFirstStep(true, false) == FinishEditFirst::HintSingle);
    CHECK(finishEditFirstStep(true, true) == FinishEditFirst::FromSelection);
    CHECK(finishEditFirstStep(false, false) == FinishEditFirst::FromSelection);
    CHECK(finishEditWhenSelectionUnusable(true, true) == FinishEditFallback::Oversized);
    CHECK(finishEditWhenSelectionUnusable(false, true) == FinishEditFallback::HintSingle);
    CHECK(finishEditWhenSelectionUnusable(false, false) == FinishEditFallback::Nothing);
}

void testNoteEditRules()
{
    // Info Line: End, Length always; Start only with the trim bit; Velocity is its own kind; the rest never
    EditKind k = classifyInfoLineTag(kInfoTagEnd, 0);
    CHECK(k.length && !k.velocity && k.any());
    CHECK(classifyInfoLineTag(kInfoTagLength, 0).length);
    CHECK(!classifyInfoLineTag(kInfoTagStart, 0).any());                       // Move
    CHECK(classifyInfoLineTag(kInfoTagStart, kInfoCtrlTrimBit).length);
    CHECK(!classifyInfoLineTag(kInfoTagStart, 0xFD).any());                    // every other bit set, trim bit clear
    k = classifyInfoLineTag(kInfoTagVelocity, 0);
    CHECK(!k.length && k.velocity);
    CHECK(!classifyInfoLineTag(0x22867, 0xFF).any());
    CHECK(!classifyInfoLineTag(0, 0xFF).any());
    // List Editor
    CHECK(classifyListTag(kListTagEnd).length && classifyListTag(kListTagLength).length);
    CHECK(classifyListTag(kListTagValue2Velocity).velocity && !classifyListTag(kListTagValue2Velocity).length);
    CHECK(!classifyListTag(0x7B).any() && !classifyListTag(0x85).any());
    CHECK(kInfoTagStart == 0x22868 && kInfoTagEnd == 0x22869 && kInfoTagLength == 0x2286A && kInfoTagVelocity == 0x22871);
    CHECK(kListTagEnd == 0x7C && kListTagLength == 0x7D && kListTagValue2Velocity == 0x84);
    CHECK(controllerModeIsVelocity(0) && !controllerModeIsVelocity(7) && !controllerModeIsVelocity(1));
    CHECK(curveToolModeIsPaint(1) && !curveToolModeIsPaint(0) && !curveToolModeIsPaint(2));

    // passive command recorders
    CHECK(lengthCommandTracked(4u, true, true, true, true));
    CHECK(lengthCommandTracked(0xFFu, true, true, true, true));
    CHECK(!lengthCommandTracked(0u, true, true, true, true));                  // length bit clear
    CHECK(!lengthCommandTracked(3u, true, true, true, true));
    CHECK(!lengthCommandTracked(4u, false, true, true, true));
    CHECK(!lengthCommandTracked(4u, true, false, true, true));
    CHECK(!lengthCommandTracked(4u, true, true, false, true));                 // part is not an MMidiPart
    CHECK(!lengthCommandTracked(4u, true, true, true, false));                 // event is not a note
    CHECK(verticalCommandTracked(true, true, true, true));
    CHECK(!verticalCommandTracked(false, true, true, true));
    CHECK(!verticalCommandTracked(true, true, false, true));
    CHECK(lengthChangedByCommand(1.0, 2.0, 1.0, 2.5));
    CHECK(lengthChangedByCommand(1.0, 2.0, 0.5, 2.0));
    CHECK(!lengthChangedByCommand(1.0, 2.0, 1.0 + 1e-10, 2.0 - 1e-10));

    // before / after measures
    std::vector<NoteMeasure> a{ { 1, 0.0, 10.0, 40 }, { 2, 5.0, 10.0, 50 } };
    std::vector<NoteMeasure> b = a;
    CHECK(!noteMeasuresChanged(a, b, true, true));
    b[1].lenPart = 11.0;
    CHECK(noteMeasuresChanged(a, b, true, false));
    CHECK(!noteMeasuresChanged(a, b, false, true));                            // length change ignored for a velocity edit
    b = a; b[0].startPart = 0.5;
    CHECK(noteMeasuresChanged(a, b, true, false));                             // a left-edge resize moves the start
    b = a; b[0].velocity = 41;
    CHECK(noteMeasuresChanged(a, b, false, true));
    CHECK(!noteMeasuresChanged(a, b, true, false));
    b = a; b[0].id = 9;
    CHECK(noteMeasuresChanged(a, b, false, false));                            // membership always counts
    b = a; b.pop_back();
    CHECK(noteMeasuresChanged(a, b, false, false));
    b = a; b[0].lenPart += 1e-10;
    CHECK(!noteMeasuresChanged(a, b, true, true));

    // edit scope
    int n1 = 0, n2 = 0, v = 0, c = 0;
    EditScope off = EditScope::begin(nullptr, true, true);
    CHECK(!off.active && !off.tracksLength() && !off.tracksVelocity());
    EditScope sc = EditScope::begin(&v, true, false);
    CHECK(sc.active && sc.tracksLength() && !sc.tracksVelocity() && !sc.anyModified && sc.viewer == &v);
    sc.recordNote(&n1);
    CHECK(sc.anyModified && sc.lastNote == &n1 && sc.lastNoteCtx == nullptr);
    sc.recordNote(&n2, &c);
    CHECK(sc.lastNote == &n2 && sc.lastNoteCtx == &c);
    sc.recordNote(&n1);                                                        // a command record keeps the earlier context
    CHECK(sc.lastNote == &n1 && sc.lastNoteCtx == &c);
}

void testDirectSizeGesture()
{
    int m = 0, other = 0, note = 0;
    DirectSizeGesture g;
    CHECK(!g.owns(&m));
    g.begin(&m);
    CHECK(g.owns(&m) && !g.owns(&other) && !g.hasBefore && !g.sawRealCmdChange);
    g.before.push_back(NoteMeasure{ 1, 0.0, 1.0, 40 });
    g.hasBefore = true;
    g.sawEdit(false, &note);
    CHECK(!g.sawRealCmdChange && g.lastNote == nullptr);
    g.sawEdit(true, &note);
    CHECK(g.sawRealCmdChange && g.lastNote == &note);
    g.begin(&other);                                                           // a new gesture forgets everything
    CHECK(g.owns(&other) && !g.hasBefore && g.before.empty() && !g.sawRealCmdChange && g.lastNote == nullptr);
    g.clear();
    CHECK(!g.owns(&other));

    CHECK(directSizeIsCommitting(true, 0));
    CHECK(!directSizeIsCommitting(true, 1));
    CHECK(!directSizeIsCommitting(false, 0));
    CHECK(decideDirectSizeCommit(true, true, true, true, false) == DirectSizeCommit::CompareSnapshots);
    CHECK(decideDirectSizeCommit(true, true, true, true, true) == DirectSizeCommit::CompareSnapshots);
    CHECK(decideDirectSizeCommit(true, true, true, false, true) == DirectSizeCommit::HintNote);
    CHECK(decideDirectSizeCommit(true, true, true, false, false) == DirectSizeCommit::None);
    CHECK(decideDirectSizeCommit(false, true, true, true, true) == DirectSizeCommit::None);   // Cubase failed
    CHECK(decideDirectSizeCommit(true, false, true, true, true) == DirectSizeCommit::None);   // cancelled
    CHECK(decideDirectSizeCommit(true, true, false, true, true) == DirectSizeCommit::None);   // another gesture's manipulator
}

void testUndoScope()
{
    UndoScope u;
    CHECK(!u.active() && u.depth() == 0);
    CHECK(u.enter());                                                          // outermost
    CHECK(u.active() && u.depth() == 1);
    u.recordViewerSelection(100, { 1, 2 });
    u.recordViewerSelection(200, { 3 });
    u.recordViewerSelection(100, { 1, 2, 4 });                                 // later snapshot of the same viewer replaces
    CHECK(u.snapshotCount() == 2);
    CHECK(!u.enter());                                                         // nested
    CHECK(u.depth() == 2);
    CHECK(u.leave().empty());                                                  // nested end arms nothing
    CHECK(u.active() && u.snapshotCount() == 2);
    auto sets = u.leave();                                                     // outermost end
    CHECK(!u.active() && u.snapshotCount() == 0);
    CHECK(sets.size() == 2);
    CHECK(sets.size() == 2 && sets[0] == std::vector<uint64_t>({ 1, 2, 4 }) && sets[1] == std::vector<uint64_t>({ 3 }));

    // empty snapshots are not armed; the next step starts clean
    CHECK(u.enter());
    u.recordViewerSelection(1, {});
    u.recordViewerSelection(2, { 7 });
    auto s2 = u.leave();
    CHECK(s2.size() == 1 && s2[0] == std::vector<uint64_t>({ 7 }));
    CHECK(u.enter());
    CHECK(u.snapshotCount() == 0);
    CHECK(u.leave().empty());
    CHECK(u.leave().empty() && !u.active());                                   // a stray leave never goes negative
    CHECK(u.enter() && u.depth() == 1);

    // feeding the sets into the suppressor: both viewers' sets stay armed
    SelectionSuppressor sup;
    sup.arm({ 99 });
    sup.clear();
    for (const auto& ids : sets) sup.armAdditional(ids);
    CHECK(sup.setCount() == 2);
    CHECK(sup.matchesAndMaintain({ 4, 1, 2 }) && sup.matchesAndMaintain({ 3 }));
}

void testHoverRules()
{
    using Kind = HoverVerdict::Kind;
    HoverVerdict v = hoverEarlyGate(true, true, true, false, false);
    CHECK(v.kind == Kind::Proceed && v.reason == nullptr);
    v = hoverEarlyGate(false, true, true, false, false);
    CHECK(v.kind == Kind::Hide && std::string(v.reason) == "setting off");
    v = hoverEarlyGate(true, false, false, false, false);
    CHECK(v.kind == Kind::Hide && std::string(v.reason) == "Length Quantize is not Cuantify");
    CHECK(hoverEarlyGate(true, true, false, false, false).kind == Kind::Proceed);   // stock ghost for other values
    CHECK(hoverEarlyGate(true, true, true, true, false).kind == Kind::Ignore);
    CHECK(hoverEarlyGate(true, true, true, true, true).kind == Kind::Ignore);       // inside onMouseDown wins over the button
    v = hoverEarlyGate(true, true, true, false, true);
    CHECK(v.kind == Kind::Hide && std::string(v.reason) == "mouse button down");
    CHECK(hoverEarlyGate(false, false, false, true, true).kind == Kind::Hide);      // setting off is tested first
    // log reasons the baseline reads
    CHECK(std::string(kHoverNoteExpression) == "Note Expression layer active");
    CHECK(std::string(kHoverToolNoInsert) == "a click would not insert (tool / Alt)");
    CHECK(std::string(kHoverOverNote) == "pointer is over a note");
    CHECK(std::string(kHoverBeforeStart) == "before project start");

    CHECK(hoverTimeUsable(0.5) && hoverTimeUsable(0.0) && !hoverTimeUsable(-0.001) && !hoverTimeUsable(-1.0) && !hoverTimeUsable(std::nan("")));
    CHECK(hoverStillFresh(true, true, 10, 20, 10, 20));
    CHECK(!hoverStillFresh(true, true, 11, 20, 10, 20));
    CHECK(!hoverStillFresh(true, true, 10, 21, 10, 20));
    CHECK(!hoverStillFresh(false, true, 10, 20, 10, 20));
    CHECK(!hoverStillFresh(true, false, 10, 20, 10, 20));

    const int16_t alt[2]   = { 0, 0x38 };
    const int16_t ctrl[2]  = { 0, 0x37 };
    const int16_t altMod[2] = { 1, 0x38 };
    const int16_t altHi[2] = { 0, 0x0138 };                                     // only the low byte is the key code
    CHECK(isAltKeyEvent(alt) && !isAltKeyEvent(ctrl) && !isAltKeyEvent(altMod) && !isAltKeyEvent(nullptr));
    CHECK(isAltKeyEvent(altHi));

    // ghost key: identical inputs equal; each input matters
    GhostKey k0 = makeGhostKey(1920.0, 64, kNoAnchorPitch, true, 5, 25, true, 40, 0x1000, 0.0, {});
    CHECK(k0 == makeGhostKey(1920.0, 64, kNoAnchorPitch, true, 5, 25, true, 40, 0x1000, 0.0, {}));
    CHECK(k0.pitch == 64 && !k0.pitchLock && k0.tplSeq == 5 && k0.velBits == (0x10000 | 40));
    CHECK(!(k0 == makeGhostKey(1920.5, 64, kNoAnchorPitch, true, 5, 25, true, 40, 0x1000, 0.0, {})));
    CHECK(!(k0 == makeGhostKey(1920.0, 65, kNoAnchorPitch, true, 5, 25, true, 40, 0x1000, 0.0, {})));
    CHECK(!(k0 == makeGhostKey(1920.0, 64, kNoAnchorPitch, true, 6, 25, true, 40, 0x1000, 0.0, {})));
    CHECK(!(k0 == makeGhostKey(1920.0, 64, kNoAnchorPitch, true, 5, 5, true, 40, 0x1000, 0.0, {})));
    CHECK(!(k0 == makeGhostKey(1920.0, 64, kNoAnchorPitch, true, 5, 25, false, 40, 0x1000, 0.0, {})));
    CHECK(!(k0 == makeGhostKey(1920.0, 64, kNoAnchorPitch, true, 5, 25, true, 41, 0x1000, 0.0, {})));
    CHECK(!(k0 == makeGhostKey(1920.0, 64, kNoAnchorPitch, true, 5, 25, true, 40, 0x2000, 0.0, {})));
    CHECK(!(k0 == makeGhostKey(1920.0, 64, kNoAnchorPitch, true, 5, 25, true, 40, 0x1000, 120.0, {})));
    // a stock ghost (other Length Quantize value) ignores the template version; the pitch lock pins the key pitch
    CHECK(makeGhostKey(1.0, 60, kNoAnchorPitch, false, 9, 5, false, 40, 1, 30.0, {}).tplSeq == 0);
    GhostKey lk = makeGhostKey(1.0, 60, 72, true, 9, 25, false, 40, 1, 0.0, {});
    CHECK(lk.pitch == 72 && lk.pitchLock);
    CHECK(makeGhostKey(1.0, 60, kNoAnchorPitch, true, 1, 25, false, 500, 1, 0.0, {}).velBits == 127);   // clamped like the toolbar value

    // paint frame and geometry check
    PxRect wide = ghostBorderFrame(PxRect{ 10, 5, 20, 15 });
    CHECK(wide == (PxRect{ 10, 5, 20, 15 }));
    PxRect thin = ghostBorderFrame(PxRect{ 10, 5, 12, 15 });
    CHECK(thin == (PxRect{ 5, 5, 17, 15 }));
    CHECK(ghostBorderFrame(PxRect{ 10, 5, 13, 15 }) == (PxRect{ 10, 5, 13, 15 }));          // 3 px is not thin
    const int32_t same[4] = { 1, 2, 3, 4 };
    const int32_t diff[4] = { 1, 2, 3, 5 };
    CHECK(ghostGeometryMatches(PxRect{ 1, 2, 3, 4 }, same) && !ghostGeometryMatches(PxRect{ 1, 2, 3, 4 }, diff));
}

void testNoteNames()
{
    // shown like on a real note: wider than 4 px, row higher than the font
    CHECK(noteNameShown(PxRect{ 10, 0, 40, 11 }, 10.0f));
    CHECK(!noteNameShown(PxRect{ 10, 0, 40, 10 }, 10.0f));                      // row as high as the font: no name
    CHECK(noteNameShown(PxRect{ 10, 0, 15, 12 }, 10.0f) && !noteNameShown(PxRect{ 10, 0, 14, 12 }, 10.0f));
    CHECK(!noteNameShown(PxRect{ 10, 0, 40, 30 }, 0.0f));                       // no font
    CHECK(noteNameRect(PxRect{ 10, 5, 40, 17 }) == (PxRect{ 14, 5, 40, 17 }));
    PxRect clip;
    CHECK(noteNameClip(PxRect{ 10, 5, 40, 17 }, PxRect{ 0, 0, 1000, 1000 }, clip) && clip == (PxRect{ 11, 6, 39, 16 }));
    CHECK(noteNameClip(PxRect{ 10, 5, 40, 17 }, PxRect{ 20, 0, 30, 10 }, clip) && clip == (PxRect{ 20, 6, 30, 10 }));
    CHECK(!noteNameClip(PxRect{ 10, 5, 40, 17 }, PxRect{ 39, 0, 90, 90 }, clip));
    const uint16_t white[3] = { 0xFFFF, 0xFFFF, 0xFFFF }, black[3] = { 0, 0, 0 };
    const uint16_t red[3] = { 0xFFFF, 0, 0 }, green[3] = { 0, 0xFFFF, 0 };
    CHECK(blackTextOn(white) && !blackTextOn(black) && !blackTextOn(red) && blackTextOn(green));
}

void testLockMark()
{
    auto inside = [](const PxRect& in, const PxRect& out) { return in.l > out.l && in.t > out.t && in.r < out.r && in.b < out.b; };
    // the padlock keeps to its square at every row height, which stays between 11 and 17 px, and never on the note
    for (int32_t rowH = 1; rowH <= 40; ++rowH) {
        const PxRect note{ 200, 100, 260, 100 + rowH };
        for (int spot = 0; spot < kLockSpots; ++spot) {
            const LockMark m = lockMark(lockChip(note, spot));
            const int32_t s = m.chip.r - m.chip.l;
            CHECK(s == m.chip.b - m.chip.t && s >= kLockChipMinPx && s <= kLockChipMaxPx && (s & 1) == 1);
            CHECK(!rectsIntersect(m.chip, note, kLockChipGapPx - 1));
            CHECK(inside(m.body, m.chip) && inside(m.bow[0], m.chip) && inside(m.bow[1], m.chip) && inside(m.bow[2], m.chip));
            CHECK(m.bow[0].b == m.body.t && m.bow[1].b == m.body.t && m.bow[0].r < m.bow[1].l);   // an open bow on the body
            CHECK(m.bow[0].l - m.body.l == m.body.r - m.bow[1].r);             // symmetric
        }
        const PxRect left = lockChip(note, 0);
        CHECK(left.r == note.l - kLockChipGapPx && std::abs((left.t + left.b) - (note.t + note.b)) <= 1);   // centred on the row
    }
    const PxRect note{ 200, 100, 260, 112 };                                   // the usual row height
    const LockMark m = lockMark(lockChip(note, 0));
    CHECK(m.chip == (PxRect{ 186, 100, 197, 111 }) && m.body == (PxRect{ 188, 105, 195, 109 }));
    CHECK(m.bow[2] == (PxRect{ 189, 102, 194, 103 }));
    CHECK(lockChip(note, 1) == (PxRect{ 203, 115, 214, 126 }) && lockChip(note, 2) == (PxRect{ 203, 86, 214, 97 }));
    CHECK(lockChip(note, 3) == (PxRect{ 263, 100, 274, 111 }));

    // left when it is visible there, whole; else below, above, right of the note
    CHECK(lockSpot({ note }, PxRect{ 0, 0, 900, 900 }) == 0 && lockSpot({ note }, PxRect{ 186, 0, 900, 900 }) == 0);
    CHECK(lockSpot({ note }, PxRect{ 187, 0, 900, 900 }) == 1 && lockSpot({ note }, PxRect{ 200, 0, 900, 900 }) == 1);
    CHECK(lockSpot({ note }, PxRect{ 200, 0, 900, 120 }) == 2);                // the last visible row
    CHECK(lockSpot({ note }, PxRect{ 200, 98, 900, 114 }) == 3);               // a view one row high
    CHECK(lockSpot({ note }, PxRect{ 200, 98, 262, 114 }) == -1 && lockSpot({}, PxRect{ 0, 0, 900, 900 }) == -1);
    // the other ghost notes keep their names: a chord above does not matter, a note below pushes the mark above
    const PxRect up{ 200, 88, 260, 100 }, down{ 206, 112, 260, 124 };
    CHECK(lockSpot({ note, up }, PxRect{ 0, 0, 900, 900 }) == 0 && lockSpot({ note, up }, PxRect{ 200, 0, 900, 900 }) == 1);
    CHECK(lockSpot({ note, down }, PxRect{ 200, 0, 900, 900 }) == 2 && lockSpot({ note, up, down }, PxRect{ 200, 0, 900, 900 }) == 3);
}

// A group of notes at `ids`, one row of `pitches`, each `len` long, from `start`.
TemplateState framedGroup(std::vector<uint64_t> ids, std::vector<int32_t> pitches, double len = 480.0, double start = 0.0)
{
    std::vector<RawNote> notes;
    for (size_t i = 0; i < pitches.size(); ++i) notes.push_back(RawNote{ start, len, pitches[i], 100, ids[i] });
    TemplateState tpl;
    GroupSnapshot snap;
    captureSelection(tpl, snap, notes, true);
    return tpl;
}

// The anchor pitch of what the key brings back, -1 = nothing to switch to.
int32_t recall(GroupHistory& h)
{
    TemplateState out;
    return h.previous(out) ? out.anchorPitch : -1;
}

void frame(GroupHistory& h, std::vector<uint64_t> ids, std::vector<int32_t> pitches, double len = 480.0)
{
    h.press(false);
    h.framed(framedGroup(ids, pitches, len), ids, false);
}

void testGroupHistoryOrder()
{
    GroupHistory h;
    CHECK(recall(h) == -1);                                             // no group yet
    frame(h, { 1, 2 }, { 60, 64 });
    CHECK(recall(h) == -1 && h.size() == 1);                            // only one, and it is current
    h.touched(false);
    CHECK(recall(h) == 60 && h.position() == 1);                        // after a note it comes back
    frame(h, { 3, 4 }, { 62, 65 });
    frame(h, { 5, 6 }, { 67, 72 });
    CHECK(h.size() == 3);
    CHECK(recall(h) == 62 && recall(h) == 60 && recall(h) == 67 && recall(h) == 62); // older, oldest, round to the newest

    // a note in between: the group that was current before it, then on
    frame(h, { 5, 6 }, { 67, 72 });                                     // framed again: newest
    h.press(false);
    h.touched(false);
    CHECK(recall(h) == 67 && recall(h) == 62 && recall(h) == 60 && recall(h) == 67 && recall(h) == 62);
    h.touched(false);
    CHECK(recall(h) == 62);                                             // not the one after it

    // a brought back group has no tie to its notes
    TemplateState out;
    CHECK(h.previous(out) && out.anchorId == 0 && out.anchorSetSize == 2 && out.isGroup());

    h.clear();                                                          // project change
    CHECK(recall(h) == -1 && h.size() == 0 && h.position() == 0);
}

void testGroupHistorySameGroupAndCap()
{
    GroupHistory h;
    frame(h, { 1, 2 }, { 60, 64 });
    frame(h, { 3, 4 }, { 62, 65 });
    frame(h, { 7, 8 }, { 72, 76 });                                     // the first one an octave up: the same group
    CHECK(recall(h) == 62);
    CHECK(h.size() == 2);
    CHECK(recall(h) == 72);
    frame(h, { 3, 4 }, { 62, 65 }, 240.0);                              // another length: another group
    CHECK(recall(h) == 72 && h.size() == 3);

    TemplateState a = framedGroup({ 1, 2 }, { 60, 64 }), b = framedGroup({ 5, 6 }, { 50, 54 }, 480.2, 960.0);
    CHECK(sameGroup(a, b));
    b.items[1].velocity = 90;
    CHECK(!sameGroup(a, b));

    h.clear();
    for (uint64_t i = 0; i < 10; ++i) frame(h, { 10 + 2 * i, 11 + 2 * i }, { 40 + static_cast<int32_t>(i), 50 + 2 * static_cast<int32_t>(i) });
    CHECK(recall(h) == 48 && h.size() == kMaxRecentGroups);
    for (int i = 0; i < 6; ++i) recall(h);
    CHECK(recall(h) == 49);                                             // 8 kept: the two oldest are gone
}

void testGroupHistoryBuildingSelection()
{
    GroupHistory h;
    frame(h, { 1, 2 }, { 40, 45 });
    // Shift+click note by note: one entry, the final set
    h.press(false);
    h.framed(framedGroup({ 10 }, { 60 }), { 10 }, false);
    h.press(true);
    h.framed(framedGroup({ 10, 11 }, { 60, 64 }), { 11, 10 }, false);
    h.press(true);
    h.framed(framedGroup({ 10, 11, 12 }, { 60, 64, 67 }), { 10, 11, 12 }, false);
    h.press(true);
    h.framed(framedGroup({ 10, 11, 12, 13 }, { 60, 64, 67, 71 }), { 10, 11, 12, 13 }, false);
    CHECK(recall(h) == 40 && h.size() == 2);
    CHECK(recall(h) == 60);

    // a step in between that looks like an older group does not swallow it
    h.clear();
    frame(h, { 1, 2 }, { 60, 64 });
    frame(h, { 10, 11 }, { 48, 52 });                                   // the same shape as the older one, on the way to a triad
    h.press(true);
    h.framed(framedGroup({ 10, 11, 12 }, { 48, 52, 55 }), { 10, 11, 12 }, false);
    CHECK(recall(h) == 60 && h.size() == 2);

    // a rubber band: whatever it passes through while the button is down is one framing
    h.clear();
    h.press(false);
    h.framed(framedGroup({ 1, 2 }, { 60, 64 }), { 1, 2 }, true);
    h.framed(framedGroup({ 3 }, { 70 }), { 3 }, true);
    h.deselected(true);
    h.framed(framedGroup({ 4, 5 }, { 65, 69 }), { 4, 5 }, true);
    CHECK(h.size() == 1);

    // deselect, a plain press or an unrelated set complete a group
    h.deselected(false);
    h.framed(framedGroup({ 4, 5, 6 }, { 65, 69, 72 }), { 4, 5, 6 }, false);
    CHECK(h.size() == 2);
    h.framed(framedGroup({ 8, 9 }, { 50, 51 }), { 8, 9 }, false);
    CHECK(h.size() == 3);
    h.press(false);
    h.framed(framedGroup({ 8, 9, 10 }, { 50, 51, 52 }), { 8, 9, 10 }, false);
    CHECK(h.size() == 4);
}

void testGroupHistoryEditsAndStamps()
{
    GroupHistory h;
    frame(h, { 1, 2 }, { 60, 64 });
    frame(h, { 3, 4 }, { 62, 65 });
    // an edit of the current group updates it, one entry per group, not per edit
    h.edited(framedGroup({ 3, 4 }, { 62, 65 }, 240.0), { 4, 3 }, false);
    h.edited(framedGroup({ 3, 4 }, { 62, 65 }, 120.0), { 3, 4 }, false);
    CHECK(h.size() == 2 && recall(h) == 60);
    TemplateState out;
    CHECK(h.previous(out) && out.anchorPitch == 62 && out.anchorLengthTicks == 120.0); // the edited version

    // an edit of an older group's notes keeps its place
    h.edited(framedGroup({ 1, 2 }, { 60, 64 }, 960.0), { 1, 2 }, false);
    CHECK(h.position() == 2 && recall(h) == 62);
    // a single note edit only touches
    h.edited(framedGroup({ 9 }, { 30 }), { 9 }, false);
    CHECK(h.size() == 2 && recall(h) == 62);

    // a pitch-only edit of exactly its notes moves the anchor
    h.anchorMoved({ 1, 2 }, 30);
    h.anchorMoved({ 4, 3 }, 70);
    CHECK(recall(h) == 60 && recall(h) == 70);

    // stamped: the entry follows the copies when they are the group itself
    h.stamped(framedGroup({ 20, 21 }, { 80, 83 }, 120.0, 1920.0), { 20, 21 });
    CHECK(h.size() == 2);
    h.edited(framedGroup({ 20, 21 }, { 80, 83 }, 60.0), { 20, 21 }, false);
    CHECK(h.size() == 2 && h.position() == 1);
    // another chord (moved inside the scale): the group stays, an edit of the copies is a group of its own
    h.stamped(framedGroup({ 30, 31 }, { 62, 66 }, 60.0), { 30, 31 });
    CHECK(h.size() == 2);
    h.edited(framedGroup({ 30, 31 }, { 62, 66 }, 30.0), { 30, 31 }, false);
    CHECK(h.size() == 3 && h.position() == 1);
}

// After a recall the editor's selection is not the template: a click on it has to count.
void testGroupRecalledAndPress()
{
    GroupHistory h;
    frame(h, { 1, 2 }, { 60, 64 });
    CHECK(!h.recalled() && recall(h) == -1 && !h.recalled());           // nothing switched
    frame(h, { 3, 4 }, { 62, 65 });
    CHECK(recall(h) == 60 && h.recalled());
    CHECK(recall(h) == 62 && h.recalled());
    // a stamp leaves it so (an undo may give the old selection back), so do a press and a pitch-only edit
    h.press(false);
    h.stamped(framedGroup({ 20, 21 }, { 70, 73 }), { 20, 21 });
    h.anchorMoved({ 20, 21 }, 71);
    CHECK(h.recalled());
    // any capture ends it
    h.framed(framedGroup({ 9 }, { 30 }), { 9 }, false);
    CHECK(!h.recalled());
    CHECK(recall(h) == 71 && h.recalled());          // the stamped copy's row
    h.framed(framedGroup({ 3, 4 }, { 62, 65 }), { 3, 4 }, false);       // the still selected group, touched again
    CHECK(!h.recalled() && h.position() == 1 && recall(h) == 60);
    h.edited(framedGroup({ 3, 4 }, { 62, 65 }, 240.0), { 3, 4 }, false);
    CHECK(!h.recalled());
    recall(h);
    h.touched(false);
    CHECK(!h.recalled());
    recall(h);
    h.deselected(false);
    CHECK(!h.recalled());
    recall(h);
    h.clear();
    CHECK(!h.recalled());

    // a plain left press with the selection or the draw tool; not erase, mute, split ..., not with Shift / Ctrl / Alt
    CHECK(pressTouchesSelection(true, true, false, true, false) && pressTouchesSelection(true, true, false, false, true));
    CHECK(!pressTouchesSelection(false, true, false, true, false));     // no recall: Cubase reports what changes
    CHECK(!pressTouchesSelection(true, false, false, true, false));     // the right button
    CHECK(!pressTouchesSelection(true, true, true, true, false));       // a modifier
    CHECK(!pressTouchesSelection(true, true, false, false, false));     // another tool
}

void testGroupRecallHint()
{
    for (bool zh : { false, true }) {
        const char16_t* notCuantify = groupRecallHint(GroupRecall::NotCuantify, true, zh);
        const char16_t* nothing     = groupRecallHint(GroupRecall::NothingToSwitchTo, true, zh);
        CHECK(notCuantify && nothing && std::u16string(notCuantify) != nothing);
        CHECK(notCuantify && std::u16string(notCuantify).find(u"Cuantify") != std::u16string::npos);
        CHECK(!groupRecallHint(GroupRecall::Done, true, zh));
        CHECK(!groupRecallHint(GroupRecall::NotCuantify, false, zh) && !groupRecallHint(GroupRecall::NothingToSwitchTo, false, zh));
    }
}

PitchRows rowsOf(std::initializer_list<int32_t> l)
{
    PitchRows r;
    for (int32_t p : l) r.add(p);
    return r;
}

void testPitchRows()
{
    PitchRows r;
    CHECK(r.empty() && r.count() == 0);
    r.add(0); r.add(63); r.add(64); r.add(127); r.add(-1); r.add(128);
    CHECK(r.count() == 4);
    CHECK(r.has(0) && r.has(63) && r.has(64) && r.has(127));
    CHECK(!r.has(-1) && !r.has(128) && !r.has(1) && !r.has(65));
    CHECK(rowsBetween(62, 60) == rowsOf({ 60, 61, 62 }));
    CHECK(rowsBetween(60, 60) == rowsOf({ 60 }));
    CHECK(rowsBetween(-5, 1) == rowsOf({ 0, 1 }));
    CHECK(rowsBetween(126, 400) == rowsOf({ 126, 127 }));
    CHECK(rowsBetween(0, 127) == allRows() && allRows().count() == 128);
    CHECK((rowsBetween(60, 64) & rowsOf({ 60, 63, 70 })) == rowsOf({ 60, 63 }));
    CHECK((rowsBetween(60, 66) - rowsOf({ 61, 66, 70 })) == rowsOf({ 60, 62, 63, 64, 65 }) && (allRows() - allRows()).empty());
    PitchLimit all, some;
    some.on = true;
    some.rows = rowsOf({ 60 });
    CHECK(all.takes(5) && some.takes(60) && !some.takes(61) && !some.takes(200));
    all.rows = rowsOf({ 7 });
    CHECK(all == PitchLimit{} && !(all == some));
}

void testRangeDrag()
{
    RangeRows r;
    CHECK(!r.limit().on && !r.dragging());
    CHECK(!r.dragTo(60, allRows()));                                   // nothing pressed
    r.begin(RangePress::Fresh, 62);
    CHECK(r.dragging() && r.limit().on && r.limit().rows == rowsOf({ 62 }));
    CHECK(!r.dragTo(62, allRows()));                                   // same row: no change
    CHECK(r.dragTo(64, allRows()) && r.limit().rows == rowsBetween(62, 64));
    CHECK(!r.dragTo(64, allRows()));
    CHECK(r.dragTo(61, allRows()) && r.limit().rows == rowsBetween(61, 62)); // back over the pressed row
    CHECK(r.dragTo(500, allRows()) && r.limit().rows == rowsBetween(62, 127));
    CHECK(r.dragTo(60, rowsOf({ 60, 62, 64 })) && r.limit().rows == rowsOf({ 60, 62 })); // folded: the hidden 61 stays out
    r.end();
    CHECK(!r.dragTo(70, allRows()) && r.limit().rows == rowsOf({ 60, 62 }));

    r.begin(RangePress::Add, 70);                                      // Shift+click
    CHECK(r.limit().rows == rowsOf({ 60, 62, 70 }));
    CHECK(r.dragTo(71, allRows()) && r.limit().rows == rowsOf({ 60, 62, 70, 71 }));
    CHECK(r.dragTo(70, allRows()) && r.limit().rows == rowsOf({ 60, 62, 70 })); // the drag gives back only its own rows
    r.end();
    r.begin(RangePress::Edge, 90);
    CHECK(r.dragging() && !r.dragTo(20, allRows()) && r.limit().rows == rowsOf({ 60, 62, 70 }));
    r.end();
    r.begin(RangePress::Fresh, 10);                                    // a new drag starts over
    CHECK(r.limit().rows == rowsOf({ 10 }));
    r.end();

    RangeRows every;                                                   // a range with every pitch: Shift adds nothing
    every.begin(RangePress::Add, 60);
    CHECK(!every.limit().on && !every.dragTo(64, allRows()) && !every.limit().on);
}

// "Only the pitches in the box": Shift adds or takes out.
void testRangeShiftBox()
{
    PitchLimit l;
    l.on   = true;
    l.rows = rowsOf({ 60, 62, 64 });
    CHECK(shiftPress(true, l, { 61, true }) == RangePress::Add);     // inside the span, a row that is not in
    CHECK(shiftPress(true, l, { 62, true }) == RangePress::Take);    // inside, a row that is in
    CHECK(shiftPress(true, l, { 62, false }) == RangePress::Add);    // outside: the row does not matter
    CHECK(shiftPress(true, l, { 61, false }) == RangePress::Add);
    CHECK(shiftPress(true, PitchLimit{}, { 5, true }) == RangePress::Take);  // a range with every pitch has every row
    CHECK(shiftPress(true, PitchLimit{}, { 5, false }) == RangePress::Add);

    const SpanColumns columns{ 100, 200 };                                  // the column of the end is inside as well
    CHECK(columns.holds(100) && columns.holds(150) && columns.holds(200) && !columns.holds(99) && !columns.holds(201));

    const RangeSpan old{ 4.0, 8.0, kSpanSet };
    const auto in  = [](double t) { return PointerTime{ t, false }; };
    const auto out = [](double t) { return PointerTime{ t, true }; };
    CHECK(spanTo(old, in(5.0)) == old);
    CHECK(spanTo(old, in(9.0)) == old && spanTo(old, in(3.0)) == old);      // inside, but snapped to a grid line outside
    CHECK(spanTo(old, out(7.0)) == old);                                    // outside, snapped inwards: never inwards
    CHECK(spanTo(old, out(12.0)) == (RangeSpan{ 4.0, 12.0, kSpanSet }));    // dragged past the end
    CHECK(spanTo(old, out(1.0)) == (RangeSpan{ 1.0, 8.0, kSpanSet }));      // and before the start

    RangeRows r;
    r.set(l);
    r.begin(RangePress::Take, 62);
    CHECK(r.dragging() && r.limit().on && r.limit().rows == rowsOf({ 60, 64 }));
    CHECK(r.dragTo(64, allRows()) && r.limit().rows == rowsOf({ 60 }));
    CHECK(r.dragTo(63, allRows()) && r.limit().rows == rowsOf({ 60, 64 }));      // back again: the row is back
    CHECK(r.dragTo(60, allRows()) && r.limit().rows == rowsOf({ 64 }));          // to the other side of the pressed row
    CHECK(r.dragTo(61, allRows()) && r.limit().rows == rowsOf({ 60, 64 }));      // a row that is not in stays out
    CHECK(!r.settle(true, allRows()) && r.limit().rows == rowsOf({ 60, 64 }));
    r.end();

    r.begin(RangePress::Take, 60);                                          // every row out: no range, also none to go on with
    CHECK(r.dragTo(64, allRows()) && r.limit().on && r.limit().rows.empty());
    CHECK(r.settle(true, allRows()) && !r.limit().on && !r.dragTo(60, allRows()) && !r.settle(true, allRows()));
    r.end();

    r.set(l);                                                               // the end dragged onto the start: no range either
    r.begin(RangePress::Add, 70);
    CHECK(r.dragTo(71, allRows()) && r.settle(true, allRows(), true) && !r.limit().on);
    r.end();
    r.begin(RangePress::Fresh, 66);                                         // so the next press has its own rows only
    CHECK(!r.settle(true, allRows()) && r.limit().rows == rowsOf({ 66 }));
    r.end();

    r.set(l);                                                               // folded: hidden rows neither go nor count as left
    r.begin(RangePress::Take, 60);
    CHECK(!r.dragTo(63, rowsOf({ 60, 64 })) && r.limit().rows == rowsOf({ 62, 64 }));
    CHECK(r.dragTo(64, rowsOf({ 60, 64 })) && r.limit().rows == rowsOf({ 62 }));
    CHECK(r.settle(true, rowsOf({ 60, 64 })) && !r.limit().on);
    r.end();

    RangeRows every;                                                        // a range with every pitch
    every.begin(RangePress::Take, 62);
    CHECK(every.limit().on && every.limit().rows == (allRows() - rowsOf({ 62 })));
    CHECK(!every.settle(true, allRows()) && every.limit().on);
    every.end();
    every.begin(RangePress::Add, 62);                                       // the choice "box" keeps a limit on every row
    CHECK(!every.settle(true, allRows()) && every.limit().on && every.limit().rows == allRows());
}

// "All pitches": Cubase's own range until Shift takes a row out inside it.
void testRangeShiftAll()
{
    const PitchLimit none;
    CHECK(shiftPress(false, none, { 62, false }) == RangePress::Edge);    // outside: Cubase extends
    CHECK(shiftPress(false, none, { 62, true }) == RangePress::Take);
    PitchLimit l;
    l.on   = true;
    l.rows = allRows() - rowsOf({ 62 });
    CHECK(shiftPress(false, l, { 62, true }) == RangePress::Add);         // the row that was taken out comes back
    CHECK(shiftPress(false, l, { 60, true }) == RangePress::Take);
    CHECK(shiftPress(false, l, { 62, false }) == RangePress::Edge && shiftPress(false, l, { 60, false }) == RangePress::Edge);

    RangeRows r;
    r.begin(RangePress::Take, 62);
    CHECK(r.dragTo(63, allRows()) && r.limit().on && r.limit().rows == (allRows() - rowsOf({ 62, 63 })));
    CHECK(!r.settle(false, allRows()) && r.limit().on);
    r.end();
    r.begin(RangePress::Edge, 62);                                          // Shift outside, or an edge: the rows stay
    CHECK(!r.dragTo(80, allRows()) && !r.settle(false, allRows()) && r.limit().rows == (allRows() - rowsOf({ 62, 63 })));
    r.end();
    r.begin(RangePress::Add, 62);
    CHECK(!r.settle(false, allRows()) && r.limit().rows == (allRows() - rowsOf({ 63 })));
    r.end();
    r.begin(RangePress::Add, 63);                                           // every row back: Cubase's range
    CHECK(r.limit().on && r.limit().rows == allRows());
    CHECK(!r.settle(false, allRows()) && !r.limit().on);
    r.end();

    r.begin(RangePress::Take, 0);                                           // every row out in one drag
    CHECK(r.dragTo(127, allRows()) && r.settle(false, allRows()) && !r.limit().on);
    r.end();

    r.set(l);
    r.begin(RangePress::Every, 60);                                         // a new range without Shift
    CHECK(r.dragging() && !r.limit().on && !r.dragTo(64, allRows()) && !r.settle(false, allRows()) && !r.limit().on);
    r.end();

    r.set(l);                                                               // a new range drawn in a controller lane:
    r.setSpan({ 1.0, 2.0, kSpanSet });
    CHECK(!r.spanChanged({ 1.0, 1.0, kSpanSet }) && r.limit().on);          // one edge moves at a time, the rows would stay
    r.set(PitchLimit{});                                                    // so the press drops them
    CHECK(!r.spanChanged({ 1.0, 1.0, kSpanSet }) && !r.spanChanged({ 1.0, 2.0, kSpanSet }) && !r.limit().on);
}

void testRangeSpanChanges()
{
    RangeRows r;
    r.begin(RangePress::Fresh, 60);
    CHECK(!r.spanChanged({ 1.0, 1.0, 1 }) && !r.spanChanged({ 2.0, 3.0, kSpanSet }) && r.limit().on); // the drag itself
    r.end();
    CHECK(!r.spanChanged({ 2.0, 3.0, kSpanSet }) && r.limit().on);     // told again
    CHECK(!r.spanChanged({ 2.0, 3.0, 0 }) && r.limit().on);            // emptied, same edges
    CHECK(!r.spanChanged({ 2.5, 3.0, kSpanSet }) && r.limit().on);     // start typed ...
    CHECK(!r.spanChanged({ 2.5, 3.5, kSpanSet }) && r.limit().on);     // ... Cubase then keeps the length
    CHECK(!r.spanChanged({ 2.5, 9.0, kSpanSet }) && r.limit().on);     // end or length typed
    CHECK(r.spanChanged({ 0.0, 4.0, kSpanSet }) && !r.limit().on);     // made in another way
    CHECK(!r.spanChanged({ 1.0, 5.0, kSpanSet }));                     // no limit left to drop

    PitchLimit l;
    l.on = true;
    l.rows = rowsOf({ 60, 64 });
    r.setSpan({ 7.0, 8.0, kSpanSet });
    r.set(l);
    CHECK(r.limit() == l && !r.spanChanged({ 7.0, 8.0, kSpanSet }));

    r.begin(RangePress::Edge, 60);
    CHECK(!r.spanChanged({ 7.0, 8.0, 0 }));                            // emptied on the way out
    r.comeBack({ 7.0, 8.0, kSpanSet });                                // another tool and back
    CHECK(r.limit() == l && !r.dragging());
    r.comeBack({ 7.0, 9.0, kSpanSet });                                // a different range
    CHECK(!r.limit().on && !r.spanChanged({ 7.0, 9.0, kSpanSet }));
}

void testRangeCopies()
{
    RangeCopies c;
    PitchLimit a, b;
    a.on = b.on = true;
    a.rows = rowsOf({ 60 });
    b.rows = rowsOf({ 70, 72 });
    c.remember(1, a);
    c.remember(2, b);
    c.remember(3, PitchLimit{});
    CHECK(c.size() == 2 && c.of(1) == a && c.of(2) == b && !c.of(3).on && !c.of(9).on);
    c.remember(1, b);                                                  // the address is used again
    CHECK(c.size() == 2 && c.of(1) == b);
    c.remember(1, PitchLimit{});
    CHECK(c.size() == 1 && !c.of(1).on && c.of(2) == b);
    c.forget(7);
    c.forget(2);
    CHECK(c.size() == 0);
    c.remember(5, a);
    c.clear();
    CHECK(c.size() == 0 && !c.of(5).on);
}

void testRangeSteps()
{
    const RangeSpan span{ 1.0, 2.0, kSpanSet };
    const PitchRows a = rowsOf({ 60, 64 }), b = rowsOf({ 61, 65 }), c = rowsOf({ 62, 66 });
    RangeSteps s;
    CHECK(s.empty() && !s.find(1));
    s.ran({ 1, 7, span, a, b });
    s.ran({ 2, 7, span, b, c });
    RangeRows r;
    PitchLimit l;
    l.on = true;
    l.rows = c;
    r.set(l);
    r.setSpan(span);
    CHECK(!r.follow(*s.find(1), true));                   // not the step that made these rows
    CHECK(r.follow(*s.find(2), true) && r.limit().rows == b);
    CHECK(r.follow(*s.find(1), true) && r.limit().rows == a);
    CHECK(!r.follow(*s.find(1), true));
    CHECK(r.follow(*s.find(1), false) && r.limit().rows == b);
    r.set(l);                                                          // steps 1 and 2 are one for Cubase: 1 is undone from c
    s.join(1, r.limit().rows);
    CHECK(s.size() == 1 && r.follow(*s.find(1), true) && r.limit().rows == a);
    CHECK(r.follow(*s.find(1), false) && r.limit().rows == c);
    s.join(1, rowsOf({ 1 }));                                          // nothing leads there
    CHECK(s.find(1)->after == c);
    s.ran({ 1, 7, span, a, b });
    s.ran({ 2, 7, span, b, c });
    l.rows = b;
    r.set(l);
    s.join(1, r.limit().rows);
    CHECK(s.size() == 2 && s.find(1)->after == b);        // the usual case: nothing to join
    r.setSpan({ 1.0, 3.0, kSpanSet });
    CHECK(!r.follow(*s.find(1), true) && r.limit().rows == b);   // another range
    r.setSpan(span);
    r.set(PitchLimit{});
    CHECK(!r.follow(*s.find(1), true) && !r.limit().on);         // every pitch now
    s.ran({ 2, 8, span, a, c });
    CHECK(s.size() == 2 && s.find(2)->view == 8);
    s.replaced(1, rowsOf({ 1 }));
    CHECK(s.size() == 1 && !s.find(1) && s.find(2));
    s.ran({ 1, 8, span, c, b });                          // 2: a -> c, 1: c -> b
    s.replaced(1, c);                                                  // undone, then dropped: 2 stays as it was
    CHECK(s.size() == 1 && s.find(2)->after == c);
    s.ran({ 1, 8, span, c, b });
    s.replaced(1, b);                                                  // joined with 2
    CHECK(s.size() == 1 && s.find(2)->before == a && s.find(2)->after == b);
    s.forgetView(8);
    CHECK(s.empty());
    for (uint64_t i = 1; i <= 300; ++i) s.ran({ i, 1, span, a, b });
    CHECK(s.size() == 256 && !s.find(44) && s.find(45) && s.find(300));
    s.clear();
    CHECK(s.empty());
}

void testRefusedEdits()
{
    const RangeSpan span{ 1.0, 2.0, kSpanSet };
    RefusedEdits r;
    CHECK(r.empty() && !r.holds(1));
    r.add(1, 10, span);
    r.add(2, 20, span);
    CHECK(r.holds(1) && r.holds(2) && !r.holds(10));
    CHECK(r.holdsRange(10) && r.holdsRange(20) && !r.holdsRange(1));     // asked by the range: from a controller lane
    r.changed(10, span);                                               // told again: the range is the same
    r.changed(99, { 5.0, 6.0, kSpanSet });
    CHECK(r.holds(1) && r.holds(2));
    r.changed(10, { 1.0, 3.0, kSpanSet });
    CHECK(!r.holds(1) && r.holds(2));
    r.add(2, 21, span);                                                // once per view
    CHECK(r.items().size() == 1);
    r.rangeDone(20);
    CHECK(r.holds(2));
    r.rangeDone(21);
    CHECK(r.empty());
    r.add(1, 10, span);
    r.changed(10, { 1.0, 2.0, 1 });                                    // emptied
    CHECK(r.empty());
    r.add(1, 10, span);
    r.viewDone(1);                                                     // a press
    CHECK(r.empty());
}

void testPatterns()
{
    const uint8_t code[] = { 0x48, 0x8B, 0x05, 0x11, 0x22, 0xC3 };
    CHECK(patternBytes("48 8B 05 ? ? C3") == 6 && patternMatches(code, "48 8B 05 ? ? C3"));
    CHECK(patternBytes("48 8b ??") == 3 && patternMatches(code, "48 8b ??"));
    CHECK(!patternMatches(code, "48 8B 05 ? ? C2") && !patternMatches(code, "49"));
    CHECK(patternBytes("") == 0 && patternBytes("48 8") == 0 && patternBytes("48 zz") == 0);
    CHECK(!patternMatches(code, "48 zz"));
}

void testRangeStripes()
{
    RowStripe s[] = { { 40, 50 }, { 0, 10 }, { 10, 20 }, { 60, 60 }, { 50, 60 }, { 90, 100 } };
    const size_t n = joinStripes(s, 6);
    CHECK(n == 3);
    CHECK(s[0].top == 0 && s[0].bottom == 20);
    CHECK(s[1].top == 40 && s[1].bottom == 60);
    CHECK(s[2].top == 90 && s[2].bottom == 100);
    CHECK(joinStripes(s, 0) == 0);
}

// cubase.json beside mod.json is generated from the touchpoint table (src/cubase/touchpoints.cpp): the two must agree.
// CUBASE_JSON_PATH (and CORE_MAP_PATH, when the monorepo has the core source) are set by CMakeLists.txt.
void testCubaseJson()
{
#ifdef CUBASE_JSON_PATH
    #ifdef CORE_MAP_PATH
    const char* coreMap = CORE_MAP_PATH;
#else
    const char* coreMap = nullptr;
#endif
    const std::string why = cuantify::cubase::tp::compareCubaseJson(CUBASE_JSON_PATH, coreMap);
    if (!why.empty()) std::fprintf(stderr, "%s\n", why.c_str());
    CHECK(why.empty());
#else
    std::fprintf(stderr, "CUBASE_JSON_PATH is not defined: build the self-test through CMakeLists.txt\n");
    CHECK(false);
#endif
}

} // namespace

int main()
{
    testSettingsParsing();
    testTemplateCaptureRules();
    testNearTiedStartsStrictWeakOrdering();
    testSequentialBatchLeftEdgeResizeAndMove();
    testSelectionSuppressorPersistence();
    testSelectionIdCache();
    testOversizedSelectionLeavesTemplateUnchanged();
    testGroupStampAndPitchDrop();
    testDeltaResizeAndRelativeDrags();
    testLengthSnapLabels();
    testDragThresholdLatch();
    testVelocitySourceSetting();
    testVelocityArbiterLatestWins();
    testGroupStampVelocityChoice();
    testSelectionVelocityRule();
    testGhostPlan();
    testScaleGroupPitches();
    testGhostGeometry();
    testTemplateAnchorPitch();
    testSelectionAnchorPitch();
    testAnchorPitchFollowsLastTouched();
    testInsertToolAndLockedGestureMods();
    testSnapSlotRules();
    testInsertScopeRules();
    testStampedExtraPlans();
    testPitchLockAndToolbar();
    testGroupHistoryOrder();
    testGroupHistorySameGroupAndCap();
    testGroupHistoryBuildingSelection();
    testGroupHistoryEditsAndStamps();
    testGroupRecalledAndPress();
    testGroupRecallHint();
    testSettingsFromTexts();
    testSelectionEventRules();
    testNoteEditRules();
    testDirectSizeGesture();
    testUndoScope();
    testHoverRules();
    testNoteNames();
    testLockMark();
    testPitchRows();
    testRangeDrag();
    testRangeShiftBox();
    testRangeShiftAll();
    testRangeSpanChanges();
    testRangeCopies();
    testRangeSteps();
    testRefusedEdits();
    testPatterns();
    testRangeStripes();
    testCubaseJson();
    testNoteEffects(g_passed, g_failed);

    std::printf("cuantify-selftest: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
