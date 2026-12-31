// Roll: every note again and again until the next one, evenly, faster and faster, or like a ball that is dropped.

#include "effect.h"
#include "effects.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace cuantify::fx {

namespace {

constexpr const char* kShapes[] = { "Even", "Ramp", "Ball" };
enum { kEven, kRamp, kBall };
constexpr const char* kLevels[] = { "Auto", "Flat", "Louder", "Softer", "Arch" };
enum { kAuto, kFlat, kLouder, kSofter, kArch };
constexpr const char* kRates[] = { "1/2", "1/4", "1/4T", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/32T", "1/64" };
constexpr double kTicks[] = { 960, 480, 320, 240, 160, 120, 80, 60, 40, 30 };

std::string signedText(double v) { return (v > 0.0 ? "+" : "") + std::to_string(std::lround(v)); }

constexpr const char* kFitNames[] = { "Natural", "Fill" };
enum { kRate, kShape, kLevel, kGate, kClimb, kAmount, kEnd, kDecay, kFit };
constexpr Control kControls[] = {
    choice("rate", "Rate", kRates, 3),
    choice("motion", "Motion", kShapes, kBall),
    choice("level", "Vel contour", kLevels, kAuto),
    number("gate", "Gate", 5, 100, 1, 75, "%"),
    number("climb", "Climb", -3, 3, 1, 0, "", signedText),
    number("amount", "Depth", 0, 100, 1, 65, "%"),
    choice("end", "End rate", kRates, 7),
    number("decay", "Decay", 0, 65, 1, 0, "%", [](double v) { return v ? std::to_string(std::lround(v)) + " %" : std::string("Auto"); }),
    choice("fit", "Bounce", kFitNames, 0),
};

constexpr int32_t kMostHits   = 128;                    // of one note
constexpr int32_t kClimbWraps = 8;                      // the climb begins again after so many hits

void run(const Scene& s, const Values& v, NewNotes& out)
{
    const double rate = kTicks[static_cast<size_t>(v[kRate])], end = kTicks[static_cast<size_t>(v[kEnd])];
    const int32_t shape = static_cast<int32_t>(v[kShape]), climb = static_cast<int32_t>(v[kClimb]);
    std::vector<Group> groups = s.groups();
    if (groups.empty()) groups.push_back({ s.start(), s.end(), { { s.start(), s.end() - s.start(), s.rows(s.start()).front() } } });
    for (const Group& g : groups) {
        const double span = g.end - g.start;
        if (span < kShortestNote) continue;
        const double calmer = v[kDecay] ? 1.0 - v[kDecay] / 100.0 : std::clamp(1.0 - rate / span, 0.5, 0.97);
        // Keep interval ratios when fitting a bounce. Rate is always the first interval.
        std::array<double, kMostHits + 1> times{};
        int count = 0;
        double ball = rate;
        while (count < kMostHits && times[count] <= span - kShortestNote) {
            const double gap = shape == kRamp ? std::lerp(rate, end, times[count] / span) : shape == kBall ? ball : rate;
            if (std::round(gap) < kShortestNote) break;
            times[count + 1] = (std::min)(span, times[count] + gap);
            ++count;
            ball *= calmer;
        }
        const double stretch = count && shape == kBall && v[kFit] ? span / times[count] : 1.0;
        for (int i = 0; i < count; ++i) {
            const double t = g.start + times[i] * stretch, gap = (times[i+1] - times[i]) * stretch;
            const double u = count > 1 ? double(i) / (count - 1) : 0;
            double loud = 1.0;
            switch (static_cast<int>(v[kLevel])) {
            case kAuto:
                if (shape == kEven) loud = i % 4 ? 0.82 : 1.0;
                if (shape == kBall) loud = 1.02 - 0.85 * times[i] / span;
                break;
            case kLouder: loud -= v[kAmount] / 100 * (1 - u); break;
            case kSofter: loud -= v[kAmount] / 100 * u; break;
            case kArch:   loud -= v[kAmount] / 100 * std::abs(2 * u - 1); break;
            default: break;
            }
            for (const BoxNote& n : g.notes) {
                const int32_t pitch = climb ? s.stepped(t, n.pitch, climb * (i % kClimbWraps)) : n.pitch;
                if (!out.add({ t, (std::min)(gap, g.end - t) * v[kGate] / 100.0, pitch, n.velocity * loud })) return;
            }
        }
    }
}

} // namespace

extern const Effect kRoll = { "roll", "Roll", "drum2Icon", Takes::Notes, false, kControls, kRate, run };

} // namespace cuantify::fx
