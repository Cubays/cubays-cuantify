#include "cuantify_history.h"

#include <algorithm>
#include <cmath>

namespace cuantify {

namespace {

std::vector<uint64_t> sortedIds(std::vector<uint64_t> ids)
{
    std::sort(ids.begin(), ids.end());
    return ids;
}

bool includes(const std::vector<uint64_t>& a, const std::vector<uint64_t>& b)
{
    return std::includes(a.begin(), a.end(), b.begin(), b.end());
}

} // namespace

bool sameGroup(const TemplateState& a, const TemplateState& b)
{
    if (a.items.size() != b.items.size()) return false;
    for (size_t i = 0; i < a.items.size(); ++i) {
        const TemplateItem& x = a.items[i];
        const TemplateItem& y = b.items[i];
        if (x.dp != y.dp || x.velocity != y.velocity || std::fabs(x.dtTicks - y.dtTicks) >= kSameGroupTicks ||
            std::fabs(x.lengthTicks - y.lengthTicks) >= kSameGroupTicks) {
            return false;
        }
    }
    return true;
}

void GroupHistory::press(bool extends)
{
    if (!extends) close();
}

void GroupHistory::framed(const TemplateState& tpl, const std::vector<uint64_t>& ids, bool inGesture)
{
    if (!tpl.isGroup()) {
        touched(inGesture);
        chain_ = sortedIds(ids);
        return;
    }
    std::vector<uint64_t> sorted = sortedIds(ids);
    // A growing (or trimmed) selection is the same framing: one holds the other.
    if (open_ && (inGesture || includes(sorted, chain_) || includes(chain_, sorted))) {
        entries_.front() = Entry{ tpl, sorted };
    } else {
        close();
        entries_.insert(entries_.begin(), Entry{ tpl, sorted });
        open_ = true;
    }
    chain_    = std::move(sorted);
    current_  = 0;
    standing_ = true;
    recalled_ = false;
}

void GroupHistory::edited(const TemplateState& tpl, const std::vector<uint64_t>& ids, bool inGesture)
{
    if (!tpl.isGroup()) {
        touched(inGesture);
        return;
    }
    close();
    const std::vector<uint64_t> sorted = sortedIds(ids);
    const int at = find(sorted);
    if (at < 0) {
        framed(tpl, sorted, inGesture);
        return;
    }
    entries_[at].tpl = tpl;
    current_  = at;
    standing_ = true;
    recalled_ = false;
    removeSameAs(static_cast<size_t>(at));
}

void GroupHistory::touched(bool inGesture)
{
    // Inside a gesture a rubber band may pass through one note: the framing goes on.
    if (!inGesture) close();
    standing_ = false;
    recalled_ = false;
}

void GroupHistory::deselected(bool inGesture)
{
    if (!inGesture) close();
    recalled_ = false;                          // nothing is left to click again
}

void GroupHistory::anchorMoved(const std::vector<uint64_t>& ids, int32_t anchorPitch)
{
    if (!standing_ || current_ < 0 || entries_[current_].ids != sortedIds(ids)) return;
    entries_[current_].tpl.anchorPitch = anchorPitch;
}

void GroupHistory::stamped(const TemplateState& copies, const std::vector<uint64_t>& ids)
{
    if (!standing_ || current_ < 0 || !sameGroup(copies, entries_[current_].tpl)) return;
    close();
    entries_[current_].ids = sortedIds(ids);
}

bool GroupHistory::previous(TemplateState& out)
{
    close();
    if (entries_.empty() || (standing_ && entries_.size() < 2)) return false;
    if (standing_)          current_ = (current_ + 1) % static_cast<int>(entries_.size());
    else if (current_ < 0)  current_ = 0;
    standing_ = true;
    recalled_ = true;
    out = entries_[current_].tpl;
    out.anchorId      = 0;                      // the notes may be gone: nothing is looked up through them
    out.anchorSetSize = out.items.size();
    return true;
}

void GroupHistory::clear()
{
    *this = GroupHistory{};
}

void GroupHistory::close()
{
    if (!open_) return;
    open_ = false;
    chain_.clear();
    removeSameAs(0);                            // framed again: the newest stays
    if (entries_.size() > kMaxRecentGroups) entries_.resize(kMaxRecentGroups);
    if (current_ >= static_cast<int>(entries_.size())) current_ = -1;
}

void GroupHistory::removeSameAs(size_t keep)
{
    for (size_t i = entries_.size(); i-- > 0;) {
        if (i == keep || !sameGroup(entries_[i].tpl, entries_[keep].tpl)) continue;
        entries_.erase(entries_.begin() + static_cast<ptrdiff_t>(i));
        if (i < keep) --keep;
        if (current_ == static_cast<int>(i))      current_ = static_cast<int>(keep);
        else if (current_ > static_cast<int>(i))  --current_;
    }
}

int GroupHistory::find(const std::vector<uint64_t>& ids) const
{
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].ids == ids) return static_cast<int>(i);
    }
    return -1;
}

} // namespace cuantify
