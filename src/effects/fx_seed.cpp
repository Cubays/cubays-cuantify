#include "effect.h"

#include <algorithm>
#include <cmath>

namespace cuantify::fx {
namespace {

constexpr Control kControls[] = {
    number("density", "Density", 0, 100, 5, 40, "%"),
    choice("rate", "Rate", kRateNames, kRate16),
    number("voices", "Voices", 1, 4, 1, 1, ""),
    number("spread", "Vel spread", 0, 50, 1, 25, ""),
};

void run(const Scene& s, const Values& v, NewNotes& out)
{
    const double d = kRateTicks[int(v[1])];
    uint32_t i = 0;
    for (const auto& step : s.steps(d)) {
        if (++i > 1 && s.chance(i, 501)*100 >= v[0]) continue;
        auto rows = s.rows(step.start);
        const int count = (std::min)(int(rows.size()), 1 + int(s.chance(i, 502)*v[2]));
        for (int j = 0; j < count; ++j) {
            const int k = (std::min)(int(rows.size())-1, int(s.chance(i, 503+j)*rows.size()));
            if (!out.add({step.start, d*(0.35 + 0.63*s.chance(i, 510+j)), rows[k], 84+(2*s.chance(i, 520+j)-1)*v[3]})) return;
            rows.erase(rows.begin()+k);
        }
    }
}

} // namespace

extern const Effect kSeed = { "seed", "Seed", "randomIcon", Takes::Notes, true, kControls, 0, run };

} // namespace cuantify::fx
