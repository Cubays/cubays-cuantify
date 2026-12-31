#include "effect.h"

#include <algorithm>
#include <cmath>

namespace cuantify::fx {
namespace {

constexpr const char* kForms[] = { "Rise", "Fall", "Arch", "Wave" };
constexpr Control kControls[] = {
    choice("form", "Curve", kForms, 2),
    choice("rate", "Rate", kRateNames, 1),
    number("density", "Density", 0, 100, 5, 95, "%"),
    number("jitter", "Drift", 0, 5, 1, 0, ""),
};

void run(const Scene& s, const Values& v, NewNotes& out)
{
    const double d = kRateTicks[int(v[1])];
    const auto steps = s.steps(d);
    for (uint32_t i = 0; i < steps.size(); ++i) {
        if (i && s.chance(i, 600)*100 >= v[2]) continue;
        const double x = steps.size() > 1 ? double(i)/(steps.size()-1) : 0;
        const double y = s.envelope() ? s.envelope()->value(v[0], x) : contour(v[0], x);
        const auto rows = s.rows(steps[i].start);
        const int k = int(std::lround(y*(rows.size()-1) + (2*s.chance(i, 601)-1)*v[3]));
        if (!out.add({steps[i].start, d*0.81, rows[std::clamp(k, 0, int(rows.size())-1)], i%4 ? 77.0 : 104.0})) return;
    }
}

} // namespace

extern const Effect kShape = { "shape", "Shape", "scalesIcon", Takes::Notes, true, kControls, 0, run };

} // namespace cuantify::fx
