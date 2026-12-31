#include "effect.h"

#include <algorithm>
#include <cmath>

namespace cuantify::fx {
namespace {

constexpr const char* kVoices[] = { "3rd below", "3rd above", "6th below", "6th above", "Octave down" };
constexpr const char* kGuide[] = { "Chord", "Interval" };
constexpr const char* kTargets[] = { "All", "On beat", "Long" };
constexpr Control kControls[] = {
    choice("voice", "Voice", kVoices, 0),
    choice("guide", "Guide", kGuide, 0),
    number("level", "Velocity", 20, 110, 5, 80, "%"),
    choice("hits", "Target", kTargets, 0),
};

void run(const Scene& s, const Values& v, NewNotes& out)
{
    constexpr int intervals[] = {-2, 2, -5, 5, -7};
    const int delta = intervals[int(v[0])];
    for (const auto& n : s.notes()) {
        if ((v[3] == 1 && std::abs(std::remainder(n.start,480.0)) > 1) || (v[3] == 2 && n.length < 240)) continue;
        int p = s.stepped(n.start, n.pitch, delta);
        if (!v[1] && delta != -7) {
            bool tones[12]{};
            int count = 0;
            for (const auto& m : s.accompaniment()) {
                if (m.start <= n.start && n.start < m.end() && !tones[m.pitch%12]) {
                    tones[m.pitch%12] = true;
                    ++count;
                }
            }
            if (count >= 2) for (int d : {0,-1,1,-2,2,-3,3,-4,4}) {
                const int q = p+d;
                if (q >= 0 && q <= 127 && tones[q%12] && (q-n.pitch)*delta > 0) { p=q; break; }
            }
        }
        if (!out.add({n.start, n.length, p, n.velocity*v[2]/100})) return;
    }
}

} // namespace

extern const Effect kHarmony = { "harmony", "Harmony", "chordsIcon", Takes::Layer, false, kControls, 0, run };

} // namespace cuantify::fx
