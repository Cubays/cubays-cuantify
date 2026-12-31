#include "effect.h"

#include <algorithm>
#include <cmath>

namespace cuantify::fx {
namespace {

constexpr Control kControls[] = {
    number("pulses", "Pulses", 1, 128, 1, 5, ""),
    number("steps", "Steps", 2, 128, 1, 16, ""),
    number("rotate", "Rotate", -127, 127, 1, 0, ""),
    number("gate", "Gate", 10, 100, 5, 75, "%"),
};

void run(const Scene& s, const Values& v, NewNotes& out)
{
    Sequence seq;
    seq.length = int(v[1]);
    seq.distribute((std::min)(int(v[0]), seq.length));
    int i = (128 * seq.length - int(v[2])) % seq.length;
    for (const auto& step : s.steps(120)) {
        if (!seq.at(i++).note) continue;
        if (s.source() == Source::Scale) {
            if (!out.add({step.start, 1.2*v[3], s.rows(step.start).front(), step.onBeat ? 104.0 : 72.0})) return;
        } else for (const auto& n : s.chordAt(step.start, 120))
            if (!out.add({step.start, 1.2*v[3], n.pitch, n.velocity * (step.onBeat ? 1.09 : 0.75)})) return;
    }
}

} // namespace

extern const Effect kRhythm = { "rhythm", "Rhythm", "drum2Icon", Takes::Notes, false, kControls, 0, run };

} // namespace cuantify::fx
