#pragma once

// Listening to a note effect while its popup is open: when the notes have to be in the part, when they are written anew, and
// what is put back after a loop over the box. Pure logic: checked by the self-test. Time in quarter notes, as the transport has it.

#include <cstdint>

namespace cuantify::fx {

struct Transport {
    bool   playing   = false;
    bool   recording = false;
    bool   cycle     = false;
    double position  = 0.0;
    double left      = 0.0, right = 0.0;                // the locators
};

// --- the notes in the part ---
enum class Row : uint8_t { None, Newest, Undone, Covered };             // our row of the Edit History; Covered: under a newer one
enum class Turn : uint8_t { Rest, Write, Rewrite, TakeBack, Leave };    // Leave: the user went on editing, the notes stay

// What is to be done now. `version` counts the results; the caller tells what became of it.
class Heard {
public:
    // `wanted`: it plays (or is about to), and the notes could be written.
    Turn next(Row row, bool wanted, uint32_t version, uint64_t nowMs);
    void wrote(uint32_t version, uint64_t nowMs)        { inPart_ = true; version_ = version; at_ = nowMs; }
    void tookBack()                                     { inPart_ = false; }
    void refused(uint32_t version)                      { no_ = true; version_ = version; }

    bool inPart() const                                 { return inPart_; }
    bool upToDate(uint32_t version) const               { return inPart_ && version_ == version; }

private:
    bool     inPart_ = false;
    bool     no_     = false;                           // not this version: refused, or the user took it back with Undo
    bool     wanted_ = false;
    uint32_t version_ = 0;
    uint64_t at_     = 0;
};

// --- the box in a loop ---
struct Orders {                                         // in this order
    bool   locators = false;
    double left = 0.0, right = 0.0;
    bool   setCycle = false, cycle = false;
    bool   stop = false;
    bool   locate = false;                              // once it stands still, when `stop` was asked too
    double position = 0.0;
    bool   play = false;
};

class Loop {
public:
    bool   on() const                                   { return on_; }
    // `cursorBack`: at the end the play position goes back too. Not to a place out of sight: the editor would scroll there.
    Orders begin(const Transport& now, double left, double right, uint64_t nowMs, bool cursorBack = true);
    // Each tick, with the box as it is now. True: it goes on, `out` may hold orders. False: the user stopped it; then `end`.
    bool   follow(const Transport& now, double left, double right, uint64_t nowMs, Orders& out);
    // Everything as it was, but for what the user changed himself meanwhile. `late`: he has worked on since; then only the
    // locators and the cycle switch, and only while both locators are still the loop's.
    Orders end(const Transport& now, bool late = false);

private:
    bool ours(const Transport& now) const;              // the locators are still where the loop put them

    bool      on_   = false;
    bool      back_ = true;
    bool      seen_ = false;                            // it has begun to play
    uint64_t  since_ = 0;
    Transport before_;
    double    left_ = 0.0, right_ = 0.0;
};

} // namespace cuantify::fx
