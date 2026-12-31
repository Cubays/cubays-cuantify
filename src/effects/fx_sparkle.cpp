// Sparkle: soft notes of the chord here and there above it. More density only adds; every other note stays where it is.

#include "effect.h"

#include <algorithm>
#include <cmath>

namespace cuantify::fx {

namespace {

constexpr const char* kRhythms[] = { "Free", "Offbeats", "Ends", "Gaps" };
enum { kDensity, kHeight, kRhythm };
constexpr Control kControls[] = {
    number("density", "Density", 5, 100, 5, 40, "%"),
    number("height", "Height", 0, 100, 5, 60, "%"),
    choice("rhythm", "Placement", kRhythms, 1),
};

constexpr double  kSlot = 120.0;                        // at most one in a 1/16
constexpr int32_t kRise = 23;                           // so far above the lowest place

enum : uint32_t { kThere, kWhere, kLoud, kLong, kLate };

void run(const Scene& s, const Values& v, NewNotes& out)
{
    int32_t low = s.low(), high = s.high();
    if (s.source() == Source::Box) {
        low = kMinPitch;
        for (const BoxNote& n : s.notes()) low = (std::max)(low, n.pitch + 1);
        high = (std::min)(low + kRise, kMaxPitch);
    }
    uint32_t slot = 0;
    for (double t = s.start(); t < s.end(); t += kSlot, ++slot) {
        if ((v[kRhythm] == 1 && slot % 4 != 2) || (v[kRhythm] == 2 && slot % 16 < 12)) continue;
        if (v[kRhythm] == 3 && std::any_of(s.notes().begin(), s.notes().end(), [t](const BoxNote& n) {
                return n.start < t + kSlot && n.end() > t;
            })) continue;
        if (s.chance(slot, kThere) * 100.0 >= v[kDensity]) continue;
        uint32_t classes = 0;
        for (const Voice& n : s.chordAt(t, kSlot)) classes |= 1u << n.pitch % kOctave;
        std::vector<int32_t> places;
        for (int32_t p = low; p <= high; ++p) if (classes >> p % kOctave & 1u) places.push_back(p);
        if (places.empty()) continue;                   // the notes are at the top of the keyboard
        const double last = static_cast<double>(places.size() - 1);
        const double at   = std::clamp(std::round((v[kHeight] / 100.0 + (s.chance(slot, kWhere) - 0.5) * 0.7) * last), 0.0, last);
        const double late = !v[kRhythm] && s.chance(slot, kLate) > 0.7 ? kSlot / 2.0 : 0.0;
        if (!out.add({ t + late, 40.0 + 60.0 * s.chance(slot, kLong), places[static_cast<size_t>(at)], 38.0 + 46.0 * s.chance(slot, kLoud) })) return;
    }
}

} // namespace

extern const Effect kSparkle = { "sparkle", "Sparkle", "starIcon", Takes::Nothing, true, kControls, kDensity, run };

} // namespace cuantify::fx
