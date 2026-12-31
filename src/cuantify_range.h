#pragma once

// The pitches of a range made with the Range Selection tool. Pure logic: pitch rows, spans and opaque object ids only (ids
// are compared, never looked up). The Cubase side is src/cubase/range_tool.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cuantify {

constexpr int32_t kPitchRows = 128;

// A set of pitch rows (0..127).
struct PitchRows {
    uint64_t bits[2] = { 0, 0 };

    bool has(int32_t p) const { return p >= 0 && p < kPitchRows && (bits[p >> 6] >> (p & 63) & 1u) != 0; }
    void add(int32_t p) { if (p >= 0 && p < kPitchRows) bits[p >> 6] |= uint64_t{ 1 } << (p & 63); }
    bool empty() const { return (bits[0] | bits[1]) == 0; }
    int  count() const;
    friend bool operator==(const PitchRows& a, const PitchRows& b) { return a.bits[0] == b.bits[0] && a.bits[1] == b.bits[1]; }
    friend PitchRows operator|(PitchRows a, const PitchRows& b) { a.bits[0] |= b.bits[0]; a.bits[1] |= b.bits[1]; return a; }
    friend PitchRows operator&(PitchRows a, const PitchRows& b) { a.bits[0] &= b.bits[0]; a.bits[1] &= b.bits[1]; return a; }
    friend PitchRows operator-(PitchRows a, const PitchRows& b) { a.bits[0] &= ~b.bits[0]; a.bits[1] &= ~b.bits[1]; return a; }
};

int32_t   clampRow(int32_t p);
PitchRows allRows();
PitchRows rowsBetween(int32_t a, int32_t b);        // both ends included, any order

// Which pitches a range takes: every one (as in Cubase), or `rows`.
struct PitchLimit {
    bool      on = false;
    PitchRows rows;

    bool takes(int32_t p) const { return !on || rows.has(p); }
    friend bool operator==(const PitchLimit& a, const PitchLimit& b) { return a.on == b.on && (!a.on || a.rows == b.rows); }
};

// The time span of a range as Cubase holds it.
struct RangeSpan {
    double  start = 0.0;
    double  end   = 0.0;
    int32_t state = 0;                              // kSpanSet = there is a span
    friend bool operator==(const RangeSpan& a, const RangeSpan& b)
    {
        return a.start == b.start && a.end == b.end && a.state == b.state;
    }
};
constexpr int32_t kSpanSet = 2;
// The columns a range has on screen. The column of its end belongs to it: Cubase takes a press there for one inside.
struct SpanColumns {
    int32_t first = 0;
    int32_t end   = 0;
    bool holds(int32_t x) const { return x >= first && x <= end; }
};
// The pointer of a drag that was pressed inside the range. Its time is snapped, so it counts only when the pointer itself is
// `outside` the range the drag began with: a start or end off the grid must not move while the pointer stays inside.
struct PointerTime {
    double time    = 0.0;
    bool   outside = false;
};
// The span `old` moved outwards, never inwards, so that it reaches the pointer.
RangeSpan spanTo(const RangeSpan& old, const PointerTime& p);

// What a mouse press of the Range Selection tool begins.
enum class RangePress : uint8_t {
    Fresh,          // a new range: the rows of the box
    Every,          // a new range with every pitch
    Add,            // Shift: the rows of the box join the range
    Take,           // Shift: the rows of the box leave the range
    Edge,           // Cubase moves the range's start or end: the rows stay
};

// A press with Shift (no Ctrl, no Alt) on a range that has a time span and is not Full Vertical. `inside` = in its time span.
struct ShiftPoint {
    int32_t pitch  = 0;
    bool    inside = false;
};
// What is in goes out, what is not in comes in: Take or Add; Edge = Cubase does it (it extends the time) and the rows stay. The
// whole drag keeps to it.
RangePress shiftPress(bool boxOnly, const PitchLimit& l, const ShiftPoint& p);

// A MIDI function changed pitches of a range's notes, and the range went along: the rows before and after, for undo and redo.
struct RangeStep {
    uint64_t  step = 0;                             // the undo step
    uint64_t  view = 0;
    RangeSpan span;
    PitchRows before, after;
};

// The range of one editor view: its pitches and how they follow what happens to it.
class RangeRows {
public:
    const PitchLimit& limit() const { return limit_; }
    const RangeSpan& span() const   { return span_; }
    bool dragging() const           { return dragging_; }

    void begin(RangePress press, int32_t pitch);
    // The pointer is on row `pitch`: the box has the rows from the pressed one to it, of those `shown`; they are the new range, or
    // join it or leave it. True = the rows changed.
    bool dragTo(int32_t pitch, const PitchRows& shown);
    // The button is up. True = no row that is shown is left, or the drag left the range `noLength`: no range. With "all pitches"
    // (not `boxOnly`) a range that has every row again is one of Cubase's own.
    bool settle(bool boxOnly, const PitchRows& shown, bool noLength = false);
    void end()                      { dragging_ = false; }
    void setSpan(const RangeSpan& s) { span_ = s; }
    // Cubase changed the range outside a drag. One moved edge (a value typed in the info line) or none keeps the rows; when
    // both moved, the range was made in another way and takes every pitch. True = the limit was dropped.
    bool spanChanged(const RangeSpan& now);
    // Cubase empties and destroys the range when another tool is picked and makes a new one from its start and end when the Range
    // tool is back: the same two have the same pitches, anything else is a new range with every pitch.
    void comeBack(const RangeSpan& now);
    // The range is this one now (undo, redo, a range that moved on, one row by double-click).
    void set(const PitchLimit& l)   { limit_ = l; }
    // The step is undone or done again: the range it left takes the rows of the other side. False = this is another range.
    bool follow(const RangeStep& s, bool undo);

private:
    PitchLimit limit_;
    RangeSpan  span_;
    PitchRows  base_;                               // the rows before the drag
    int32_t    from_     = 0;
    bool       dragging_ = false;
    bool       changing_ = false;                   // the drag changes the rows ...
    bool       taking_   = false;                   // ... and takes them out
};

// The pitches that belong to each copy Cubase keeps of a range (its undo states): the copy itself holds the time span only.
class RangeCopies {
public:
    void remember(uint64_t copy, const PitchLimit& l);  // nothing is kept for a range with every pitch
    PitchLimit of(uint64_t copy) const;                 // every pitch when nothing is known
    void forget(uint64_t copy);
    void clear()                 { items_.clear(); }
    size_t size() const          { return items_.size(); }

private:
    struct Item { uint64_t copy; PitchLimit limit; };
    std::vector<Item> items_;
};

// The steps of this kind that can still be undone or redone.
class RangeSteps {
public:
    void ran(RangeStep s);                               // the oldest go when there are many
    const RangeStep* find(uint64_t step) const;
    // Cubase joins a command repeated within seconds with the step before it: a step that is undone while the range already has
    // the rows of later ones (`now`) holds them all, since steps are undone from the last one back.
    void join(uint64_t step, const PitchRows& now);
    // A new step has this address, so the old one is gone: joined with the one before it when the range (`now`) still has its
    // rows, else dropped after an undo.
    void replaced(uint64_t step, const PitchRows& now);
    void forgetView(uint64_t view);
    void clear()       { items_.clear(); }
    bool empty() const { return items_.empty(); }
    size_t size() const { return items_.size(); }

private:
    std::vector<RangeStep> items_;
};

// After a fault the pitches of a range are not known any more, while the view may still show them: no edit takes a note of it
// until the range changes or a press of the tool in its view is over (a move of the range runs inside the press).
class RefusedEdits {
public:
    struct Item { uint64_t view, range; RangeSpan span; };
    void add(uint64_t view, uint64_t range, const RangeSpan& s);
    bool holds(uint64_t view) const;
    bool holdsRange(uint64_t range) const;
    void changed(uint64_t range, const RangeSpan& now);  // Cubase says so for a repaint too: only another span counts
    void rangeDone(uint64_t range);                      // another range took its place, or it is gone
    void viewDone(uint64_t view);                        // a press in the view is over, or the view is gone
    void clear()                          { items_.clear(); }
    bool empty() const                    { return items_.empty(); }
    const std::vector<Item>& items() const { return items_; }

private:
    std::vector<Item> items_;
};

// A byte pattern ("48 8B ? 05", ? = any byte) and code: its length in bytes (0 = not a pattern), and whether it matches there.
size_t patternBytes(const char* pattern);
bool   patternMatches(const uint8_t* code, const char* pattern);

// One pitch row on screen, and the stripes of touching rows a band is painted in.
struct RowStripe {
    int32_t top    = 0;
    int32_t bottom = 0;
};
// Joins rows that touch (a folded keyboard puts distant pitches side by side) into stripes, from top to bottom. In place;
// returns the number of stripes.
size_t joinStripes(RowStripe* rows, size_t count);

} // namespace cuantify
