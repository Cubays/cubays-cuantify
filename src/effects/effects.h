#pragma once

// The list of note effects, and what is done around every one of them: the finished notes of a box, the values of the controls,
// what was used last. Popup, ghost, wheel, keys and writing need this header only. Pure logic, no state of its own.

#include "effect.h"

#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace cuantify::fx {

constexpr size_t kMaxNewNotes  = kMaxGroupTemplateNotes;
constexpr double kShortestNote = kMinDragNoteTicks;     // no new note is shorter; new notes closer than this start together
constexpr double kSliver       = 30.0;                  // 1/64: no piece of an old note is shorter; closer than this, old and new start together
constexpr double kLongestBox   = 256.0 * kTicksPerBar;
constexpr double kHumanMs      = 32.0;                  // at 100 %, each way
constexpr double kHumanVelocity = 30.0;

// --- the list ---
std::span<const Effect* const> effects();
const Effect* findEffect(std::string_view id);          // nullptr = none (from another version)

// --- values ---
extern const Control kHuman; // legacy combined value
extern const Control kFeel[3];
struct Feel {
    double timing = 0.0, length = 0.0, velocity = 0.0;
    double& at(size_t i) { return i == 0 ? timing : i == 1 ? length : velocity; }
    bool active() const { return timing > 0 || length > 0 || velocity > 0; }
};
Values      initialValues(const Effect& e);
double      validValue(const Control& c, double value); // inside the range and on a step; what is none becomes the initial value
double      turned(const Control& c, double value, int32_t notches);   // wheel and arrow keys; stops at both ends
std::string reading(const Control& c, double value);    // "70 %", "1/16"; a pattern as its steps, "1001..."
std::string stored(const Control& c, double value);     // by name, not by place: another version may order them anew
bool        readStored(const Control& c, std::string_view text, double& value);
// False = the control does nothing for this box (Run between two notes knows its direction).
bool        applies(const Effect& e, const Control& c, const Input& in);

// --- the result ---
// What is left of an old note. The first piece is the note itself, shortened or beginning later; a second one is a copy of it.
struct Piece {
    uint64_t id     = 0;
    double   start  = 0.0;
    double   length = 0.0;
    bool     copy   = false;

    bool operator==(const Piece&) const = default;
};
struct Result {
    std::vector<RawNote>  notes;                        // the new ones, by start, then pitch; id 0
    std::vector<uint64_t> gone;                         // old notes nothing is left of
    std::vector<Piece>    pieces;                       // old notes that are cut; those named nowhere stay as they are
    double                end = 0.0;                    // how far it came: before the end of the box when that would be over
                                                        // kMaxNewNotes notes; from there on everything stays as it is

    bool empty() const { return notes.empty(); }        // then nothing changes at all
    bool operator==(const Result& o) const;
};

// The rules every effect gets here:
// - Time: nothing begins or ends outside the box. The one exception is an ornament before a note that begins in the box; it stands
//   after `Input::first`. What is old and outside the box sounds as before.
// - Pitch: 0..127; in a box without notes its rows (Scene::lowest, highest).
// - One pitch sounds once. Of new notes the later one ends the one before; those that start together are one, the louder. An old
//   note the effect works on is ended by a new one in the same way; when both start together the old one stays. Every other old
//   note stays as it is: a new one ends where it begins, and is left out where it sounds already.
// - Human moves a new note by up to a third of the way to its neighbours, so their order stays.
// - No notes: nothing changes, also when the effect replaces.
Result apply(const Effect& e, const Input& in, const Values& values, double human);

Result apply(const Effect& e, const Input& in, const Values& values, Feel feel);

// --- what was used last, as long as its owner keeps it ---
class EffectMemory {
public:
    const Effect& current() const;                      // the first of the list to begin with
    void          choose(const Effect& e)               { current_ = e.id; }
    Values&       values(const Effect& e);              // to be changed in place
    Feel&         feel()                                { return feel_; }

    // One line of text and back. What this version does not know is left out, what is missing keeps its initial value.
    std::string text();
    void        read(std::string_view text);

private:
    std::string                   current_;
    std::map<std::string, Values> values_;
    Feel                          feel_;
};

// A number from 0 up to 1 out of the dice.
double throwDice(uint32_t seed, uint64_t place, uint32_t throwNo);

// Shared post-processing helpers reused by both apply() and applyChain().
struct PostNote {
    double  start    = 0.0;
    double  end      = 0.0;
    int32_t pitch    = 60;
    double  velocity = 100.0;
    double  latest   = 0.0;                             // upper end bound (box end, or target onset for pre-box ornaments)
    bool    before   = false;                           // pre-box ornament starting before box.start
};
void humanizeNotes(std::vector<PostNote>& notes, double boxStart, const Input& in, Feel feel);
void mergeAndTrimPitch(std::vector<PostNote>& notes);

} // namespace cuantify::fx
