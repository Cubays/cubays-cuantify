// Ornament: quick notes before every note, or a trill on it. Of a chord the top note carries them.

#include "effect.h"

#include <algorithm>
#include <cmath>

namespace cuantify::fx {

namespace {

constexpr const char* kKinds[] = { "Upper", "Octave", "Trill" };
enum { kUpper, kOctaveUp, kTrill };

constexpr const char* kQuickNames[] = { "1/16", "1/16T", "1/32", "1/64" };
constexpr double      kQuickTicks[] = { 120.0, 80.0, 60.0, 30.0 };

constexpr const char* kTargets[] = { "All", "Phrases", "Long", "On beat" };
enum { kKind, kCount, kSpeed, kTarget };
constexpr Control kControls[] = {
    choice("kind", "Kind", kKinds, kUpper),
    number("count", "Count", 1, 6, 1, 2, ""),
    choice("speed", "Rate", kQuickNames, 2),
    choice("target", "Target", kTargets, 1),
};

void run(const Scene& s, const Values& v, NewNotes& out)
{
    const int32_t kind = static_cast<int32_t>(v[kKind]), count = static_cast<int32_t>(v[kCount]);
    const double  quick = kQuickTicks[static_cast<size_t>(v[kSpeed])];

    std::vector<BoxNote> notes;
    for (const Group& g : s.groups()) {
        notes.push_back(*std::max_element(g.notes.begin(), g.notes.end(), [](const BoxNote& a, const BoxNote& b) { return a.pitch < b.pitch; }));
    }
    if (notes.empty()) {                                // a note on every beat to stand before
        for (const Step& x : s.steps(kPpq)) {
            notes.push_back({ x.start, x.end - x.start, s.rows(x.start).front() });
            if (!out.add({ x.start, x.end - x.start, notes.back().pitch, static_cast<double>(notes.back().velocity) })) return;
        }
    }
    double previousEnd = -kPpq;
    for (const BoxNote& n : notes) {
        const bool phrase = n.start >= previousEnd + kPpq / 2;
        previousEnd = (std::max)(previousEnd, n.end());
        if ((v[kTarget] == 1 && !phrase) || (v[kTarget] == 2 && n.length < kPpq / 2)
            || (v[kTarget] == 3 && std::abs(std::remainder(n.start - s.start(), kPpq)) >= 1)) continue;
        const bool inside = n.passing || n.start - s.first() < count * quick;       // it goes on from before the box, or there is no room
        for (int32_t i = 0; i < count; ++i) {
            const int32_t back = count - i;
            NewNote x;
            x.length = quick * 0.85;
            if (kind == kTrill) {
                x.start    = n.start + (n.passing ? 2 * i : 2 * i + 1) * quick;
                x.pitch    = s.stepped(n.start, n.pitch, 1);
                x.velocity = n.velocity * 0.8;
                if (x.start >= n.end()) break;
            } else {
                x.start    = inside ? n.start + i * quick : n.start - back * quick;
                x.pitch    = kind == kUpper ? s.stepped(n.start, n.pitch, back) : n.pitch + (inside || back % 2 ? kOctave : 0);
                x.velocity = n.velocity * (0.62 + 0.08 * i);
                if (!inside) x.leadsTo = n.start;
            }
            if (!out.add(x)) return;
        }
    }
}

} // namespace

extern const Effect kOrnament = { "ornament", "Ornament", "eigthNoteIcon", Takes::Nothing, false, kControls, kCount, run };

} // namespace cuantify::fx
