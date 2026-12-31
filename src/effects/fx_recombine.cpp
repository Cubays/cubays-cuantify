#include "effect.h"

#include <algorithm>
#include <cmath>

namespace cuantify::fx {
namespace {

constexpr const char* kFields[] = { "Pitch", "Velocity", "Length" };
constexpr const char* kOrders[] = { "Rotate", "Reverse", "Shuffle" };
constexpr const char* kEnds[] = { "Lock", "Include" };
constexpr Control kControls[] = {
    choice("field", "Property", kFields, 0),
    choice("order", "Method", kOrders, 0),
    number("offset", "Rotate", -8, 8, 1, 2, ""),
    choice("ends", "Ends", kEnds, 0),
};

void run(const Scene& s, const Values& v, NewNotes& out)
{
    const auto& notes = s.notes();
    const int edge = !v[3] && notes.size()>3 ? 1 : 0;
    std::vector<BoxNote> pool(notes.begin()+edge, notes.end()-edge);
    const int count = int(pool.size());
    if (!count) return;
    if (v[1] == 0) std::rotate(pool.begin(), pool.begin()+(((-int(v[2])%count)+count)%count), pool.end());
    if (v[1] == 1) std::reverse(pool.begin(), pool.end());
    if (v[1] == 2) for (int i=count-1; i>0; --i)
        std::swap(pool[i],pool[(std::min)(i,int(s.chance(i,800)*(i+1)))]);
    // A pitch permutation that stacks a unison would silently lose a voice.
    // Keep the original voicing if any two new pitches collide.
    auto result = notes;
    for (int i=0; i<count; ++i) {
        auto& n = result[i+edge];
        if (v[0] == 0) n.pitch = pool[i].pitch;
        if (v[0] == 1) n.velocity = pool[i].velocity;
        if (v[0] == 2) n.length = pool[i].length;
    }
    if (v[0] == 0) {
        double end[128]{};
        std::fill_n(end,128,s.start());
        for (const auto& n : result) {
            if (n.start < end[n.pitch]) return;
            end[n.pitch] = n.end();
        }
    }
    for (const auto& n : result)
        if (!out.add({n.start, n.length, n.pitch, double(n.velocity)})) return;
}

} // namespace

extern const Effect kRecombine = { "recombine", "Recombine", "randomIcon", Takes::Notes, true, kControls, 1, run };

} // namespace cuantify::fx
