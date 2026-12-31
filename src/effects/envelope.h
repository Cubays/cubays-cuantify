#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <string_view>

namespace cuantify::fx {

inline double contour(double form, double x)
{
    if (form == 0) return x;
    if (form == 1) return 1 - x;
    if (form == 2) return std::sin(std::numbers::pi * x);
    return 0.5 - 0.46 * std::cos(4 * std::numbers::pi * x);
}

// Draw over the current preset. Fill skipped columns even on a fast stroke.
struct Envelope {
    static constexpr int segments = 32;
    std::array<int, segments + 1> points{};
    bool drawn = false;
    bool operator==(const Envelope&) const = default;

    double value(double form, double x) const
    {
        x = std::clamp(x, 0.0, 1.0);
        if (!drawn) return contour(form, x);
        const double pos = x * segments;
        const int i = (std::min)(segments - 1, int(pos));
        return std::lerp(double(points[i]), double(points[i+1]), pos-i) / 100.0;
    }

    int paint(double form, int from, double x, double y)
    {
        if (!drawn) {
            for (int i = 0; i <= segments; ++i) points[i] = int(std::lround(contour(form, double(i)/segments)*100));
            drawn = true;
        }
        const int to = int(std::lround(std::clamp(x,0.0,1.0)*segments));
        const int level = int(std::lround(std::clamp(y,0.0,1.0)*100));
        if (from >= 0 && from <= segments && from != to) {
            const int step = from < to ? 1 : -1;
            for (int i = from + step; i != to; i += step)
                points[i] = int(std::lround(std::lerp(double(points[from]), double(level), double(i-from)/(to-from))));
        }
        points[to] = level;
        return to;
    }

    std::string text() const
    {
        std::string out;
        if (drawn) for (int n : points) out += std::to_string(n + 100);
        return out;
    }

    bool read(std::string_view src)
    {
        if (src.empty()) { *this = {}; return true; }
        if (src.size() != points.size()*3) return false;
        Envelope next;
        for (size_t i = 0; i < next.points.size(); ++i) {
            int v = 0;
            for (char ch : src.substr(i*3,3)) {
                if (ch < '0' || ch > '9') return false;
                v = v*10 + ch-'0';
            }
            if (v < 100 || v > 200) return false;
            next.points[i] = v-100;
        }
        next.drawn = true;
        *this = next;
        return true;
    }
};

} // namespace cuantify::fx
