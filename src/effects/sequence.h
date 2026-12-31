#pragma once
#include <array>
#include <string>
#include <string_view>

namespace cuantify::fx {

// The two pattern editors share storage, length, dynamics and gate. Only Arp
// also reads the degree, octave displacement and subdivisions.
struct Hit {
    int note = 1;       // 0 = rest, 1..8 = chord position
    int accent = 0;
    int level = 100;    // percent
    int gate = 0;       // 0 = global
    int octave = 0;
    int divisions = 1;
    bool operator==(const Hit&) const = default;
};
struct Sequence {
    static constexpr int capacity = 128;
    std::array<Hit, capacity> hits{};
    int length = 16;
    bool enabled = false;
    bool operator==(const Sequence&) const = default;

    const Hit& at(size_t index) const;
    int countHits() const;
    void distribute(int pulses);
    std::string text() const;
    bool read(std::string_view data);
    static Sequence make(bool arp, double rhythm);
};
} // namespace cuantify::fx
