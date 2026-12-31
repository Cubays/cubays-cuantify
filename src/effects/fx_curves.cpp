// A shared envelope for local tempo and velocity. Normalize each cycle independently.
#include "effect.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace cuantify::fx {
namespace {
constexpr const char* kMotion[] = { "Faster", "Slower", "Arch", "Wave" };
constexpr const char* kDynamics[] = { "Rise", "Fall", "Arch", "Wave" };
constexpr const char* kPeriods[] = { "4 beats", "8 beats", "Range" };
constexpr const char* kEnds[] = { "Stretch", "Keep" };
constexpr Control kWarpParams[] = {
    choice("form", "Curve", kMotion, 0), choice("period", "Cycle", kPeriods, 0),
    number("amount", "Depth", 0, 100, 5, 65, "%"), choice("ends", "Duration", kEnds, 0)
};
constexpr Control kVelocityParams[] = {
    choice("form", "Curve", kDynamics, 2), choice("period", "Cycle", kPeriods, 0),
    number("amount", "Mix", 0, 100, 5, 90, "%"),
};
template<bool timing>
void run(const Scene& s, const Values& v, NewNotes& out)
{
    const double period = v[1] == 2 ? s.end() - s.start() : (v[1] + 1) * 4 * kPpq;
    const auto level = [&](double x) {
        return s.envelope() ? s.envelope()->value(v[0],x) : contour(v[0],x);
    };
    std::array<double, 65> sum{};
    if constexpr (timing) {
        for (size_t i = 0; i < 64; ++i)
            sum[i + 1] = sum[i] + std::exp2((0.5 - level(i / 63.0)) * v[2] / 25);
    }
    const auto map = [&](double t) {
        if (t >= s.end()) return s.end();
        const double a = s.start() + std::floor((t - s.start()) / period) * period;
        const double span = (std::min)(period, s.end() - a);
        const double x = std::clamp((t - a) / span, 0.0, 1.0);
        if constexpr (!timing) return level(x);
        const size_t i = (std::min)(size_t{63}, static_cast<size_t>(x * 64));
        return a + span * std::lerp(sum[i], sum[i + 1], x * 64 - i) / sum.back();
    };
    for (const BoxNote& n : s.notes()) {
        if constexpr (timing) {
            const double t = map(n.start);
            if (!out.add({ t, v[3] ? n.length : map(n.end()) - t, n.pitch, static_cast<double>(n.velocity) })) return;
        } else {
            const double vel = std::lerp(static_cast<double>(n.velocity), 30 + 94 * map(n.start), v[2] / 100);
            if (!out.add({ n.start, n.length, n.pitch, vel })) return;
        }
    }
}
} // namespace
extern const Effect kWarp = { "warp", "Time Warp", "tempoIcon", Takes::Notes, false, kWarpParams, 0, run<true> };
extern const Effect kVelocity = { "velocity", "Velocity", "velocityIcon", Takes::Notes, false, kVelocityParams, 0, run<false> };
} // namespace cuantify::fx
