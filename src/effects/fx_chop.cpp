// Chop: every chord of the box is struck again in a rhythm.

#include "effect.h"

#include <algorithm>
#include <cmath>

namespace cuantify::fx {

namespace {

constexpr double kLongest    = 480.0;                   // before a long rest a strike is no longer than this
constexpr size_t kMostVoices = 10;
constexpr size_t kMostFound  = 4;                       // of a chord that is not in the box itself

constexpr const char* kRhythms[] = {
    "1001001001001010", "1001001010010010", "1010101010101010", "0010001000100010",
    "1001000100101001", "1011011010110110", "0111011101110111", "1100110011001100",
};
constexpr int32_t kSteps = 16;

constexpr const char* kUnits[] = { "To next", "One step" };
enum { kRhythm, kGate, kAccent, kUnit, kRate, kChance, kSwing, kShift };
constexpr Control kControls[] = {
    pattern("rhythm", "Rhythm", kRhythms),
    number("gate", "Gate", 10, 100, 5, 70, "%"),
    number("accent", "Accent", 0, 100, 5, 45, "%"),
    choice("unit", "Max len", kUnits, 0),
    choice("rate", "Rate", kRateNames, kRate16),
    number("chance", "Chance", 0, 100, 5, 100, "%"),
    number("swing", "Swing", 0, 70, 1, 0, "%"),
    number("rotate", "Rotate", -64, 64, 1, 0, ""),
};

void run(const Scene& s, const Values& v, NewNotes& out)
{
    std::vector<Step> hits;
    std::vector<Hit> slots;
    const Sequence* seq = s.sequence();
    const double rate = kRateTicks[static_cast<size_t>(v[kRate])];
    const int length = seq ? std::clamp(seq->length, 1, Sequence::capacity) : kSteps;
    int index = 0;
    for (Step step : s.steps(rate)) {
        const int at = seq ? index : step.index;
        const int i = ((at - static_cast<int>(v[kShift])) % length + length) % length;
        ++index;
        if (s.chance(static_cast<uint32_t>(index), 400) * 100 >= v[kChance]) continue;
        Hit h;
        if (seq) h = seq->at(i);
        else {
            h.note = patternHit(v[kRhythm], i);
            h.accent = step.index == 0 || (step.onBeat && !patternHit(v[kRhythm], (i + kSteps - 1) % kSteps));
        }
        if (!h.note) continue;
        if (step.index % 2) step.start += (step.end - step.start) * v[kSwing] / 100;
        hits.push_back(step);
        slots.push_back(h);
    }
    for (size_t k = 0; k < hits.size(); ++k) {
        const Hit& h = slots[k];
        const double gate = h.gate ? h.gate : v[kGate];
        const double room = (k + 1 < hits.size() ? hits[k + 1].start : s.end()) - hits[k].start;
        std::vector<Voice> chord = s.chordAt(hits[k].start, rate);
        const size_t most = s.source() == Source::Box ? kMostVoices : kMostFound;
        if (chord.size() > most) chord.resize(most);
        for (const Voice& n : chord) {
            const double velocity = n.velocity * h.level / 100.0 * (h.accent ? 1.08 : 1.0 - v[kAccent] / 100.0 * 0.6);
            if (!out.add({ hits[k].start, (std::min)(room, v[kUnit] ? rate : kLongest) * gate / 100.0, n.pitch, velocity })) return;
        }
    }
}

} // namespace

extern const Effect kChop = { "chop", "Chop", "scissorsIcon", Takes::Chords, false, kControls, kRhythm, run };

} // namespace cuantify::fx
