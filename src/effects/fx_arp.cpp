// Arp: the notes of every chord one after the other.

#include "effect.h"

#include <algorithm>

namespace cuantify::fx {

namespace {

constexpr const char* kOrders[] = { "Up", "Down", "Up / Down", "Jump" };
enum { kUp, kDown, kUpDown, kJump };

constexpr const char* kRestart[] = { "Restart", "Continue" };
enum { kOrder, kRate, kOctaves, kGate, kRepeat, kReset, kAccent, kSwing, kChance };
constexpr Control kControls[] = {
    choice("order", "Order", kOrders, kUp),
    choice("rate", "Rate", kRateNames, kRate16),
    number("octaves", "Octaves", 1, 3, 1, 2, ""),
    number("gate", "Gate", 5, 100, 5, 80, "%"),
    number("repeat", "Repeat", 1, 8, 1, 1, ""),
    choice("restart", "Chord", kRestart, 0),
    number("accent", "Accent", 0, 100, 5, 30, "%"),
    number("swing", "Swing", 0, 70, 1, 0, "%"),
    number("chance", "Chance", 0, 100, 5, 100, "%"),
};

// The chord over the octaves, each pitch once. The rows of an empty box hold its octaves already.
std::vector<Voice> ladder(const Scene& s, const std::vector<Voice>& chord, int32_t octaves)
{
    std::vector<Voice> out;
    if (s.source() != Source::Box) {
        for (const Voice& n : chord) if (n.pitch < s.low() + kOctave * octaves) out.push_back(n);
        return out;
    }
    for (int32_t o = 0; o < octaves; ++o) {
        for (const Voice& n : chord) {
            const int32_t pitch = n.pitch + kOctave * o;
            if (pitch <= s.highest() && std::none_of(out.begin(), out.end(), [&](const Voice& x) { return x.pitch == pitch; })) {
                out.push_back({ pitch, n.velocity });
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const Voice& a, const Voice& b) { return a.pitch < b.pitch; });
    return out;
}

std::vector<Voice> inOrder(std::vector<Voice> up, int32_t order)
{
    std::vector<Voice> out = up;
    const size_t half = (up.size() + 1) / 2;
    switch (order) {
    case kDown:   std::reverse(out.begin(), out.end()); break;
    case kUpDown: for (size_t i = up.size(); i-- > 2;) out.push_back(up[i - 1]); break;
    case kJump:   for (size_t i = 0; i < up.size(); ++i) out[i] = up[i % 2 ? half + i / 2 : i / 2]; break;
    default:      break;
    }
    return out;
}

void run(const Scene& s, const Values& v, NewNotes& out)
{
    std::vector<int32_t> last;
    size_t i = 0;
    const Sequence* seq = s.sequence();
    auto steps = s.steps(kRateTicks[static_cast<size_t>(v[kRate])]);
    for (size_t j = 0; j < steps.size(); ++j) {
        Step& step = steps[j];
        if (step.index % 2) {
            step.start += (step.end - step.start) * v[kSwing] / 100;
            if (j) steps[j - 1].end = step.start;
        }
    }
    uint32_t slot = 0;
    for (const Step& step : steps) {
        const std::vector<Voice> chord = s.chordAt(step.start, step.end - step.start);
        std::vector<int32_t> pitches;
        for (const Voice& n : chord) pitches.push_back(n.pitch);
        if (pitches != last) {                          // a new chord begins at its first note
            last = pitches;
            if (!v[kReset]) i = 0;
        }
        const std::vector<Voice> line = inOrder(ladder(s, chord, static_cast<int32_t>(v[kOctaves])), static_cast<int32_t>(v[kOrder]));
        if (line.empty()) continue;
        const size_t k = i++ / static_cast<size_t>(v[kRepeat]);
        const Hit h = seq ? seq->at(k) : Hit{};
        if (s.chance(slot++, 401) * 100 >= v[kChance] || !h.note) continue;
        const Voice& n = line[(seq ? static_cast<size_t>(h.note - 1) : k) % line.size()];
        const double gain = (seq ? h.accent : step.onBeat) ? 1.0 + v[kAccent] / 750 : 1.0 - v[kAccent] * 0.006;
        const double gate = h.gate ? h.gate : v[kGate];
        const int count = std::clamp(static_cast<int>((step.end - step.start) / kMinDragNoteTicks), 1, h.divisions);
        const double d = (step.end - step.start) / count;
        for (int j = 0; j < count; ++j) {
            if (!out.add({ step.start + j * d, d * gate / 100.0, n.pitch + 12 * h.octave, n.velocity * gain * h.level / 100.0 })) return;
        }
    }
}

} // namespace

extern const Effect kArp = { "arp", "Arp", "chordsIcon", Takes::Notes, false, kControls, kRate, run };

} // namespace cuantify::fx
