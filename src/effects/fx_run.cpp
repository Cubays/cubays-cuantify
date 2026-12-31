// Run: a quick line over the rows of the box, or from one of its two notes to the other.

#include "effect.h"
#include "effects.h"

#include <algorithm>
#include <cmath>

namespace cuantify::fx {

namespace {

// Fill = every row once; it has the place of the 1/4 in kRateTicks.
constexpr const char* kRates[] = { "Fill", "1/8", "1/8T", "1/16", "1/16T", "1/32" };
constexpr const char* kDirections[] = { "Up", "Down", "Up / Down" };
enum { kFill };
enum { kUp, kDown, kUpDown };

constexpr double kClosest = 30.0;                       // Fill leaves rows out rather than going faster than this on average

// Two notes one after the other on different pitches.
bool isPair(const Scene& s)
{
    const std::vector<BoxNote>& n = s.notes();
    return n.size() == 2 && n[1].start - n[0].start >= kClosest && n[0].pitch != n[1].pitch;
}
bool directionIsFree(const Scene& s) { return !isPair(s); }

std::string readCurve(double v)
{
    if (v == 0.0) return "Even";
    return (v > 0.0 ? "Faster " : "Slower ") + std::to_string(std::abs(static_cast<int32_t>(v)));
}

constexpr const char* kSources[] = { "Scale", "Chromatic", "Chord" };
enum { kRate, kDirection, kCurve, kGate, kFrom, kTo, kSource, kCount, kStride };
constexpr Control kControls[] = {
    choice("rate", "Rate", kRates, kFill),
    choice("direction", "Direction", kDirections, kUp, directionIsFree),
    number("curve", "Accel", -100, 100, 10, 0, "", readCurve),
    number("gate", "Gate", 5, 100, 5, 85, "%"),
    number("from", "Start vel", 1, 127, 1, 70, ""),
    number("to", "End vel", 1, 127, 1, 104, ""),
    choice("source", "Notes", kSources, 0),
    number("count", "Notes out", 0, 64, 1, 0, "", [](double n){ return n ? std::to_string(int(n)) : std::string("Auto"); }),
    number("stride", "Stride", 1, 5, 1, 1, ""),
};

void run(const Scene& s, const Values& v, NewNotes& out)
{
    const int32_t rate = static_cast<int32_t>(v[kRate]), direction = static_cast<int32_t>(v[kDirection]);
    const bool pair = isPair(s), fill = rate == kFill && !v[kCount];
    const double from = pair ? s.notes()[0].start : s.start(), to = pair ? s.notes()[1].start : s.end();
    // Use the sounding accompaniment for a pair, and the selected chord otherwise.
    unsigned tones = 0;
    if (v[kSource] == 2) {
        if (!pair) for (const auto& n : s.notes())
            if (n.start <= from + kSliver) tones |= 1u << (n.pitch % kOctave);
        if (!tones) for (const auto& n : s.accompaniment())
            if (n.start <= from + kSliver && n.end() > from) tones |= 1u << (n.pitch % kOctave);
    }
    const auto eligible = [&](int p) {
        if (tones) return (tones & (1u << (p % kOctave))) != 0;
        return v[kSource] == 1 || s.inScale(from, p) == p;
    };
    std::vector<int32_t> path;
    if (pair) {                                         // without the second note, which is there already
        const int32_t a = s.notes()[0].pitch, b = s.notes()[1].pitch;
        path.push_back(a);
        for (int32_t p = a + (a < b ? 1 : -1); p != b; p += a < b ? 1 : -1) if (eligible(p)) path.push_back(p);
    } else {
        for (int p = s.low(); p <= s.high(); ++p) if (eligible(p)) path.push_back(p);
        if (path.empty()) path = s.rows(from);
        if (direction == kDown) std::reverse(path.begin(), path.end());
        if (direction == kUpDown) {
            const std::vector<int32_t> up = path;       // round and round: the lowest row once; Fill ends on it
            for (size_t i = up.size() - 1; i-- > (fill ? 0u : 1u);) path.push_back(up[i]);
        }
    }
    if (v[kStride] > 1) {
        size_t keep = 0;
        for (size_t i = 0; i < path.size(); i += static_cast<size_t>(v[kStride])) path[keep++] = path[i];
        path.resize(keep);
    }
    const size_t size = path.size();
    const size_t most = static_cast<size_t>((std::max)(1.0, (to - from) / kClosest));
    const size_t count = v[kCount] ? (std::min)(most, static_cast<size_t>(v[kCount]) + (pair ? 1 : 0))
                              : fill ? (std::min)(size, most)
                              : static_cast<size_t>((std::max)(1.0, std::round((to - from) / kRateTicks[rate])));
    const double bend = std::exp2(-v[kCurve] / 60.0);
    const auto time = [&](size_t i) { return from + std::pow(static_cast<double>(i) / count, bend) * (to - from); };
    for (size_t i = pair ? 1 : 0; i < count; ++i) {     // of two notes the first is there already too
        const double start = time(i);
        const int32_t row = path[fill || (pair && v[kCount]) ? i * size / count : i % size];
        const double velocity = std::lerp(v[kFrom], v[kTo], static_cast<double>(i - (pair ? 1 : 0)) / (std::max)(size_t{1}, count - (pair ? 2 : 1)));
        if (!out.add({ start, (time(i + 1) - start) * v[kGate] / 100.0, tones || v[kSource] == 1 ? row : s.inScale(start, row), velocity })) return;
    }
}

} // namespace

extern const Effect kRun = { "run", "Run", "scalesIcon", Takes::Nothing, false, kControls, kRate, run };

} // namespace cuantify::fx
