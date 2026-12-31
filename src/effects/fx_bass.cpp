#include "effect.h"

#include <algorithm>
#include <cmath>

namespace cuantify::fx {
namespace {

constexpr const char* kStyles[] = { "Root", "Fifths", "Octave jump", "Passing" };
constexpr Control kControls[] = {
    choice("style", "Style", kStyles, 3),
    choice("rate", "Rate", kRateNames, 1),
    number("gate", "Gate", 15, 100, 5, 75, "%"),
    number("accent", "Accent", 0, 60, 5, 30, "%"),
};

int root(const Scene& s, double t)
{
    bool tones[12]{};
    int low = 128;
    for (const auto& n : s.notes().empty() ? s.accompaniment() : s.notes()) {
        if (t < n.start || t >= n.end()) continue;
        low = (std::min)(n.pitch, low);
        tones[n.pitch%12] = true;
    }
    if (low == 128) return -1;
    for (int i = low; i < low+12; ++i)
        if (tones[i%12] && (tones[(i+3)%12] || tones[(i+4)%12]) && tones[(i+7)%12]) return 48+i%12;
    return 48+low%12;
}

void run(const Scene& s, const Values& v, NewNotes& out)
{
    const double d = kRateTicks[int(v[1])];
    int lowest = 128;
    for (const auto& n : s.notes()) lowest = (std::min)(lowest,n.pitch);
    for (const auto& step : s.steps(d)) {
        int p = root(s, step.start);
        if (p < 0) continue;
        // Place the whole figure together so the upper octave never folds onto its root.
        const int headroom = v[0] == 2 ? 12 : v[0] == 1 ? 7 : 0;
        if (s.source() == Source::Box)
            while (p + headroom >= lowest && p >= 12) p -= 12;
        if (v[0] == 1 && step.index%2) p += 7;
        if (v[0] == 2 && step.index%2) p += 12;
        if (v[0] == 3) {
            const int next = root(s, step.start+d);
            if (next >= 0 && next != p) p = s.stepped(step.start, next, p < next ? -1 : 1);
            else if (step.index%4 == 2) p += 7;
        }
        if (s.source() == Source::Box) {
            // A passing tone approaching a different root may still need another octave.
            while (p >= lowest && p >= 12) p -= 12;
            if (p >= lowest) continue;
        } else {
            while (p > s.high()) p -= 12;
            while (p < s.low()) p += 12;
            if (p > s.high()) continue;
        }
        if (!out.add({step.start, d*v[2]/100, p, 100-(step.onBeat ? 0 : v[3])})) return;
    }
}

} // namespace

extern const Effect kBass = { "bass", "Bass", "eigthNoteIcon", Takes::Layer, false, kControls, 0, run };

} // namespace cuantify::fx
