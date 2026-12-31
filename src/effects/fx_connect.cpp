#include "effect.h"

#include <algorithm>
#include <cmath>

namespace cuantify::fx {
namespace {

constexpr const char* kPlacement[] = { "Even", "Late", "Early" };
constexpr Control kControls[] = {
    number("density", "Density", 0, 100, 5, 70, "%"),
    choice("rate", "Rate", kRateNames, kRate16),
    number("width", "Drift", 0, 5, 1, 1, ""),
    choice("where", "Placement", kPlacement, 0),
};

void run(const Scene& s, const Values& v, NewNotes& out)
{
    const auto line = s.groups();
    const double d = kRateTicks[int(v[1])];
    uint32_t i = 0;
    for (size_t g = 1; g < line.size(); ++g) {
        const auto& a = line[g-1].notes.back();
        const auto& b = line[g].notes.back();
        const int slots = int(std::floor((b.start-a.end())/d));
        for (int j = 0; j < slots; ++j) {
            const double t = b.start-(slots-j)*d, u = (j+1.0)/(slots+1.0);
            const double weight = v[3] == 1 ? u*1.5 : v[3] == 2 ? (1-u)*1.5 : 1;
            if (s.chance(++i, 700)*100 >= v[0]*weight) continue;
            const int p = s.inScale(t, int(std::lround(std::lerp(a.pitch, b.pitch, u)+(2*s.chance(i, 701)-1)*v[2])));
            if (!out.add({t, d*0.76, p, a.velocity*0.67+u*12})) return;
        }
    }
}

} // namespace

extern const Effect kConnect = { "connect", "Connect", "eigthNoteIcon", Takes::Layer, true, kControls, 0, run };

} // namespace cuantify::fx
