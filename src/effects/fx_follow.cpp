// Follow only the accompaniment sounding at each onset. Reserve unchanged voices first.
#include "effect.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace cuantify::fx {
namespace {
constexpr const char* kTargets[] = { "All", "On beat", "Long" };
constexpr const char* kDirections[] = { "Nearest", "Up", "Down" };
constexpr Control kControls[] = {
    choice("hits", "Target", kTargets, 0),
    choice("dir", "Direction", kDirections, 0),
    number("range", "Range", 1, 12, 1, 5, "st"),
};

void run(const Scene& s, const Values& v, NewNotes& out)
{
    if (s.accompaniment().empty()) return;
    // Reserve the full duration of every original voice, including later attacks.
    // Sorted per-pitch cursors and twelve release times advance only once per note.
    std::array<std::vector<double>, 128> starts;
    std::array<size_t, 128> index{};
    std::array<double, 128> busy{};
    for (const BoxNote& n : s.notes()) starts[n.pitch].push_back(n.start);
    // Reserve backing notes in the edited part. A guide in another part can share a pitch.
    for (const auto& m : s.accompaniment()) if (!m.external) starts[m.pitch].push_back(m.start);
    for (auto& attacks : starts) std::sort(attacks.begin(), attacks.end());
    std::array<double, 12> sounding{};
    size_t guide = 0;
    for (const BoxNote& n : s.notes()) {
        auto& at = index[n.pitch];
        ++at;
        busy[n.pitch] = (std::max)(busy[n.pitch], n.end());
        while (guide < s.accompaniment().size() && s.accompaniment()[guide].start <= n.start) {
            const auto& m = s.accompaniment()[guide++];
            if (!m.external) {
                ++index[m.pitch];
                busy[m.pitch] = (std::max)(busy[m.pitch],m.end());
            }
            auto& end = sounding[m.pitch % 12];
            end = (std::max)(end, m.end());
        }
        int pitch = n.pitch;
        const bool match = !v[0] || (v[0] == 1 ? std::abs(std::remainder(n.start - s.start(), kPpq)) < 1 : n.length >= kPpq / 2);
        if (match) {
            if (sounding[pitch % 12] <= n.start) {
                for (int d = 1; d <= v[2] && pitch == n.pitch; ++d) {
                    for (int sign : { -1, 1 }) {
                        if ((sign < 0 && v[1] == 1) || (sign > 0 && v[1] == 2)) continue;
                        const int q = n.pitch + d * sign;
                        if (q < 0 || q > 127 || busy[q] > n.start) continue;
                        if (index[q] < starts[q].size() && starts[q][index[q]] < n.end()) continue;
                        if (sounding[q % 12] > n.start) {
                            busy[q] = n.end();
                            pitch = q;
                            break;
                        }
                    }
                }
            }
        }
        if (!out.add({ n.start, n.length, pitch, static_cast<double>(n.velocity) })) return;
    }
}
} // namespace
extern const Effect kFollow = { "follow", "Follow", "chordsIcon", Takes::Notes, false, kControls, 0, run };
} // namespace cuantify::fx
