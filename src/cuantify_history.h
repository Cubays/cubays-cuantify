#pragma once

// The framed groups the "Previous group" key command brings back. Pure logic: plain values and opaque note ids only (ids are
// compared, never looked up). Kept in memory, never saved.

#include "cuantify_logic.h"

namespace cuantify {

constexpr size_t kMaxRecentGroups = 8;
constexpr double kSameGroupTicks  = 0.5;    // starts / lengths closer than this are the same

// The same group: same starts (from the anchor), intervals, lengths and velocities; the row it sits on does not count.
bool sameGroup(const TemplateState& a, const TemplateState& b);

// Entries are in the order of framing, the newest first. A group built step by step is one entry: it stays open, and is only
// then merged with an older same group and counted against the cap, so no step in between pushes a group out.
class GroupHistory {
public:
    // A mouse button went down in a note editor. extends = the selection is still being built (Shift / Ctrl, or not the
    // left button); otherwise the group framed last is complete.
    void press(bool extends);
    // A selection became the template. inGesture: the mouse gesture that made it is still running (all of it is one framing).
    void framed(const TemplateState& tpl, const std::vector<uint64_t>& ids, bool inGesture);
    // Notes were edited and captured again as tpl: their entry follows, in its place.
    void edited(const TemplateState& tpl, const std::vector<uint64_t>& ids, bool inGesture);
    // One note became the template (touched, inserted, edited).
    void touched(bool inGesture);
    // Nothing is selected any more.
    void deselected(bool inGesture);
    // A pitch-only edit of exactly these notes moved their anchor.
    void anchorMoved(const std::vector<uint64_t>& ids, int32_t anchorPitch);
    // A click stamped the current group and `ids` / `copies` are the stamped notes. When they are that group again, its
    // entry follows them (an edit of them is then an edit of the group).
    void stamped(const TemplateState& copies, const std::vector<uint64_t>& ids);
    // The key: the group to make the template, without any tie to the notes it came from. After a single note it is the group
    // that was current before; then each call gives the next older one, round again after the oldest. False = nothing to
    // switch to (no group, or the only one is current).
    bool previous(TemplateState& out);
    // The key brought the template and no note has been captured since: what is selected in the editor is not it.
    bool recalled() const   { return recalled_; }
    void clear();

    size_t size() const     { return entries_.size(); }
    size_t position() const { return static_cast<size_t>(current_ + 1); } // of the current group, 1 = newest; 0 = none

private:
    struct Entry {
        TemplateState         tpl;
        std::vector<uint64_t> ids;              // sorted
    };

    void close();                               // the open entry is complete
    void removeSameAs(size_t keep);             // the older duplicates of entry `keep`
    int  find(const std::vector<uint64_t>& sortedIds) const;

    std::vector<Entry>    entries_;
    std::vector<uint64_t> chain_;               // the last selection of the open framing, sorted
    bool                  open_     = false;    // entries_[0] is still being built
    bool                  standing_ = false;    // the template is entries_[current_] now
    bool                  recalled_ = false;
    int                   current_  = -1;       // the group that was the template last; -1 = none
};

} // namespace cuantify
