#include "cuantify_range.h"

#include <algorithm>
#include <bit>
#include <utility>

namespace cuantify {

int PitchRows::count() const { return std::popcount(bits[0]) + std::popcount(bits[1]); }

int32_t clampRow(int32_t p) { return std::clamp(p, 0, kPitchRows - 1); }

PitchRows allRows()
{
    PitchRows r;
    r.bits[0] = r.bits[1] = ~uint64_t{ 0 };
    return r;
}

PitchRows rowsBetween(int32_t a, int32_t b)
{
    PitchRows r;
    const int32_t low = clampRow((std::min)(a, b)), high = clampRow((std::max)(a, b));
    for (int32_t p = low; p <= high; ++p) r.add(p);
    return r;
}

RangeSpan spanTo(const RangeSpan& old, const PointerTime& p)
{
    if (!p.outside) return old;
    return { (std::min)(old.start, p.time), (std::max)(old.end, p.time), old.state };
}

RangePress shiftPress(bool boxOnly, const PitchLimit& l, const ShiftPoint& p)
{
    if (!boxOnly && !p.inside) return RangePress::Edge;
    return p.inside && l.takes(p.pitch) ? RangePress::Take : RangePress::Add;
}

void RangeRows::begin(RangePress press, int32_t pitch)
{
    dragging_ = true;
    from_     = clampRow(pitch);
    taking_   = press == RangePress::Take;
    if (press == RangePress::Every) limit_ = PitchLimit{};
    // a range with every pitch has none to add
    changing_ = press == RangePress::Fresh || taking_ || (press == RangePress::Add && limit_.on);
    if (!changing_) return;
    base_ = press == RangePress::Fresh ? PitchRows{} : limit_.on ? limit_.rows : allRows();
    limit_.on = true;
    dragTo(from_, PitchRows{});
}

bool RangeRows::dragTo(int32_t pitch, const PitchRows& shown)
{
    if (!dragging_ || !changing_) return false;
    PitchRows box = rowsBetween(from_, pitch) & shown;
    box.add(from_);
    const PitchRows next = taking_ ? base_ - box : base_ | box;
    if (next == limit_.rows) return false;
    limit_.rows = next;
    return true;
}

bool RangeRows::settle(bool boxOnly, const PitchRows& shown, bool noLength)
{
    if (!dragging_ || !changing_) return false;
    changing_ = false;
    const bool nothing = noLength || (limit_.rows & shown).empty();
    if (nothing || (!boxOnly && limit_.rows == allRows())) limit_ = PitchLimit{};
    return nothing;
}

bool RangeRows::spanChanged(const RangeSpan& now)
{
    const bool bothMoved = now.start != span_.start && now.end != span_.end;
    span_ = now;
    if (dragging_ || !bothMoved || !limit_.on) return false;
    limit_ = PitchLimit{};
    return true;
}

void RangeRows::comeBack(const RangeSpan& now)
{
    dragging_ = false;
    if (now.start != span_.start || now.end != span_.end) limit_ = PitchLimit{};
    span_ = now;
}

bool RangeRows::follow(const RangeStep& s, bool undo)
{
    const PitchRows& from = undo ? s.after : s.before;
    if (dragging_ || !limit_.on || !(limit_.rows == from) || !(span_ == s.span)) return false;
    limit_.rows = undo ? s.before : s.after;
    return true;
}

void RangeCopies::remember(uint64_t copy, const PitchLimit& l)
{
    forget(copy);
    if (l.on) items_.push_back({ copy, l });
}

PitchLimit RangeCopies::of(uint64_t copy) const
{
    for (const Item& i : items_) {
        if (i.copy == copy) return i.limit;
    }
    return PitchLimit{};
}

void RangeCopies::forget(uint64_t copy)
{
    for (Item& i : items_) {
        if (i.copy != copy) continue;
        i = items_.back();
        items_.pop_back();
        return;
    }
}

constexpr size_t kMaxRangeSteps = 256;

void RangeSteps::ran(RangeStep s)
{
    replaced(s.step, PitchRows{});
    if (items_.size() == kMaxRangeSteps) items_.erase(items_.begin());
    items_.push_back(std::move(s));
}

const RangeStep* RangeSteps::find(uint64_t step) const
{
    const auto i = std::find_if(items_.begin(), items_.end(), [&](const RangeStep& s) { return s.step == step; });
    return i == items_.end() ? nullptr : &*i;
}

void RangeSteps::join(uint64_t step, const PitchRows& now)
{
    const auto first = std::find_if(items_.begin(), items_.end(), [&](const RangeStep& s) { return s.step == step; });
    if (first == items_.end() || first->after == now) return;
    PitchRows at = first->after;
    std::vector<uint64_t> joined;
    for (auto i = first + 1; i != items_.end() && !(at == now); ++i) {
        if (i->view != first->view || !(i->span == first->span) || !(i->before == at)) continue;
        at = i->after;
        joined.push_back(i->step);
    }
    if (!(at == now)) return;
    first->after = now;
    std::erase_if(items_, [&](const RangeStep& s) { return std::find(joined.begin(), joined.end(), s.step) != joined.end(); });
}

void RangeSteps::replaced(uint64_t step, const PitchRows& now)
{
    const auto old = std::find_if(items_.begin(), items_.end(), [&](const RangeStep& s) { return s.step == step; });
    if (old == items_.end()) return;
    if (old->after == now) {
        for (auto i = old; i != items_.begin();) {
            --i;
            if (i->view != old->view || !(i->span == old->span) || !(i->after == old->before)) continue;
            i->after = old->after;
            break;
        }
    }
    items_.erase(old);
}

void RangeSteps::forgetView(uint64_t view)
{
    std::erase_if(items_, [&](const RangeStep& s) { return s.view == view; });
}

void RefusedEdits::add(uint64_t view, uint64_t range, const RangeSpan& s)
{
    viewDone(view);
    items_.push_back({ view, range, s });
}

bool RefusedEdits::holds(uint64_t view) const
{
    return std::any_of(items_.begin(), items_.end(), [&](const Item& i) { return i.view == view; });
}

bool RefusedEdits::holdsRange(uint64_t range) const
{
    return std::any_of(items_.begin(), items_.end(), [&](const Item& i) { return i.range == range; });
}

void RefusedEdits::changed(uint64_t range, const RangeSpan& now)
{
    std::erase_if(items_, [&](const Item& i) { return i.range == range && !(i.span == now); });
}

void RefusedEdits::rangeDone(uint64_t range)
{
    std::erase_if(items_, [&](const Item& i) { return i.range == range; });
}

void RefusedEdits::viewDone(uint64_t view)
{
    std::erase_if(items_, [&](const Item& i) { return i.view == view; });
}

namespace {

int hexDigit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// Reads the byte at `p`: 1 = a value, 0 = any byte, -1 = the end or no pattern. p is behind it then.
int nextByte(const char*& p, uint8_t& value)
{
    while (*p == ' ') ++p;
    if (*p == '?') {
        while (*p == '?') ++p;
        return 0;
    }
    const int high = hexDigit(*p), low = high < 0 ? -1 : hexDigit(p[1]);
    if (low < 0) return -1;
    value = static_cast<uint8_t>(high << 4 | low);
    p += 2;
    return 1;
}

} // namespace

size_t patternBytes(const char* pattern)
{
    size_t n = 0;
    uint8_t value = 0;
    while (nextByte(pattern, value) >= 0) ++n;
    return *pattern ? 0 : n;
}

bool patternMatches(const uint8_t* code, const char* pattern)
{
    uint8_t value = 0;
    for (int kind; (kind = nextByte(pattern, value)) >= 0; ++code) {
        if (kind == 1 && *code != value) return false;
    }
    return *pattern == 0;
}

size_t joinStripes(RowStripe* rows, size_t count)
{
    std::sort(rows, rows + count, [](const RowStripe& a, const RowStripe& b) { return a.top < b.top; });
    size_t n = 0;
    for (size_t i = 0; i < count; ++i) {
        if (rows[i].bottom <= rows[i].top) continue;
        if (n && rows[i].top <= rows[n - 1].bottom) {
            rows[n - 1].bottom = (std::max)(rows[n - 1].bottom, rows[i].bottom);
        } else {
            rows[n++] = rows[i];
        }
    }
    return n;
}

} // namespace cuantify
