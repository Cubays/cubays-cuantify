#include "cuantify_logic.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace cuantify {

namespace {

constexpr double kStartTieEps = 1e-6;

std::vector<uint64_t> normalizeIds(const std::vector<uint64_t>& ids)
{
    std::vector<uint64_t> sorted = ids;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
    return sorted;
}

} // namespace

int32_t clampVelocity(int32_t vel)
{
    return std::clamp(vel, kMinVelocity, kMaxVelocity);
}

int32_t clampPitch(int32_t pitch)
{
    return std::clamp(pitch, kMinPitch, kMaxPitch);
}

int32_t clampDragThreshold(int32_t px)
{
    return std::clamp(px, kMinDragThreshPx, kMaxDragThreshPx);
}

bool parseBoolSetting(const char* text, bool fallback)
{
    if (!text) return fallback;
    std::string s;
    for (const char* p = text; *p; ++p) {
        if (!std::isspace(static_cast<unsigned char>(*p)))
            s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
    }
    if (s == "true" || s == "1" || s == "yes" || s == "on") return true;
    if (s == "false" || s == "0" || s == "no" || s == "off") return false;
    return fallback;
}

int32_t parseThresholdSetting(const char* text, int32_t fallback)
{
    if (!text || !*text) return clampDragThreshold(fallback);
    char* end = nullptr;
    long v = std::strtol(text, &end, 10);
    if (end == text) return clampDragThreshold(fallback);
    return clampDragThreshold(static_cast<int32_t>(v));
}

namespace {

bool tryParseVelocitySource(const char* text, VelocitySource& out)
{
    if (!text) return false;
    std::string s;
    for (const char* p = text; *p; ++p) {
        if (!std::isspace(static_cast<unsigned char>(*p)))
            s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
    }
    if (s == "latest")   { out = VelocitySource::Latest;   return true; }
    if (s == "template") { out = VelocitySource::Template; return true; }
    if (s == "toolbar")  { out = VelocitySource::Toolbar;  return true; }
    return false;
}

} // namespace

VelocitySource parseVelocitySource(const char* text, VelocitySource fallback)
{
    VelocitySource v = fallback;
    return tryParseVelocitySource(text, v) ? v : fallback;
}

const char* velocitySourceName(VelocitySource src)
{
    switch (src) {
        case VelocitySource::Template: return "template";
        case VelocitySource::Toolbar:  return "toolbar";
        default:                       return "latest";
    }
}

VelocitySource resolveVelocitySource(const char* velocitySourceText, const char* legacyCopyVelocityText)
{
    VelocitySource v = VelocitySource::Latest;
    if (tryParseVelocitySource(velocitySourceText, v)) return v;
    if (legacyCopyVelocityText && !parseBoolSetting(legacyCopyVelocityText, true)) {
        return VelocitySource::Toolbar;
    }
    return VelocitySource::Latest;
}

bool VelocityArbiter::useTemplateVelocity(VelocitySource src, bool hasTemplate) const
{
    if (!hasTemplate) return false;
    switch (src) {
        case VelocitySource::Template: return true;
        case VelocitySource::Toolbar:  return false;
        default:                       return winner == Winner::Template;
    }
}

void SelectionSuppressor::arm(const std::vector<uint64_t>& ids)
{
    armedSets_.clear();
    armAdditional(ids);
}

void SelectionSuppressor::armAdditional(const std::vector<uint64_t>& ids)
{
    std::vector<uint64_t> norm = normalizeIds(ids);
    if (norm.empty()) return;
    if (std::find(armedSets_.begin(), armedSets_.end(), norm) == armedSets_.end()) {
        armedSets_.push_back(std::move(norm));
    }
}

void SelectionSuppressor::clear()
{
    armedSets_.clear();
}

bool SelectionSuppressor::matchesAndMaintain(const std::vector<uint64_t>& incomingIds)
{
    if (armedSets_.empty()) return false;
    std::vector<uint64_t> incoming = normalizeIds(incomingIds);
    for (const auto& s : armedSets_) {
        if (incoming == s) {
            // Keep armed for any additional ChangeEvent emitted by synced views
            // (e.g. Velocity Lane / CC lanes / List Editor / multiple editors).
            return true;
        }
    }
    clear();
    return false;
}

void SelectionIdCache::set(const std::vector<uint64_t>& ids)
{
    sortedIds_ = normalizeIds(ids);
}

void SelectionIdCache::clear()
{
    sortedIds_.clear();
}

bool SelectionIdCache::matches(const std::vector<uint64_t>& incomingIds) const
{
    if (sortedIds_.empty()) return false;
    return normalizeIds(incomingIds) == sortedIds_;
}

void DragThresholdLatch::reset(int32_t downX)
{
    refX = downX;
    unlocked = false;
}

void DragThresholdLatch::onShiftMove(int32_t curX)
{
    if (!unlocked) refX = curX;
}

bool DragThresholdLatch::allowDrag(int32_t curX, int32_t thresholdPx)
{
    if (unlocked) return true;
    int32_t thresh = clampDragThreshold(thresholdPx);
    if (thresh <= 0) {
        unlocked = true;
        return true;
    }
    int64_t dx = static_cast<int64_t>(curX) - static_cast<int64_t>(refX);
    if (dx < 0) dx = -dx;
    if (dx > thresh) {
        unlocked = true;
        return true;
    }
    return false;
}

bool captureSingleNote(TemplateState& tpl, double lengthTicks, int32_t velocity, int32_t pitch, uint64_t anchorId)
{
    if (!std::isfinite(lengthTicks) || lengthTicks <= 0.0) return false;
    double len = std::max(kMinStampNoteTicks, lengthTicks);
    int32_t vel = clampVelocity(velocity);

    tpl.kind = TemplateKind::Single;
    tpl.anchorLengthTicks = len;
    tpl.anchorVelocity = vel;
    tpl.anchorPitch = clampPitch(pitch);
    tpl.framedPitch = tpl.anchorPitch;
    tpl.anchorId = anchorId;
    tpl.anchorSetSize = 1;
    tpl.items.clear();
    tpl.items.push_back(TemplateItem{ 0.0, len, 0, vel });
    return true;
}

bool captureSelection(TemplateState& tpl, GroupSnapshot& snapshot,
                      const std::vector<RawNote>& selectedNotes, bool groupTemplateEnabled)
{
    if (selectedNotes.empty()) return false;

    // Never truncate oversized selections into a partial stamp; leave existing template intact.
    if (selectedNotes.size() > kMaxGroupTemplateNotes) {
        snapshot.clear();
        return false;
    }

    if (selectedNotes.size() == 1) {
        snapshot.clear();
        return captureSingleNote(tpl, selectedNotes[0].lengthTicks, selectedNotes[0].velocity, selectedNotes[0].pitch,
                                 selectedNotes[0].id);
    }

    if (!groupTemplateEnabled) return false;

    std::vector<RawNote> valid;
    valid.reserve(selectedNotes.size());
    for (const auto& n : selectedNotes) {
        if (!std::isfinite(n.startTicks) || !std::isfinite(n.lengthTicks) || n.lengthTicks <= 0.0)
            continue;
        valid.push_back(n);
    }
    if (valid.empty()) return false;
    if (valid.size() == 1) {
        snapshot.clear();
        return captureSingleNote(tpl, valid[0].lengthTicks, valid[0].velocity, valid[0].pitch, valid[0].id);
    }

    // Strict-weak-ordering sort:
    // 1) Sort by exact (startTicks, pitch, id) — guaranteed transitive on finite doubles.
    // 2) Cluster consecutive notes within kStartTieEps of each cluster's earliest start,
    //    then sort each cluster by exact (pitch, id) so tied notes order lowest-pitch first.
    std::sort(valid.begin(), valid.end(), [](const RawNote& a, const RawNote& b) {
        if (a.startTicks != b.startTicks) return a.startTicks < b.startTicks;
        if (a.pitch != b.pitch) return a.pitch < b.pitch;
        return a.id < b.id;
    });

    size_t clusterBegin = 0;
    while (clusterBegin < valid.size()) {
        double clusterStart = valid[clusterBegin].startTicks;
        size_t clusterEnd = clusterBegin + 1;
        while (clusterEnd < valid.size() && (valid[clusterEnd].startTicks - clusterStart) <= kStartTieEps) {
            ++clusterEnd;
        }
        if (clusterEnd - clusterBegin > 1) {
            std::sort(valid.begin() + static_cast<ptrdiff_t>(clusterBegin),
                      valid.begin() + static_cast<ptrdiff_t>(clusterEnd),
                      [](const RawNote& a, const RawNote& b) {
                          if (a.pitch != b.pitch) return a.pitch < b.pitch;
                          if (a.startTicks != b.startTicks) return a.startTicks < b.startTicks;
                          return a.id < b.id;
                      });
        }
        clusterBegin = clusterEnd;
    }

    const RawNote& anchor = valid[0];
    tpl.kind = TemplateKind::Group;
    tpl.anchorLengthTicks = std::max(kMinStampNoteTicks, anchor.lengthTicks);
    tpl.anchorVelocity = clampVelocity(anchor.velocity);
    tpl.anchorPitch = clampPitch(anchor.pitch);
    tpl.framedPitch = tpl.anchorPitch;
    tpl.anchorId = anchor.id;
    tpl.anchorSetSize = valid.size();
    tpl.items.clear();
    tpl.items.reserve(valid.size());

    for (const auto& n : valid) {
        TemplateItem item;
        item.dtTicks = std::max(0.0, n.startTicks - anchor.startTicks);
        if (item.dtTicks <= kStartTieEps) item.dtTicks = 0.0;
        item.lengthTicks = std::max(kMinStampNoteTicks, n.lengthTicks);
        item.dp = n.pitch - anchor.pitch;
        item.velocity = clampVelocity(n.velocity);
        tpl.items.push_back(item);
    }

    snapshot.notes = std::move(valid);
    return true;
}

namespace {

// The stamp anchor of a set of notes (the rule captureSelection uses); null when no note is usable.
const RawNote* findStampAnchor(const std::vector<RawNote>& selected)
{
    auto usable = [](const RawNote& n) {
        return std::isfinite(n.startTicks) && std::isfinite(n.lengthTicks) && n.lengthTicks > 0.0;
    };
    double earliest = 0.0;
    bool any = false;
    for (const auto& n : selected) {
        if (!usable(n)) continue;
        if (!any || n.startTicks < earliest) earliest = n.startTicks;
        any = true;
    }
    if (!any) return nullptr;

    const RawNote* best = nullptr;
    for (const auto& n : selected) {
        if (!usable(n) || n.startTicks - earliest > kStartTieEps) continue;
        if (!best || n.pitch < best->pitch ||
            (n.pitch == best->pitch && (n.startTicks < best->startTicks ||
                                        (n.startTicks == best->startTicks && n.id < best->id)))) {
            best = &n;
        }
    }
    return best;
}

} // namespace

int32_t selectionAnchorPitch(const std::vector<RawNote>& selected)
{
    const RawNote* anchor = findStampAnchor(selected);
    return anchor ? clampPitch(anchor->pitch) : kNoAnchorPitch;
}

bool refreshAnchorPitch(TemplateState& tpl, const std::vector<RawNote>& selected)
{
    if (!tpl.hasValue() || tpl.anchorId == 0 || selected.size() != tpl.anchorSetSize) return false;
    bool holdsAnchor = std::any_of(selected.begin(), selected.end(),
                                   [&](const RawNote& n) { return n.id == tpl.anchorId; });
    if (!holdsAnchor) return false;
    int32_t pitch = selectionAnchorPitch(selected);
    if (pitch == kNoAnchorPitch || pitch == tpl.anchorPitch) return false;
    tpl.anchorPitch = pitch;
    return true;
}

bool setAnchorNote(TemplateState& tpl, int32_t pitch, uint64_t anchorId, size_t setSize)
{
    if (!tpl.hasValue()) return false;
    tpl.anchorPitch = clampPitch(pitch);
    tpl.anchorId = anchorId;
    tpl.anchorSetSize = setSize;
    return true;
}

bool setAnchorFromSelection(TemplateState& tpl, const std::vector<RawNote>& inserted)
{
    const RawNote* anchor = findStampAnchor(inserted);
    return anchor && setAnchorNote(tpl, anchor->pitch, anchor->id, inserted.size());
}

bool toolInsertsOnClick(bool drawTool, bool selectTool, bool altHeld)
{
    return drawTool || (selectTool && altHeld);
}

bool pressTouchesSelection(bool recalled, bool leftButton, bool modifierHeld, bool selectTool, bool drawTool)
{
    return recalled && leftButton && !modifierHeld && (selectTool || drawTool);
}

bool ghostAllowedForSnap(bool ghostOn, bool ghostOtherValues, bool snapIsCuantify)
{
    return ghostOn && (snapIsCuantify || ghostOtherValues);
}

bool insertGestureFollowsCuantify(bool doubleClickFollows, bool selectTool, int32_t altCounter)
{
    return doubleClickFollows || !selectTool || altCounter != 0;
}

uint32_t pitchLockedGestureMods(uint32_t mods)
{
    return mods & ~kModAlt;
}

int32_t lockedAnchorPitch(const TemplateState& tpl, bool lockOn)
{
    if (!lockOn || !tpl.hasAnchorPitch()) return kNoAnchorPitch;
    return tpl.anchorPitch;
}

bool updateGroupSnapshotNote(TemplateState& tpl, GroupSnapshot& snapshot,
                             uint64_t noteId, double newStartTicks,
                             int32_t newPitch, double newLengthTicks, int32_t newVelocity)
{
    if (!tpl.isGroup() || !snapshot.valid() || noteId == 0) return false;
    if (!std::isfinite(newStartTicks) || !std::isfinite(newLengthTicks) || newLengthTicks <= 0.0) {
        return false;
    }

    auto it = std::find_if(snapshot.notes.begin(), snapshot.notes.end(),
                           [noteId](const RawNote& n) { return n.id == noteId; });
    if (it == snapshot.notes.end()) return false;

    it->startTicks  = newStartTicks;
    it->pitch       = clampPitch(newPitch);
    it->lengthTicks = std::max(kMinStampNoteTicks, newLengthTicks);
    it->velocity    = clampVelocity(newVelocity);

    std::vector<RawNote> updated = snapshot.notes;
    return captureSelection(tpl, snapshot, updated, true);
}

std::vector<int32_t> plainGroupPitches(const TemplateState& tpl, int32_t anchorPitch)
{
    std::vector<int32_t> pitches;
    if (!tpl.isGroup()) return pitches;
    pitches.reserve(tpl.items.size());
    for (const auto& item : tpl.items) pitches.push_back(anchorPitch + item.dp);
    return pitches;
}

double scaleTime(double projTime)
{
    constexpr double kResolution = 1e6;
    return std::round(projTime * kResolution) / kResolution;
}

namespace {

// One arrow-key step in direction dir (+1 / -1) at projTime. False: no answer, out of range, or not in that direction (the snap
// function wraps by octaves at the edges).
bool scaleStep(int32_t& pitch, double projTime, int32_t dir, SnapPitchFn snap, void* user)
{
    int32_t next = pitch + dir;
    if (!pitchInRange(next) || !snap(user, next, projTime, dir)) return false;
    if (!pitchInRange(next) || (next - pitch) * dir <= 0) return false;
    pitch = next;
    return true;
}

constexpr int32_t kNoSteps = -1;

// Steps the anchor needs from `from` to reach (or pass, when the row is not in the scale at that time) `row`.
int32_t scaleStepsToRow(int32_t from, int32_t row, double projTime, int32_t dir, SnapPitchFn snap, void* user)
{
    int32_t steps = 0;
    for (int32_t at = from; (row - at) * dir > 0; ++steps) {
        if (!scaleStep(at, projTime, dir, snap, user)) return kNoSteps;
    }
    return steps;
}

} // namespace

std::vector<int32_t> scaleGroupPitches(const TemplateState& tpl, int32_t anchorPitch, const std::vector<GroupNotePlace>& places,
                                       bool keyboardFolded, SnapPitchFn snap, void* user)
{
    std::vector<int32_t> pitches = plainGroupPitches(tpl, anchorPitch);
    const int32_t distance = anchorPitch - tpl.framedPitch;
    const int32_t octaves  = distance / kOctave * kOctave;         // towards the row, never past it
    if (!snap || places.size() != pitches.size() || tpl.framedPitch == kNoAnchorPitch) return pitches;

    if (distance == octaves) {
        if (keyboardFolded) return pitches;
        for (size_t i = 1; i < pitches.size(); ++i) {
            const GroupNotePlace& at = places[i];
            int32_t p = pitches[i] + at.displayOffset;
            if (at.usable && pitchInRange(p) && snap(user, p, at.projTime, 0) && pitchInRange(p)) pitches[i] = p - at.displayOffset;
        }
        return pitches;
    }
    const int32_t dir = distance > 0 ? 1 : -1;

    // Items are in start order: notes that start together need the same number of steps.
    int32_t steps = kNoSteps;
    const GroupNotePlace* stepsFor = nullptr;
    for (size_t i = 1; i < pitches.size(); ++i) {
        const GroupNotePlace& at = places[i];
        if (!at.usable) continue;
        const int32_t shift = octaves + at.displayOffset;
        if (!stepsFor || stepsFor->projTime != at.projTime || stepsFor->displayOffset != at.displayOffset) {
            steps = scaleStepsToRow(tpl.framedPitch + shift, anchorPitch + at.displayOffset, at.projTime, dir, snap, user);
            stepsFor = &at;
        }
        if (steps == kNoSteps) continue;
        int32_t p = tpl.framedPitch + tpl.items[i].dp + shift;
        int32_t done = 0;
        while (done < steps && scaleStep(p, at.projTime, dir, snap, user)) ++done;
        if (done == steps) pitches[i] = p - at.displayOffset;
    }
    return pitches;
}

bool hoverAnswerStillGood(const HoverAsk& last, const HoverAsk& now, size_t notes)
{
    return notes > kHoverAskAlwaysNotes && last.atMs != 0 && now.atMs >= last.atMs && now.atMs - last.atMs <= kHoverAskMaxAgeMs &&
           last.viewerKey == now.viewerKey && last.ctxKey == now.ctxKey && last.tplSeq == now.tplSeq &&
           last.snapped == now.snapped && last.anchorPitch == now.anchorPitch && last.scaleOn == now.scaleOn &&
           last.pitchLock == now.pitchLock && last.transposed == now.transposed && last.folded == now.folded;
}

GroupStampResult buildGroupStamp(const TemplateState& tpl,
                                 double anchorStartTicks, const std::vector<int32_t>& pitches,
                                 bool useTemplateVelocity, int32_t stockVelocity)
{
    GroupStampResult res;
    if (!tpl.isGroup() || !std::isfinite(anchorStartTicks) || pitches.size() != tpl.items.size()) return res;

    int32_t fallbackVel = clampVelocity(stockVelocity);
    res.notes.reserve(tpl.items.size());

    for (size_t i = 0; i < tpl.items.size(); ++i) {
        const auto& item = tpl.items[i];
        const int32_t p = pitches[i];
        if (!pitchInRange(p)) {
            ++res.droppedPitch;
            continue;
        }
        StampedNoteSpec spec;
        spec.startTicks = anchorStartTicks + item.dtTicks;
        spec.lengthTicks = std::max(kMinStampNoteTicks, item.lengthTicks);
        spec.pitch = p;
        spec.velocity = useTemplateVelocity ? clampVelocity(item.velocity) : fallbackVel;
        spec.item = i;
        spec.isAnchor = (i == 0);
        res.notes.push_back(spec);
    }
    return res;
}

bool templateVelocityDiffers(const TemplateState& tpl, int32_t toolbarVelocity)
{
    if (!tpl.hasValue()) return false;
    int32_t box = clampVelocity(toolbarVelocity);
    if (tpl.items.empty()) return clampVelocity(tpl.anchorVelocity) != box;
    for (const auto& it : tpl.items) {
        if (clampVelocity(it.velocity) != box) return true;
    }
    return false;
}

GhostPlan buildGhostPlan(const TemplateState& tpl, int32_t anchorPitch, const std::vector<int32_t>& groupPitches,
                         bool useTemplateVelocity, int32_t toolbarVelocity)
{
    GhostPlan plan;
    if (anchorPitch < kMinPitch || anchorPitch > kMaxPitch) {
        plan.droppedPitch = 1;
        return plan;
    }
    int32_t toolbarVel = clampVelocity(toolbarVelocity);

    if (tpl.isGroup()) {
        GroupStampResult stamp = buildGroupStamp(tpl, 0.0, groupPitches, useTemplateVelocity, toolbarVel);
        plan.droppedPitch = stamp.droppedPitch;
        plan.notes.reserve(stamp.notes.size());
        for (const auto& n : stamp.notes) {
            GhostNoteSpec g;
            g.dtTicks     = n.startTicks;
            g.lengthTicks = n.lengthTicks;
            g.pitch       = n.pitch;
            g.velocity    = n.velocity;
            g.isAnchor    = n.isAnchor;
            plan.notes.push_back(g);
        }
        return plan;
    }

    GhostNoteSpec g;
    g.pitch    = anchorPitch;
    g.isAnchor = true;
    if (tpl.hasValue()) {
        g.lengthTicks = std::max(kMinStampNoteTicks, tpl.anchorLengthTicks);
        g.velocity    = useTemplateVelocity ? clampVelocity(tpl.anchorVelocity) : toolbarVel;
    } else {
        g.lengthTicks = 0.0; // stock length (Quantize Link behaviour)
        g.velocity    = toolbarVel;
    }
    plan.notes.push_back(g);
    return plan;
}

int32_t keyRowHeight(double verticalZoom)
{
    if (!std::isfinite(verticalZoom) || verticalZoom <= 0.0) verticalZoom = 1.0;
    int32_t h = static_cast<int32_t>(verticalZoom * 10.0 * (7.0 / 12.0) + 0.5);
    return std::max<int32_t>(1, h);
}

PxRect ghostRect(int32_t leftPx, int32_t rightPx, int32_t bottomY, int32_t rowH)
{
    PxRect r;
    r.l = leftPx;
    r.r = (rightPx - leftPx < 1) ? leftPx + 1 : rightPx;
    r.r += 1;
    r.b = bottomY;
    r.t = bottomY - rowH;
    return r;
}

bool rectsIntersect(const PxRect& a, const PxRect& b, int32_t inflate)
{
    return a.l < b.r + inflate && b.l < a.r + inflate &&
           a.t < b.b + inflate && b.t < a.b + inflate;
}

PxRect unionRect(const PxRect& a, const PxRect& b)
{
    PxRect r;
    r.l = std::min(a.l, b.l);
    r.t = std::min(a.t, b.t);
    r.r = std::max(a.r, b.r);
    r.b = std::max(a.b, b.b);
    return r;
}

PxRect inflateRect(const PxRect& a, int32_t by)
{
    PxRect r;
    r.l = a.l - by;
    r.t = a.t - by;
    r.r = a.r + by;
    r.b = a.b + by;
    return r;
}

double computeGroupResizeDelta(double currentAnchorLengthTicks, double initialAnchorLengthTicks)
{
    if (!std::isfinite(currentAnchorLengthTicks) || !std::isfinite(initialAnchorLengthTicks))
        return 0.0;
    return currentAnchorLengthTicks - initialAnchorLengthTicks;
}

double applyGroupLengthDelta(double initialNoteLengthTicks, double deltaTicks)
{
    if (!std::isfinite(initialNoteLengthTicks) || !std::isfinite(deltaTicks))
        return kMinDragNoteTicks;
    return std::max(kMinDragNoteTicks, initialNoteLengthTicks + deltaTicks);
}

bool pitchInRange(int32_t pitch)
{
    return pitch >= kMinPitch && pitch <= kMaxPitch;
}

int32_t computeRelativePitch(int32_t newAnchorPitch, int32_t dp)
{
    return clampPitch(newAnchorPitch + dp);
}

int32_t computeRelativeVelocity(int32_t initialNoteVel, int32_t newAnchorVel, int32_t initialAnchorVel)
{
    return clampVelocity(initialNoteVel + (newAnchorVel - initialAnchorVel));
}

std::u16string formatLengthSnapLabelU16(bool isMenuEnumeration, bool zh)
{
    if (!isMenuEnumeration) return u"Cuantify";
    // zh: "量化链接 (Cuantify)"
    return zh ? u"\u91CF\u5316\u94FE\u63A5 (Cuantify)" : u"Quantize Link (Cuantify)";
}

// ---------------------------------------------------------------------------------------------------------------------
// Batch 2 step 1: decision rules moved out of the Cubase detours (see the header).
// ---------------------------------------------------------------------------------------------------------------------

bool snapFlagsAreMenuEnum(uint32_t flags)
{
    return (flags & kSnapFlagMenuEnum) != 0;
}

SnapChange classifySnapChange(bool inPersistenceRead, bool inInternalSetInt, uint32_t flags, int32_t curValue, bool storedSelected)
{
    if (inPersistenceRead || inInternalSetInt) return SnapChange::Ignore;
    if (snapFlagsAreMenuEnum(flags)) return SnapChange::Ignore;
    const bool isSelected = (curValue == kCuantifySnapIndex);
    if (isSelected == storedSelected) return SnapChange::NoChange;
    return isSelected ? SnapChange::Selected : SnapChange::Deselected;
}

bool snapChangeHidesGhost(bool ghostVisible, uint32_t flags)
{
    return ghostVisible && !snapFlagsAreMenuEnum(flags);
}

bool fromStringRestoresCuantify(int32_t valueAfter, uint64_t seqBefore, uint64_t seqAfter)
{
    return valueAfter == kQuantizeLinkIndex && seqAfter == seqBefore;
}

bool reapplyCuantifyAfterRead(bool storedSelected, int32_t currentValue)
{
    return storedSelected && currentValue != kCuantifySnapIndex;
}

bool insertLengthFromTemplate(bool scopeActive, bool dragUnlocked, double draggedLenPart, bool hasTemplate)
{
    return scopeActive && !dragUnlocked && draggedLenPart <= 0.0 && hasTemplate;
}

double sanitizeStockInsertLength(double stock, bool linearTimebase)
{
    if (std::isfinite(stock) && stock > 0.0) return stock;
    return linearTimebase ? kMinLinearPartSeconds : kMinStampNoteTicks;
}

bool insertVelocityFromTemplate(bool scopeActive, bool hasTemplate, bool viewerSnapIsCuantify, bool templateVelocityWins)
{
    return scopeActive && hasTemplate && viewerSnapIsCuantify && templateVelocityWins;
}

bool chordVelocityOverrides(bool templateVelocityWins)
{
    return templateVelocityWins;
}

ExtraPlan planExtraUpdate(bool hasNote, bool inPart, int32_t targetPitch, bool anchorPitchMoved, bool anchorVelocityMoved)
{
    ExtraPlan plan;
    if (!hasNote) return plan;
    if (anchorPitchMoved) {
        if (!pitchInRange(targetPitch)) {
            if (inPart) plan.step = ExtraPlan::Step::Drop;
            return plan;
        }
        plan.targetPitch = targetPitch;
        if (!inPart) {
            plan.step = ExtraPlan::Step::Restore;
            return plan;
        }
        plan.setPitch = true;
    }
    if (inPart && anchorVelocityMoved) plan.setVelocity = true;
    if (plan.setPitch || plan.setVelocity) plan.step = ExtraPlan::Step::Update;
    return plan;
}

bool isChordAuditionMember(bool inPart, bool hasNote, double dtTicks, int32_t targetPitch, int32_t actualPitch)
{
    if (!inPart || !hasNote || dtTicks > 0.0) return false;
    return pitchInRange(targetPitch) && actualPitch == targetPitch;
}

bool extraLengthNeedsUpdate(double targetPartLen, double currentPartLen)
{
    return std::fabs(targetPartLen - currentPartLen) >= 1e-6;
}

PitchLockToggle decidePitchLockToggle(bool lockOn, bool snapIsCuantify, bool hasAnchorPitch)
{
    if (lockOn) return PitchLockToggle::TurnOff;
    if (!snapIsCuantify) return PitchLockToggle::NotCuantify;
    if (!hasAnchorPitch) return PitchLockToggle::NoAnchorPitch;
    return PitchLockToggle::TurnOn;
}

const char16_t* pitchLockRefusalHint(PitchLockToggle verdict, bool pointerOverKeyEditor, bool zh)
{
    if (!pointerOverKeyEditor) return nullptr;
    switch (verdict) {
    case PitchLockToggle::NotCuantify:
        return zh ? u"音高锁定：长度量化不是 Cuantify" : u"Pitch lock: Length Quantize is not Cuantify";
    case PitchLockToggle::NoAnchorPitch:
        return zh ? u"音高锁定：没有模板音符" : u"Pitch lock: no template note";
    case PitchLockToggle::TurnOn:
    case PitchLockToggle::TurnOff:
        break;
    }
    return nullptr;
}

const char16_t* groupRecallHint(GroupRecall verdict, bool pointerOverKeyEditor, bool zh)
{
    if (!pointerOverKeyEditor) return nullptr;
    switch (verdict) {
    case GroupRecall::NotCuantify:
        return zh ? u"上一个音符组：长度量化不是 Cuantify" : u"Previous group: Length Quantize is not Cuantify";
    case GroupRecall::NothingToSwitchTo:
        return zh ? u"上一个音符组：没有其他音符组" : u"Previous group: no other group";
    case GroupRecall::Done:
        break;
    }
    return nullptr;
}

const char16_t* noteEffectsHint(NoteEffectsHint what, bool zh)
{
    switch (what) {
    case NoteEffectsHint::NothingChosen:
        return zh ? u"音符效果：没有范围，也没有选中的音符" : u"Note Effects: no range and no selected notes";
    case NoteEffectsHint::Recording:
        return zh ? u"音符效果：正在录音" : u"Note Effects: Cubase is recording";
    case NoteEffectsHint::Locked:
        return zh ? u"音符效果：片段已锁定" : u"Note Effects: the part is locked";
    case NoteEffectsHint::Kept:                                   // another edit came while they were heard
        return zh ? u"音符效果：音符已保留" : u"Note Effects: the notes stay";
    case NoteEffectsHint::NotWritten:
        break;
    }
    return zh ? u"音符效果：没有写入" : u"Note Effects: not written";
}

namespace {

int32_t hintWidth(int32_t textWidth)  { return std::max(1, textWidth) + 2 * kNoteNamePadLeft; }
int32_t hintHeight(float fontSize)    { return static_cast<int32_t>(std::ceil(fontSize)) + 8; }

} // namespace

PxRect hintArea(int32_t ptX, int32_t ptY, int32_t textWidth, float fontSize)
{
    PxRect r;
    r.l = ptX - kHintGapPx - hintWidth(textWidth);
    r.r = ptX + kHintGapPx + hintWidth(textWidth);
    r.t = ptY - kHintGapPx - hintHeight(fontSize);
    r.b = ptY + 3 * kHintGapPx + hintHeight(fontSize);
    return r;
}

PxRect hintBox(int32_t ptX, int32_t ptY, int32_t textWidth, float fontSize, const PxRect& visible)
{
    const int32_t w = hintWidth(textWidth);
    const int32_t h = hintHeight(fontSize);
    PxRect r;
    r.l = std::max(visible.l, std::min(ptX - kHintGapPx, visible.r - w));    // too narrow a view: the start of the text shows
    r.t = ptY - kHintGapPx - h;
    if (r.t < visible.t) r.t = ptY + 3 * kHintGapPx;                         // clear of the cursor picture
    r.r = r.l + w;
    r.b = r.t + h;
    return r;
}

bool toolbarEditIsLogged(bool winnerWasToolbar, int32_t newValue, int32_t lastValue)
{
    return !winnerWasToolbar || newValue != lastValue;
}

Settings settingsFromTexts(const Settings& prev, const SettingTexts& t)
{
    Settings next = prev;
    next.velocitySource     = resolveVelocitySource(t.velocitySource, t.copyVelocity);
    next.ghost              = parseBoolSetting(t.ghost, true);
    next.dragThresholdPx    = parseThresholdSetting(t.dragThresholdPx, kDefaultDragThreshPx);
    next.groupTemplate      = parseBoolSetting(t.groupTemplate, true);
    next.doubleClickFollows = parseBoolSetting(t.doubleClickFollows, false);
    next.ghostOtherValues   = parseBoolSetting(t.ghostOtherValues, true);
    return next;
}

bool userSettingsDiffer(const Settings& a, const Settings& b)
{
    return a.velocitySource != b.velocitySource || a.ghost != b.ghost || a.dragThresholdPx != b.dragThresholdPx ||
           a.groupTemplate != b.groupTemplate || a.doubleClickFollows != b.doubleClickFollows ||
           a.ghostOtherValues != b.ghostOtherValues;
}

bool shouldMigrateLegacyVelocity(bool hasVelocitySource, bool hasLegacyCopyVelocity)
{
    return !hasVelocitySource && hasLegacyCopyVelocity;
}

SelectionEvent classifySelectionEvent(int32_t rawCount, bool collected, bool exceededCap, const std::vector<uint64_t>& noteIds,
                                      SelectionSuppressor& suppressor, const SelectionIdCache& cache)
{
    if (rawCount <= 0) return SelectionEvent::Cleared;
    if (!collected) return exceededCap ? SelectionEvent::OversizedCap : SelectionEvent::NotUsable;
    if (suppressor.matchesAndMaintain(noteIds)) return SelectionEvent::Suppressed;
    if (cache.matches(noteIds)) return SelectionEvent::SameMembership;
    return SelectionEvent::Changed;
}

FinishEditFirst finishEditFirstStep(bool hintIsNote, bool hintSelected)
{
    return (hintIsNote && !hintSelected) ? FinishEditFirst::HintSingle : FinishEditFirst::FromSelection;
}

FinishEditFallback finishEditWhenSelectionUnusable(bool exceededCap, bool hintIsNote)
{
    if (exceededCap) return FinishEditFallback::Oversized;
    return hintIsNote ? FinishEditFallback::HintSingle : FinishEditFallback::Nothing;
}

EditKind classifyInfoLineTag(uint32_t tag, uint32_t ctrlFlags)
{
    EditKind k;
    k.length   = tag == kInfoTagEnd || tag == kInfoTagLength || (tag == kInfoTagStart && (ctrlFlags & kInfoCtrlTrimBit) != 0);
    k.velocity = tag == kInfoTagVelocity;
    return k;
}

EditKind classifyListTag(uint32_t tag)
{
    EditKind k;
    k.length   = tag == kListTagEnd || tag == kListTagLength;
    k.velocity = tag == kListTagValue2Velocity;
    return k;
}

bool controllerModeIsVelocity(int32_t mode)
{
    return mode == kCtrlViewModeVelocity;
}

bool curveToolModeIsPaint(int32_t mode)
{
    return mode == kCurveToolModePaint;
}

bool lengthCommandTracked(uint32_t cmdFlags, bool hasEvent, bool hasPart, bool partIsMidiPart, bool eventIsMidiNote)
{
    return (cmdFlags & kLenCmdLengthChangedBit) != 0 && hasEvent && hasPart && partIsMidiPart && eventIsMidiNote;
}

bool verticalCommandTracked(bool hasNote, bool hasPart, bool partIsMidiPart, bool noteIsMidiNote)
{
    return hasNote && hasPart && partIsMidiPart && noteIsMidiNote;
}

bool lengthChangedByCommand(double startBefore, double lenBefore, double startAfter, double lenAfter)
{
    return std::fabs(startAfter - startBefore) > 1e-9 || std::fabs(lenAfter - lenBefore) > 1e-9;
}

bool noteMeasuresChanged(const std::vector<NoteMeasure>& before, const std::vector<NoteMeasure>& after,
                         bool checkLength, bool checkVelocity)
{
    if (before.size() != after.size()) return true;
    for (size_t i = 0; i < before.size(); ++i) {
        if (before[i].id != after[i].id) return true;
        if (checkLength &&
            (std::fabs(before[i].lenPart - after[i].lenPart) > 1e-9 ||
             std::fabs(before[i].startPart - after[i].startPart) > 1e-9)) {
            return true;
        }
        if (checkVelocity && before[i].velocity != after[i].velocity) return true;
    }
    return false;
}

EditScope EditScope::begin(void* viewer, bool trackLength, bool trackVelocity)
{
    EditScope s;
    s.active        = (viewer != nullptr);
    s.viewer        = viewer;
    s.trackLength   = trackLength;
    s.trackVelocity = trackVelocity;
    return s;
}

void EditScope::recordNote(void* note)
{
    anyModified = true;
    lastNote    = note;
}

void EditScope::recordNote(void* note, void* ctx)
{
    anyModified = true;
    lastNote    = note;
    lastNoteCtx = ctx;
}

void DirectSizeGesture::clear()
{
    manip            = nullptr;
    hasBefore        = false;
    sawRealCmdChange = false;
    lastNote         = nullptr;
    before.clear();
}

void DirectSizeGesture::begin(void* m)
{
    clear();
    manip = m;
}

void DirectSizeGesture::sawEdit(bool anyModified, void* note)
{
    if (!anyModified) return;
    sawRealCmdChange = true;
    lastNote         = note;
}

DirectSizeCommit decideDirectSizeCommit(bool ok, bool committing, bool owner, bool hasBefore, bool sawRealCmdChange)
{
    if (!ok || !committing || !owner) return DirectSizeCommit::None;
    if (hasBefore) return DirectSizeCommit::CompareSnapshots;
    return sawRealCmdChange ? DirectSizeCommit::HintNote : DirectSizeCommit::None;
}

bool directSizeIsCommitting(bool hasMacroCmd, uint8_t cancelled)
{
    return hasMacroCmd && cancelled == 0;
}

bool UndoScope::enter()
{
    const bool outermost = (depth_ == 0);
    if (outermost) snapshots_.clear();
    ++depth_;
    return outermost;
}

std::vector<std::vector<uint64_t>> UndoScope::leave()
{
    std::vector<std::vector<uint64_t>> arm;
    if (depth_ > 0) --depth_;
    if (depth_ == 0) {
        for (auto& entry : snapshots_) {
            if (!entry.second.empty()) arm.push_back(std::move(entry.second));
        }
        snapshots_.clear();
    }
    return arm;
}

void UndoScope::recordViewerSelection(uintptr_t viewerKey, std::vector<uint64_t> ids)
{
    for (auto& entry : snapshots_) {
        if (entry.first == viewerKey) {
            entry.second = std::move(ids);
            return;
        }
    }
    snapshots_.emplace_back(viewerKey, std::move(ids));
}

GhostKey makeGhostKey(double snapped, int32_t displayedPitch, int32_t lockedStoredPitch, bool cuantifyOn, uint64_t templateSeq,
                      int32_t snapIdx, bool templateVelocity, int32_t toolbarVelocity, uintptr_t ctxKey, double stockLen,
                      std::vector<int32_t> groupPitches)
{
    GhostKey key;
    key.snapped   = snapped;
    key.pitch     = lockedStoredPitch != kNoAnchorPitch ? lockedStoredPitch : displayedPitch;
    key.tplSeq    = cuantifyOn ? templateSeq : 0;
    key.snapIdx   = snapIdx;
    key.velBits   = (templateVelocity ? 0x10000 : 0) | clampVelocity(toolbarVelocity);
    key.ctxKey    = ctxKey;
    key.pitchLock = lockedStoredPitch != kNoAnchorPitch;
    key.stockLen  = stockLen;
    key.groupPitches = std::move(groupPitches);
    return key;
}

const char* const kHoverNoteExpression  = "Note Expression layer active";
const char* const kHoverToolNoInsert    = "a click would not insert (tool / Alt)";
const char* const kHoverOverNote        = "pointer is over a note";
const char* const kHoverNoScratchNote   = "scratch note unavailable";
const char* const kHoverNoTimeScale     = "no time scale";
const char* const kHoverNoTimeAtPointer = "no time at pointer";
const char* const kHoverBeforeStart     = "before project start";
const char* const kHoverNoEditContext   = "no edit context";
const char* const kHoverNoStockLength   = "no stock insert length (no active part, or another time base)";

HoverVerdict hoverEarlyGate(bool ghostSetting, bool ghostOtherValues, bool snapIsCuantify, bool insideMouseDown, bool mouseButtonDown)
{
    using Kind = HoverVerdict::Kind;
    if (!ghostSetting) return { Kind::Hide, "setting off" };
    if (!ghostAllowedForSnap(true, ghostOtherValues, snapIsCuantify)) return { Kind::Hide, "Length Quantize is not Cuantify" };
    if (insideMouseDown) return { Kind::Ignore, nullptr };
    if (mouseButtonDown) return { Kind::Hide, "mouse button down" };
    return {};
}

bool hoverTimeUsable(double time)
{
    return time >= 0.0;
}

bool hoverStillFresh(bool haveHover, bool gotCursor, int32_t curX, int32_t curY, int32_t savedX, int32_t savedY)
{
    return haveHover && gotCursor && curX == savedX && curY == savedY;
}

bool isAltKeyEvent(const int16_t* keyEvent)
{
    return keyEvent && keyEvent[0] == 0 && static_cast<uint8_t>(keyEvent[1]) == kVkeySteinbergAlt;
}

PxRect ghostBorderFrame(const PxRect& note)
{
    PxRect f = note;
    if (f.r - f.l < 3) {
        f.l -= kThinNoteBorderPad;
        f.r += kThinNoteBorderPad;
    }
    return f;
}

bool noteNameShown(const PxRect& note, float fontSize)
{
    return fontSize > 0.0f && note.r - note.l > kNoteNameMinWidth && fontSize < static_cast<float>(note.b - note.t);
}

PxRect noteNameRect(const PxRect& note)
{
    PxRect r = note;
    r.l += kNoteNamePadLeft;
    return r;
}

bool noteNameClip(const PxRect& note, const PxRect& currentClip, PxRect& out)
{
    const PxRect in = inflateRect(note, -kNoteNameClipInset);
    out.l = std::max(in.l, currentClip.l);
    out.t = std::max(in.t, currentClip.t);
    out.r = std::min(in.r, currentClip.r);
    out.b = std::min(in.b, currentClip.b);
    return out.l < out.r && out.t < out.b;
}

bool blackTextOn(const uint16_t rgb[3])
{
    return (0.299 * rgb[0] + 0.587 * rgb[1] + 0.114 * rgb[2]) / 65536.0 > 0.55;
}

PxRect lockChip(const PxRect& anchor, int spot)
{
    const int32_t rowH = anchor.b - anchor.t;
    int32_t s = std::clamp(rowH, kLockChipMinPx, kLockChipMaxPx);
    if ((s & 1) == 0) --s;                               // odd: the padlock is centred on a pixel column
    PxRect c;
    c.l = anchor.l + kLockChipGapPx;
    c.t = anchor.t + (rowH - s) / 2;
    switch (spot) {
    case 1:  c.t = anchor.b + kLockChipGapPx;     break; // below
    case 2:  c.t = anchor.t - kLockChipGapPx - s; break; // above
    case 3:  c.l = anchor.r + kLockChipGapPx;     break; // right
    default: c.l = anchor.l - kLockChipGapPx - s; break; // left
    }
    c.r = c.l + s;
    c.b = c.t + s;
    return c;
}

int lockSpot(const std::vector<PxRect>& ghostNotes, const PxRect& visible)
{
    for (int spot = 0; spot < kLockSpots && !ghostNotes.empty(); ++spot) {
        const PxRect c = lockChip(ghostNotes[0], spot);
        if (c.l < visible.l || c.t < visible.t || c.r > visible.r || c.b > visible.b) continue;
        if (std::any_of(ghostNotes.begin(), ghostNotes.end(), [&](const PxRect& n) { return rectsIntersect(c, n, 0); })) continue;
        return spot;
    }
    return -1;
}

LockMark lockMark(const PxRect& chip)
{
    LockMark m;
    m.chip = chip;
    const int32_t s = chip.r - chip.l;

    // 2 px from the chip's edge: the 1 px border and a free pixel.
    const int32_t g     = s - 4;                         // 7..13, odd
    const int32_t l     = m.chip.l + 2;
    const int32_t t     = m.chip.t + 2;
    const int32_t bodyT = t + g / 2;
    const int32_t bar   = g >= 11 ? 2 : 1;
    m.body   = { l, bodyT, l + g, t + g };
    m.bow[0] = { l + 1, t, l + 1 + bar, bodyT };
    m.bow[1] = { l + g - 1 - bar, t, l + g - 1, bodyT };
    m.bow[2] = { l + 1, t, l + g - 1, t + bar };
    return m;
}

bool ghostGeometryMatches(const PxRect& ours, const int32_t cubase[4])
{
    return ours.l == cubase[0] && ours.t == cubase[1] && ours.r == cubase[2] && ours.b == cubase[3];
}

} // namespace cuantify
