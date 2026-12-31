#include "sequence.h"
#include "effect.h"
#include <algorithm>
#include <charconv>

namespace cuantify::fx {

Sequence Sequence::make(bool arp, double rhythm)
{
    constexpr int order[] = {1, 3, 2, 4, 0, 3, 5, 2};
    Sequence seq;
    seq.length = arp ? 8 : 16;
    for (int i = 0; i < capacity; ++i) {
        Hit& h = seq.hits[i];
        h.note = arp ? order[i % 8] : patternHit(rhythm, i % 16);
        h.accent = i % 4 == 0 && (arp || i % 16 == 0 || !patternHit(rhythm, (i + 15) % 16));
    }
    return seq;
}

const Hit& Sequence::at(size_t index) const
{
    return hits[index % static_cast<size_t>(std::clamp(length, 1, capacity))];
}

int Sequence::countHits() const
{
    return static_cast<int>(std::count_if(hits.begin(),hits.begin()+length,[](const Hit& h){return h.note != 0;}));
}

// Change only the trigger lane. Rotation stays a separate, reversible offset.
void Sequence::distribute(int pulses)
{
    pulses = std::clamp(pulses,0,length);
    for (int i = 0; i < length; ++i) hits[i].note = (i*pulses)%length < pulses;
    enabled = true;
}

std::string Sequence::text() const
{
    std::string result = enabled ? "1," : "0,";
    result += std::to_string(length) + ",";
    for (const Hit& h : hits)
        for (int x : {h.note, h.accent, h.level, h.gate, h.octave, h.divisions}) result += std::to_string(x) + ",";
    return result;
}

bool Sequence::read(std::string_view data)
{
    auto take = [&](int& value, int low, int high) {
        if (data.empty()) return false;
        const auto end = data.data() + data.size();
        auto [p, ec] = std::from_chars(data.data(), end, value);
        if (ec != std::errc{} || p == end || *p != ',' || value < low || value > high) return false;
        data.remove_prefix(static_cast<size_t>(p - data.data()) + 1);
        return true;
    };
    Sequence candidate;
    int active;
    if (!take(active, 0, 1) || !take(candidate.length, 1, capacity)) return false;
    candidate.enabled = active != 0;
    for (Hit& h : candidate.hits)
        if (!take(h.note, 0, 8) || !take(h.accent, 0, 1) || !take(h.level, 10, 150)
            || !take(h.gate, 0, 100) || !take(h.octave, -2, 2) || !take(h.divisions, 1, 4)) return false;
    if (!data.empty()) return false;
    *this = candidate;
    return true;
}
} // namespace cuantify::fx
