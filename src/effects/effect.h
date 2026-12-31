#pragma once

// What a note effect is: it says what it is called, which old notes it takes and which controls it has, and it writes notes for a
// box in the Key Editor. Everything all effects have in common (edges of the box, Human, two notes on one pitch ...) is done
// around them in effects.cpp. Pure logic: ticks (480 PPQ, project position), pitches and opaque note ids only.
//
// A new effect is one file fx_<name>.cpp beside this one, with one `extern const Effect k<Name>`, and one line in the list in
// effects.cpp. It reads the Scene and its values and nothing else: the same input gives the same notes.

#include "../cuantify_logic.h"
#include "sequence.h"
#include "envelope.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace cuantify::fx {

class Scene;

// --- controls ---
enum class ControlKind : uint8_t {
    Number,         // value = the number
    Choice,         // value = index in `options`
    Pattern,        // value = the steps as bits, bit 0 = the first step; `options` are the ready ones ("1001...")
};

struct Control {
    const char*                  id      = "";
    const char*                  name    = "";
    ControlKind                  kind    = ControlKind::Number;
    double                       min     = 0.0;         // Number only: min, max, step
    double                       max     = 0.0;
    double                       step    = 1.0;
    double                       initial = 0.0;
    const char*                  unit    = "";          // Number: written behind the value
    std::span<const char* const> options;               // Choice and Pattern
    std::string (*read)(double value)       = nullptr;  // how a number reads when it is not "70 %"
    bool        (*applies)(const Scene& s)  = nullptr;  // false = the control does nothing for this box
};

constexpr double patternBits(const char* steps)
{
    uint32_t bits = 0;
    for (int i = 0; steps[i]; ++i) if (steps[i] == '1') bits |= 1u << i;
    return bits;
}
constexpr bool patternHit(double value, int32_t step) { return (static_cast<uint32_t>(value) >> step & 1u) != 0; }

constexpr Control number(const char* id, const char* name, double min, double max, double step, double initial, const char* unit,
                         std::string (*read)(double) = nullptr)
{
    return { id, name, ControlKind::Number, min, max, step, initial, unit, {}, read };
}
constexpr Control choice(const char* id, const char* name, std::span<const char* const> options, int32_t initial,
                         bool (*applies)(const Scene&) = nullptr)
{
    return { id, name, ControlKind::Choice, 0.0, 0.0, 1.0, static_cast<double>(initial), "", options, nullptr, applies };
}
// All presets have the same number of steps, at most 32; the first is the one to begin with.
constexpr Control pattern(const char* id, const char* name, std::span<const char* const> presets)
{
    return { id, name, ControlKind::Pattern, 0.0, 0.0, 1.0, patternBits(presets[0]), "", presets };
}

// One value for each control of an effect, in their order.
using Values = std::vector<double>;

// --- what goes in ---
struct Box {
    double  start = 0.0;
    double  end   = 0.0;
    int32_t low   = kMinPitch;
    int32_t high  = kMaxPitch;
    bool    onlySelected = false;                       // made from selected notes: only `selected` are in it
    std::vector<uint64_t> selected;
};
// Pitch classes (bit 0 = C) that are in the scale from `start` on.
struct ScaleSpan {
    double   start        = 0.0;
    uint16_t pitchClasses = 0;
};
// A time signature from `start` on, which is a bar line.
struct Metre {
    double  start = 0.0;
    int32_t count = 4;
    int32_t unit  = 4;

    double bar() const;
    double beat() const;                                // of 6/8, 9/8, 12/8: three eighths
};
struct Input {
    const Envelope*        envelope = nullptr;
    const Sequence*        sequence = nullptr;          // borrowed for the call; null = preset
    Box                    box;
    std::vector<RawNote>   notes;                       // those an edit may change: in the box and whatever else sounds during it
    std::vector<RawNote>   harmony;                     // heard along with them, never changed: other parts, the Chord Track
    std::vector<ScaleSpan> scale;                       // by start; empty = Snap Pitch Editing is off
    std::vector<Metre>     metres;                      // by start; empty = 4/4 from 0
    double                 first = 0.0;                 // nothing begins earlier: the start of the project, or of the part
    double                 grid  = 120.0;               // the Quantize grid
    double                 tempo = 120.0;               // at the box
    uint32_t               seed  = 1;                   // the dice
};

// --- what an effect sees ---
// Where the pitches come from: the notes in the box; else what sounds around it, laid into its rows; else the scale, from its lowest
// row up. Notes made from notes may leave the rows of the box (octaves, steps, a bass). In a box without notes the rows are the limit.
enum class Source : uint8_t { Box, Around, Scale };

struct BoxNote {
    double  start    = 0.0;                             // the part of it inside the box
    double  length   = 0.0;
    int32_t pitch    = 60;
    int32_t velocity = 100;
    bool    passing  = false;                           // it began before the box
    bool    external = false;                           // other parts and the Chord Track do not occupy this part

    double end() const { return start + length; }
};
// Notes that start together, from low to high.
struct Group {
    double               start = 0.0;
    double               end   = 0.0;                   // where the next ones start, or the box ends
    std::vector<BoxNote> notes;
};
struct Voice {
    int32_t pitch    = 60;
    int32_t velocity = 96;
};
// One step of a rhythm. Steps are counted from the start of the box and anew from every bar line.
struct Step {
    double  start  = 0.0;
    double  end    = 0.0;
    int32_t index  = 0;
    bool    onBeat = false;
};

class Scene {
public:
    Scene(const Input& in, bool chordsOnly);            // `in` stays; a box that is none gives an empty scene

    double start() const                       { return start_; }
    double end() const                         { return end_; }
    int32_t low() const                        { return low_; }
    int32_t high() const                       { return high_; }
    double first() const                       { return in_.first; }
    double grid() const                        { return in_.grid; }
    const Envelope* envelope() const           { return in_.envelope; }
    const Sequence* sequence() const           { return in_.sequence && in_.sequence->enabled ? in_.sequence : nullptr; }
    Source source() const                      { return source_; }
    // The notes the effect works on, by start, then pitch.
    const std::vector<BoxNote>& notes() const  { return notes_; }
    const std::vector<BoxNote>& accompaniment() const { return around_; }
    std::vector<Group> groups() const;
    // Lowest and highest pitch a new note may have.
    int32_t lowest() const                     { return source_ == Source::Box ? kMinPitch : low_; }
    int32_t highest() const                    { return source_ == Source::Box ? kMaxPitch : high_; }

    // The chord a step of `length` at `time` plays, from low to high, each pitch once; never empty.
    std::vector<Voice> chordAt(double time, double length) const;
    // The steps of `length` ticks. What is left before a bar line or the end belongs to the last step when it is less than half of one.
    std::vector<Step> steps(double length) const;

    bool scaleOn(double time) const            { return scaleAt(time) != 0; }
    int32_t inScale(double time, int32_t pitch) const;  // the nearest pitch of the scale, down on a tie; `pitch` itself without a scale
    int32_t stepped(double time, int32_t pitch, int32_t steps) const;   // steps of the scale; without one, those of a major scale on `pitch`
    // The rows of the box that are in the scale, from low to high; never empty.
    std::vector<int32_t> rows(double time) const;

    // Chance, 0 up to 1. The same seed, place and throw give the same number, so a control that is turned moves nothing else.
    double chance(uint32_t place, uint32_t throwNo) const;

    // Ids of `notes`, and the pitches that stand around them: for effects.cpp.
    const std::vector<uint64_t>& taken() const { return taken_; }

private:
    uint16_t scaleAt(double time) const;
    double barLineAtOrBefore(double time, double* next, double* beat) const;
    std::vector<Voice> intoRows(const std::vector<BoxNote>& notes, double time) const;

    const Input&          in_;
    double                start_ = 0.0, end_ = 0.0;
    int32_t               low_ = kMinPitch, high_ = kMaxPitch;
    Source                source_ = Source::Scale;
    std::vector<BoxNote>  notes_;
    std::vector<BoxNote>  around_;
    std::vector<uint64_t> taken_;
};

// --- what an effect writes ---
constexpr double kLeadsNowhere = std::numeric_limits<double>::infinity();

struct NewNote {
    double  start    = 0.0;
    double  length   = 0.0;
    int32_t pitch    = 60;
    double  velocity = 100.0;
    double  leadsTo  = kLeadsNowhere;                   // an ornament: where the note it stands before begins
};
// Takes the notes of an effect, about in the order of time. False = enough, stop: more than can be used are there.
class NewNotes {
public:
    bool add(const NewNote& n)                 { if (!full()) notes_.push_back(n); return !full(); }
    bool full() const                          { return notes_.size() >= kRoom; }
    std::vector<NewNote>& all()                { return notes_; }

private:
    static constexpr size_t kRoom = 4096;
    std::vector<NewNote> notes_;
};

// Which notes of the box it replaces.
enum class Takes : uint8_t {
    Layer,          // adds a voice without touching the source notes
    Nothing,        // it adds
    Notes,
    Chords,         // only notes that start together, when there are any: a melody among them stays
};

struct Effect {
    const char*              id      = "";              // never changes: the values are kept under it
    const char*              name    = "";
    const char*              icon    = "";              // of Cubase's icon font
    Takes                    takes   = Takes::Nothing;
    bool                     chance  = false;           // the dice change it (Human always uses them)
    std::span<const Control> controls;
    size_t                   main    = 0;               // the control the wheel turns first
    void (*run)(const Scene& s, const Values& v, NewNotes& out) = nullptr;
};

// Note values several effects offer.
constexpr const char* kRateNames[] = { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/32T", "1/64" };
constexpr double      kRateTicks[] = { 480.0, 240.0, 160.0, 120.0, 80.0, 60.0, 40.0, 30.0 };
constexpr int32_t     kRate16      = 3;

} // namespace cuantify::fx
