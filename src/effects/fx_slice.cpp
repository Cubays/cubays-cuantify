// Transform the marked slices only. Leave notes crossing a slice boundary alone.
#include "effect.h"
#include "effects.h"
#include <algorithm>
#include <cmath>

namespace cuantify::fx {
namespace {
constexpr const char* kModes[] = { "Reverse", "Retrigger", "+12", "-12" };
constexpr const char* kSizes[] = { "1 beat", "2 beats", "4 beats" };
constexpr const char* kMasks[] = { "0001000100010001", "0000000100000001", "0000000000000001", "0101010101010101", "1010101010101010", "1111111111111111" };
constexpr Control kControls[] = {
    choice("mode", "Slice", kModes, 1), choice("size", "Width", kSizes, 0),
    pattern("mask", "Active", kMasks), number("count", "Hits", 2, 5, 1, 3, "")
};
void run(const Scene& s, const Values& v, NewNotes& out)
{
    const double span = kPpq * (1 << static_cast<int>(v[1]));
    for (const BoxNote& n : s.notes()) {
        const double i = std::floor((n.start - s.start()) / span);
        const double a = s.start() + i * span, b = (std::min)(a + span, s.end());
        const bool active = patternHit(v[2], static_cast<int>(std::fmod(i, 16))) && n.end() <= b;
        if (active && v[0] == 1) {
            const int count = std::clamp(static_cast<int>(std::floor(n.length / kShortestNote)), 1, static_cast<int>(v[3]));
            const double d = n.length / count;
            for (int j = 0; j < count; ++j) {
                if (!out.add({ n.start + j * d, d * 0.8, n.pitch, n.velocity * (1.0 - 0.45 * j / count) })) return;
            }
        } else {
            const double start = active && v[0] == 0 ? a + b - n.end() : n.start;
            int pitch = n.pitch;
            if (active && v[0] >= 2) pitch += v[0] == 2 ? 12 : -12;
            if (!out.add({ start, n.length, pitch < 0 || pitch > 127 ? n.pitch : pitch, static_cast<double>(n.velocity) })) return;
        }
    }
}
} // namespace
extern const Effect kSlice = { "slice", "Slice", "scissorsIcon", Takes::Notes, false, kControls, 0, run };
} // namespace cuantify::fx
