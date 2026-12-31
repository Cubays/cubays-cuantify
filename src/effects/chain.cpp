#include "chain.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace cuantify::fx {

namespace {

constexpr double kTiny = 1e-6;

struct OldSeg {
    RawNote note;
    double  end = 0.0;
};

// Keep synthetic notes free of overlap against kept real note segments without mutating real segments.
bool fitAgainstKeptReal(PostNote& n, const std::vector<OldSeg>& kept)
{
    for (size_t i = 0; i < kept.size(); ++i) {
        const OldSeg& o = kept[i];
        if (o.note.pitch != n.pitch || o.end <= n.start || o.end <= o.note.startTicks) continue;
        if (std::fabs(o.note.startTicks - n.start) < kSliver - kTiny) return false;
        if (o.note.startTicks > n.start) {
            n.end = (std::min)(n.end, o.note.startTicks);
        } else {
            if (o.end - n.start >= kSliver) return false;
            n.start = o.end;
            i = SIZE_MAX;
        }
    }
    return n.end - n.start >= kShortestNote - kTiny;
}

void normalizeSlotValues(const Effect& e, Values& values)
{
    if (values.size() != e.controls.size()) {
        Values fixed = initialValues(e);
        for (size_t i = 0; i < fixed.size() && i < values.size(); ++i) fixed[i] = validValue(e.controls[i], values[i]);
        values = std::move(fixed);
        return;
    }
    for (size_t i = 0; i < e.controls.size(); ++i) values[i] = validValue(e.controls[i], values[i]);
}

bool validRawNote(const RawNote& n)
{
    return std::isfinite(n.startTicks) && std::isfinite(n.lengthTicks) && n.lengthTicks > 0.0 && pitchInRange(n.pitch);
}

// Merge touching segments from the same real note so restored/unchanged ranges collapse cleanly.
void mergeSegments(std::vector<RawNote>& segs)
{
    if (segs.size() <= 1) return;
    std::sort(segs.begin(), segs.end(), [](const RawNote& a, const RawNote& b) {
        return a.startTicks != b.startTicks ? a.startTicks < b.startTicks : a.lengthTicks < b.lengthTicks;
    });
    size_t kept = 0;
    for (size_t i = 0; i < segs.size(); ++i) {
        if (kept > 0) {
            RawNote& prev = segs[kept - 1];
            const double prevEnd = prev.startTicks + prev.lengthTicks;
            const double curEnd = segs[i].startTicks + segs[i].lengthTicks;
            if (segs[i].startTicks <= prevEnd + kTiny) {
                prev.lengthTicks = (std::max)(prevEnd, curEnd) - prev.startTicks;
                continue;
            }
        }
        segs[kept++] = segs[i];
    }
    segs.resize(kept);
}

} // namespace

bool usesSequence(std::string_view effectId)
{
    return effectId == "chop" || effectId == "arp";
}

bool usesEnvelope(std::string_view effectId)
{
    return effectId == "velocity" || effectId == "warp" || effectId == "shape";
}

SlotState makeSlotState(std::string_view effectId)
{
    const Effect* e = findEffect(effectId);
    if (!e) e = effects().front();
    SlotState s;
    s.effectId = e->id;
    s.values = initialValues(*e);
    if (s.effectId == "chop") s.sequence = Sequence::make(false, s.values[0]);
    else if (s.effectId == "arp") s.sequence = Sequence::make(true, 0.0);
    return s;
}

bool anyChance(const ChainState& state)
{
    for (const SlotState& slot : state.slots) {
        if (slot.bypassed) continue;
        const Effect* e = findEffect(slot.effectId);
        if (e && e->chance) return true;
    }
    return false;
}

Result applyChain(const ChainState& state, const Input& in)
{
    Result final;
    const double origStart = in.box.start;
    if (!std::isfinite(origStart) || !std::isfinite(in.box.end) || in.box.end <= origStart) {
        final.end = std::isfinite(origStart) ? origStart : 0.0;
        return final;
    }
    const double origEnd = (std::min)(in.box.end, origStart + kLongestBox);
    double finalEnd = origEnd;
    final.end = origEnd;

    bool hasActive = false;
    for (const SlotState& slot : state.slots) {
        if (!slot.bypassed && findEffect(slot.effectId)) {
            hasActive = true;
            break;
        }
    }
    if (!hasActive) return final;

    // Index original real notes (non-zero id) and compute a safe synthetic id generator disjoint from all input ids.
    std::map<uint64_t, RawNote> origById;
    std::unordered_set<uint64_t> reservedIds;
    std::unordered_set<uint64_t> origSelected;
    for (uint64_t id : in.box.selected) origSelected.insert(id);

    uint64_t maxId = 0;
    for (const RawNote& n : in.notes) {
        if (n.id != 0) {
            origById[n.id] = n;
            reservedIds.insert(n.id);
            if (n.id > maxId) maxId = n.id;
        }
    }
    for (uint64_t id : in.box.selected) {
        if (id != 0) {
            reservedIds.insert(id);
            if (id > maxId) maxId = id;
        }
    }

    uint64_t nextSynthId = (maxId < UINT64_MAX) ? (maxId + 1) : 1;
    std::unordered_set<uint64_t> liveIds;
    for (const RawNote& n : in.notes) {
        if (n.id != 0) liveIds.insert(n.id);
    }
    const auto allocId = [&]() -> uint64_t {
        while (nextSynthId == 0 || reservedIds.count(nextSynthId) || liveIds.count(nextSynthId)) {
            ++nextSynthId;
            if (nextSynthId == 0) nextSynthId = 1;
        }
        const uint64_t id = nextSynthId++;
        liveIds.insert(id);
        return id;
    };

    // Working copy: harmony (Chord Track + other parts) stays completely unmodified across all slots.
    Input cur = in;
    cur.box.end = finalEnd;
    cur.sequence = nullptr;
    cur.envelope = nullptr;

    // Map live trackId -> original realId (0 = synthetic).
    std::unordered_map<uint64_t, uint64_t> origin;
    // Track pre-box synthetic ornaments so they survive untouched across later slots and stay before box.start.
    std::unordered_map<uint64_t, double> ornamentLatest;
    for (const RawNote& n : cur.notes) {
        origin[n.id] = (n.id != 0 && origById.count(n.id)) ? n.id : 0;
    }

    bool anyMutated = false;
    const auto origInBox = [&](const RawNote& n) -> bool {
        if (in.box.onlySelected) return origSelected.count(n.id) != 0;
        const int32_t lo = (std::min)(in.box.low, in.box.high);
        const int32_t hi = (std::max)(in.box.low, in.box.high);
        return n.pitch >= lo && n.pitch <= hi;
    };

    for (const SlotState& slot : state.slots) {
        if (slot.bypassed) continue;
        const Effect* e = findEffect(slot.effectId);
        if (!e) continue;

        cur.box.end = finalEnd;
        cur.sequence = usesSequence(slot.effectId) ? &slot.sequence : nullptr;
        cur.envelope = usesEnvelope(slot.effectId) ? &slot.envelope : nullptr;

        Values vals = slot.values;
        normalizeSlotValues(*e, vals);

        const Result r = apply(*e, cur, vals, Feel{});
        // Empty result (no notes, no gone, no pieces) is a pass-through no-op.
        if (r.notes.empty() && r.gone.empty() && r.pieces.empty()) continue;
        anyMutated = true;

        const double prevEnd = finalEnd;
        finalEnd = (std::min)(finalEnd, r.end);

        std::unordered_set<uint64_t> goneSet(r.gone.begin(), r.gone.end());
        std::unordered_set<uint64_t> selectedSet(cur.box.selected.begin(), cur.box.selected.end());

        struct PieceBase {
            RawNote  note;
            uint64_t origRealId = 0;
            bool     wasSelected = false;
            bool     hasOrnLatest = false;
            double   ornLatest = 0.0;
        };
        std::unordered_map<uint64_t, PieceBase> pieceBase;
        for (const Piece& p : r.pieces) {
            if (pieceBase.count(p.id)) continue;
            const auto it = std::find_if(cur.notes.begin(), cur.notes.end(), [&](const RawNote& n) { return n.id == p.id; });
            if (it == cur.notes.end()) continue;
            PieceBase b;
            b.note = *it;
            if (const auto oit = origin.find(p.id); oit != origin.end()) b.origRealId = oit->second;
            b.wasSelected = selectedSet.count(p.id) != 0;
            if (const auto lit = ornamentLatest.find(p.id); lit != ornamentLatest.end()) {
                b.hasOrnLatest = true;
                b.ornLatest = lit->second;
            }
            pieceBase[p.id] = b;
        }

        // Remove gone notes and replaced piece originals from cur.notes / selected / maps.
        std::erase_if(cur.notes, [&](const RawNote& n) {
            if (goneSet.count(n.id) || pieceBase.count(n.id)) {
                liveIds.erase(n.id);
                return true;
            }
            return false;
        });
        for (uint64_t id : goneSet) {
            origin.erase(id);
            ornamentLatest.erase(id);
            selectedSet.erase(id);
        }
        for (const auto& [id, _] : pieceBase) {
            origin.erase(id);
            ornamentLatest.erase(id);
            selectedSet.erase(id);
        }

        // Re-insert surviving pieces keeping their original realId association.
        for (const Piece& p : r.pieces) {
            const auto bit = pieceBase.find(p.id);
            if (bit == pieceBase.end()) continue;
            const PieceBase& b = bit->second;
            uint64_t trackId = 0;
            if (!p.copy && p.id != 0 && !liveIds.count(p.id)) {
                trackId = p.id;
                liveIds.insert(trackId);
            } else {
                trackId = allocId();
            }
            cur.notes.push_back({ p.start, p.length, b.note.pitch, b.note.velocity, trackId });
            origin[trackId] = b.origRealId;
            if (b.hasOrnLatest) ornamentLatest[trackId] = b.ornLatest;
            if (b.wasSelected && p.start < finalEnd && p.start + p.length > origStart) {
                selectedSet.insert(trackId);
            }
        }

        // Insert newly emitted notes as synthetic (origin == 0).
        for (const RawNote& n : r.notes) {
            const uint64_t trackId = allocId();
            cur.notes.push_back({ n.startTicks, n.lengthTicks, n.pitch, n.velocity, trackId });
            origin[trackId] = 0;
            if (n.startTicks < origStart) {
                // Guard pre-box ornament: keep it outside selected and bounded before origStart.
                ornamentLatest[trackId] = (std::min)(finalEnd, (std::max)(origStart, n.startTicks + n.lengthTicks));
            } else if (cur.box.onlySelected) {
                selectedSet.insert(trackId);
            }
        }

        // If a later slot hit the 256-note limit earlier than previous slots, restore original real notes past finalEnd
        // so nothing past finalEnd is dropped or left as a hole.
        if (finalEnd < prevEnd - kTiny) {
            std::erase_if(cur.notes, [&](const RawNote& n) {
                const bool isOrn = ornamentLatest.count(n.id) != 0;
                if (isOrn && ornamentLatest[n.id] > finalEnd - kTiny) {
                    liveIds.erase(n.id);
                    origin.erase(n.id);
                    ornamentLatest.erase(n.id);
                    selectedSet.erase(n.id);
                    return true;
                }
                if (n.startTicks >= finalEnd - kShortestNote) {
                    if (origin[n.id] == 0 || origInBox(n)) {
                        liveIds.erase(n.id);
                        origin.erase(n.id);
                        ornamentLatest.erase(n.id);
                        selectedSet.erase(n.id);
                        return true;
                    }
                }
                return false;
            });
            for (RawNote& n : cur.notes) {
                if (n.startTicks < finalEnd && n.startTicks + n.lengthTicks > finalEnd) {
                    if (origin[n.id] == 0 || origInBox(n)) {
                        n.lengthTicks = finalEnd - n.startTicks;
                    }
                }
            }
            for (const auto& [realId, orig] : origById) {
                if (!validRawNote(orig) || !origInBox(orig)) continue;
                const double oEnd = orig.startTicks + orig.lengthTicks;
                if (oEnd <= finalEnd + kTiny) continue;
                const double segStart = (std::max)(orig.startTicks, finalEnd);
                const double segLen = oEnd - segStart;
                if (segLen < kShortestNote - kTiny) continue;
                // Only add if not already covered by a surviving piece of this realId.
                const bool covered = std::any_of(cur.notes.begin(), cur.notes.end(), [&](const RawNote& x) {
                    return origin[x.id] == realId && x.startTicks <= segStart + kTiny && x.startTicks + x.lengthTicks >= oEnd - kTiny;
                });
                if (!covered) {
                    const uint64_t trackId = allocId();
                    cur.notes.push_back({ segStart, segLen, orig.pitch, orig.velocity, trackId });
                    origin[trackId] = realId;
                }
            }
        }

        cur.box.selected.assign(selectedSet.begin(), selectedSet.end());
        std::sort(cur.box.selected.begin(), cur.box.selected.end());
    }

    if (!anyMutated) return final;

    // Partition surviving notes into real-origin segments and synthetic notes.
    std::map<uint64_t, std::vector<RawNote>> survivingByReal;
    std::vector<PostNote> synthPost;
    for (const RawNote& n : cur.notes) {
        const auto oit = origin.find(n.id);
        const uint64_t origRealId = (oit != origin.end()) ? oit->second : 0;
        if (origRealId != 0) {
            survivingByReal[origRealId].push_back(n);
        } else {
            const bool before = n.startTicks < origStart;
            double latest = finalEnd;
            if (before) {
                const auto lit = ornamentLatest.find(n.id);
                const double cap = lit != ornamentLatest.end() ? lit->second : (std::max)(origStart, n.startTicks + n.lengthTicks);
                latest = (std::min)(finalEnd, cap);
            }
            const double start = (std::fabs(n.startTicks - origStart) <= kTiny) ? origStart : n.startTicks;
            if (start > latest - kShortestNote) continue;
            const double end = std::clamp(start + n.lengthTicks, start + kShortestNote, latest);
            synthPost.push_back({ start, end, n.pitch, static_cast<double>(n.velocity), latest, before });
        }
    }

    if (synthPost.empty()) return final;

    // Diff surviving real notes against original in.notes.
    std::vector<OldSeg> keptReal;
    for (const auto& [realId, orig] : origById) {
        if (!validRawNote(orig)) continue;
        auto it = survivingByReal.find(realId);
        if (it == survivingByReal.end() || it->second.empty()) {
            final.gone.push_back(realId);
            continue;
        }
        std::vector<RawNote>& segs = it->second;
        mergeSegments(segs);
        const double origLen = orig.lengthTicks;
        if (segs.size() == 1 && std::fabs(segs[0].startTicks - orig.startTicks) < kTiny && std::fabs(segs[0].lengthTicks - origLen) < kTiny) {
            keptReal.push_back({ orig, orig.startTicks + orig.lengthTicks });
            continue;
        }
        bool emittedFirst = false;
        for (const RawNote& seg : segs) {
            if (seg.lengthTicks < kSliver - kTiny) continue;
            final.pieces.push_back({ realId, seg.startTicks, seg.lengthTicks, emittedFirst });
            emittedFirst = true;
            keptReal.push_back({ { seg.startTicks, seg.lengthTicks, orig.pitch, orig.velocity, realId }, seg.startTicks + seg.lengthTicks });
        }
        if (!emittedFirst) {
            final.gone.push_back(realId);
        }
    }

    // Apply global Feel ONCE at the very end, safety-check against kept real notes, then merge & trim overlaps.
    Feel feel = state.feel;
    for (size_t i = 0; i < 3; ++i) feel.at(i) = validValue(kFeel[i], feel.at(i));
    std::stable_sort(synthPost.begin(), synthPost.end(), [](const PostNote& a, const PostNote& b) {
        return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
    });
    humanizeNotes(synthPost, origStart, in, feel);

    std::vector<PostNote> fitted;
    fitted.reserve(synthPost.size());
    for (PostNote& n : synthPost) {
        if (fitAgainstKeptReal(n, keptReal)) fitted.push_back(n);
    }
    mergeAndTrimPitch(fitted);

    if (fitted.empty()) return Result{ {}, {}, {}, origEnd };

    final.end = finalEnd;
    for (const PostNote& n : fitted) {
        if (n.end - n.start < kShortestNote - kTiny) continue;
        final.notes.push_back({ n.start, n.end - n.start, n.pitch, clampVelocity(static_cast<int32_t>(std::lround(n.velocity))), 0 });
    }
    if (final.notes.empty()) return Result{ {}, {}, {}, origEnd };
    return final;
}

} // namespace cuantify::fx
