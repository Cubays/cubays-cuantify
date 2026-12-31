#include "effect.h"
#include "effects.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace cuantify::fx {

namespace {

constexpr double kTiny = 1e-6;

int32_t pitchClass(int32_t pitch) { return ((pitch % kOctave) + kOctave) % kOctave; }

bool usable(const RawNote& n)
{
    return std::isfinite(n.startTicks) && std::isfinite(n.lengthTicks) && n.lengthTicks > 0.0 && pitchInRange(n.pitch);
}

double noteEnd(const RawNote& n) { return n.startTicks + n.lengthTicks; }

bool byStart(const BoxNote& a, const BoxNote& b) { return a.start != b.start ? a.start < b.start : a.pitch < b.pitch; }

// Each pitch once, the louder one, from low to high.
void eachPitchOnce(std::vector<Voice>& v)
{
    std::sort(v.begin(), v.end(), [](const Voice& a, const Voice& b) {
        return a.pitch != b.pitch ? a.pitch < b.pitch : a.velocity > b.velocity;
    });
    v.erase(std::unique(v.begin(), v.end(), [](const Voice& a, const Voice& b) { return a.pitch == b.pitch; }), v.end());
}

uint64_t mix(uint64_t x)
{
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

} // namespace

double throwDice(uint32_t seed, uint64_t place, uint32_t throwNo)
{
    return static_cast<double>(mix(mix(mix(seed) ^ place) ^ throwNo) >> 11) * 0x1.0p-53;
}

double Metre::bar() const
{
    return count > 0 && unit > 0 ? kTicksPerBar * count / unit : kTicksPerBar;
}

double Metre::beat() const
{
    if (count <= 0 || unit <= 0) return kPpq;
    const double one = kTicksPerBar / unit;
    return unit >= 8 && count > 3 && count % 3 == 0 ? 3.0 * one : one;
}

Scene::Scene(const Input& in, bool chordsOnly) : in_(in)
{
    const Box& b = in.box;
    if (!std::isfinite(b.start) || !std::isfinite(b.end) || b.end <= b.start) return;
    start_ = b.start;
    end_   = (std::min)(b.end, b.start + kLongestBox);
    low_   = clampPitch((std::min)(b.low, b.high));
    high_  = clampPitch((std::max)(b.low, b.high));

    const auto cut = [&](const RawNote& n) {
        const double from = (std::max)(start_, n.startTicks);
        return BoxNote{ from, (std::min)(end_, noteEnd(n)) - from, n.pitch, clampVelocity(n.velocity), n.startTicks < start_ };
    };
    // A note that only touches the box with less than 1/64 (the end of the chord before) is not there.
    const auto there = [&](const RawNote& n) {
        return usable(n) && n.startTicks < end_ && noteEnd(n) > start_ &&
               (std::min)(end_, noteEnd(n)) - (std::max)(start_, n.startTicks) >= (std::min)(kSliver, n.lengthTicks) - kTiny;
    };
    const auto inBox = [&](const RawNote& n) {
        if (b.onlySelected) return std::find(b.selected.begin(), b.selected.end(), n.id) != b.selected.end();
        return n.pitch >= low_ && n.pitch <= high_;
    };
    struct Own { BoxNote note; uint64_t id; };
    std::vector<Own> own;
    for (const RawNote& n : in.notes) {
        if (!there(n)) continue;
        if (inBox(n)) own.push_back({ cut(n), n.id });
        else around_.push_back(cut(n));
    }
    for (const RawNote& n : in.harmony) {
        if (!there(n)) continue;
        auto guide = cut(n);
        guide.external = true;
        around_.push_back(guide);
    }
    std::sort(own.begin(), own.end(), [](const Own& x, const Own& y) { return byStart(x.note, y.note); });

    if (chordsOnly) {
        const auto inChord = [&](size_t i) {
            return (i > 0 && own[i].note.start - own[i - 1].note.start < kSliver) ||
                   (i + 1 < own.size() && own[i + 1].note.start - own[i].note.start < kSliver);
        };
        std::vector<Own> chords;
        for (size_t i = 0; i < own.size(); ++i) if (inChord(i)) chords.push_back(own[i]);
        if (!chords.empty()) {
            for (size_t i = 0; i < own.size(); ++i) if (!inChord(i)) around_.push_back(own[i].note);
            own.swap(chords);
        }
    }
    for (const Own& o : own) {
        notes_.push_back(o.note);
        taken_.push_back(o.id);
    }
    std::sort(around_.begin(), around_.end(), byStart);
    source_ = !notes_.empty() ? Source::Box : !around_.empty() ? Source::Around : Source::Scale;
}

std::vector<Group> Scene::groups() const
{
    std::vector<Group> out;
    for (const BoxNote& n : notes_) {
        if (out.empty() || n.start - out.back().start >= kSliver) {
            if (!out.empty()) out.back().end = n.start;
            out.push_back({ n.start, end_, {} });
        }
        out.back().notes.push_back(n);
    }
    for (Group& g : out) std::sort(g.notes.begin(), g.notes.end(), [](const BoxNote& a, const BoxNote& b) { return a.pitch < b.pitch; });
    return out;
}

uint16_t Scene::scaleAt(double time) const
{
    uint16_t classes = in_.scale.empty() ? uint16_t{ 0 } : in_.scale.front().pitchClasses;
    for (const ScaleSpan& s : in_.scale) if (s.start <= time + kTiny) classes = s.pitchClasses;
    return classes & 0xFFF;
}

int32_t Scene::inScale(double time, int32_t pitch) const
{
    const uint16_t classes = scaleAt(time);
    if (!classes) return pitch;
    for (int32_t d = 0; d < kOctave; ++d) {
        for (const int32_t p : { pitch - d, pitch + d }) {
            if (pitchInRange(p) && (classes >> pitchClass(p) & 1)) return p;
        }
    }
    return pitch;
}

int32_t Scene::stepped(double time, int32_t pitch, int32_t steps) const
{
    static constexpr int32_t kMajor[] = { 0, 2, 4, 5, 7, 9, 11 };
    const uint16_t classes = scaleAt(time);
    const int32_t perOctave = classes ? std::popcount(classes) : 7;
    const int32_t octaves = steps >= 0 ? steps / perOctave : -((perOctave - 1 - steps) / perOctave);
    int32_t rest = steps - octaves * perOctave;
    if (!classes) return pitch + octaves * kOctave + kMajor[rest];
    int32_t p = inScale(time, pitch) + octaves * kOctave;
    while (rest > 0) if (classes >> pitchClass(++p) & 1) --rest;
    return p;
}

std::vector<int32_t> Scene::rows(double time) const
{
    const uint16_t classes = scaleAt(time);
    std::vector<int32_t> out;
    for (int32_t p = low_; p <= high_; ++p) if (!classes || (classes >> pitchClass(p) & 1)) out.push_back(p);
    if (out.empty()) out.push_back(low_);               // one or two rows beside the scale: the box counts
    return out;
}

std::vector<Voice> Scene::intoRows(const std::vector<BoxNote>& notes, double time) const
{
    int32_t velocity[kOctave] = {};
    for (const BoxNote& n : notes) velocity[pitchClass(n.pitch)] = (std::max)(velocity[pitchClass(n.pitch)], n.velocity);
    std::vector<Voice> out;
    for (int32_t p = low_; p <= high_; ++p) if (velocity[pitchClass(p)]) out.push_back({ p, velocity[pitchClass(p)] });
    if (out.empty()) out.push_back({ rows(time).front(), Voice{}.velocity });
    return out;
}

std::vector<Voice> Scene::chordAt(double time, double length) const
{
    if (source_ == Source::Scale) {                     // a seventh chord on the lowest row, over the rows
        std::vector<Voice> out;
        const int32_t root = rows(time).front();
        for (int32_t up = 0; root + up <= high_; up += kOctave) {
            for (const int32_t s : { 0, 2, 4, 6 }) {
                const int32_t p = stepped(time, root, s);
                if (p >= low_ && p < root + kOctave && p + up <= high_) out.push_back({ p + up, Voice{}.velocity });
            }
        }
        if (out.empty()) out.push_back({ root, Voice{}.velocity });
        eachPitchOnce(out);
        return out;
    }
    // Heard a little into the step: notes that begin or end a little beside it count as they are meant.
    const double heard = (std::min)(time + (std::min)(length / 2.0, 2.0 * kSliver), end_ - kTiny);
    const auto soundingAt = [heard](const std::vector<BoxNote>& notes) {
        std::vector<BoxNote> out;
        for (const BoxNote& n : notes) if (n.start <= heard && n.end() > heard) out.push_back(n);
        return out;
    };
    const std::vector<BoxNote>& pool = source_ == Source::Box ? notes_ : around_;
    std::vector<BoxNote> now = soundingAt(pool);
    if (now.empty() && source_ == Source::Box) {        // a rest in the box, but a chord goes on around it
        const std::vector<BoxNote> others = soundingAt(around_);
        if (others.size() > 2) return intoRows(others, time);
    }
    if (now.empty()) {                                  // else the last chord before the rest, or the first one after it
        double near = pool.front().start;
        for (const BoxNote& n : pool) if (n.start <= heard) near = n.start;
        for (const BoxNote& n : pool) if (n.start < near + 2.0 * kSliver && n.end() > near) now.push_back(n);
    }
    if (source_ == Source::Around) return intoRows(now, time);
    std::vector<Voice> out;
    for (const BoxNote& n : now) out.push_back({ n.pitch, n.velocity });
    eachPitchOnce(out);
    return out;
}

double Scene::barLineAtOrBefore(double time, double* next, double* beat) const
{
    static const Metre kFourFour;
    const Metre* m = in_.metres.empty() ? &kFourFour : &in_.metres.front();
    double change = kLeadsNowhere;
    for (const Metre& x : in_.metres) {
        if (x.start <= time + kTiny) m = &x;
        else { change = x.start; break; }
    }
    const double line = m->start + std::floor((time - m->start) / m->bar() + kTiny) * m->bar();
    *next = (std::min)(line + m->bar(), change);
    *beat = m->beat();
    return line;
}

std::vector<Step> Scene::steps(double length) const
{
    std::vector<Step> out;
    if (!(length >= kShortestNote)) return out;
    const double half = length / 2.0;
    for (double t = start_; t < end_ - kTiny;) {
        double next = 0.0, beat = 0.0;
        barLineAtOrBefore(t + half, &next, &beat);      // a box that begins a little before a bar line begins with that bar
        const double stop = next < end_ - half ? next : end_;
        for (int32_t i = 0; i == 0 || t + i * length <= stop - half + kTiny; ++i) {
            const double at = t + i * length;
            const double place = at - barLineAtOrBefore(at, &next, &beat);
            const double nearBeat = std::floor((place + half) / beat - kTiny) * beat;   // the last one before half a step from here
            out.push_back({ at, (std::min)(at + length, stop), i, place - nearBeat <= half + kTiny });
        }
        out.back().end = stop;
        t = stop;
    }
    return out;
}

double Scene::chance(uint32_t place, uint32_t throwNo) const { return throwDice(in_.seed, place, throwNo); }

} // namespace cuantify::fx
