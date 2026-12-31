#include "listening.h"

#include <cmath>

namespace cuantify::fx {

namespace {

constexpr uint64_t kPaceMs  = 100;                      // the notes are written at most this often
constexpr uint64_t kBeginMs = 1500;                     // Cubase begins to play a moment after it was asked
constexpr double   kSamePlace = 0.01;                   // a locator goes through seconds and back

bool same(double a, double b) { return std::fabs(a - b) < kSamePlace; }

} // namespace

Turn Heard::next(Row row, bool wanted, uint32_t version, uint64_t nowMs)
{
    if (wanted && !wanted_) no_ = false;                // it plays again: another try
    wanted_ = wanted;
    if (inPart_) {
        if (row == Row::Covered || row == Row::None) return Turn::Leave;
        if (row == Row::Undone) {                       // the user's Undo: silent until he turns something or plays again
            inPart_  = false;
            no_      = true;
            version_ = version;
            return Turn::Rest;
        }
        if (!wanted) return Turn::TakeBack;
        return version_ == version || nowMs - at_ < kPaceMs ? Turn::Rest : Turn::Rewrite;
    }
    if (!wanted || (no_ && version_ == version)) return Turn::Rest;
    no_ = false;
    return Turn::Write;
}

bool Loop::ours(const Transport& now) const { return same(now.left, left_) && same(now.right, right_); }

Orders Loop::begin(const Transport& now, double left, double right, uint64_t nowMs, bool cursorBack)
{
    on_     = true;
    back_   = cursorBack;
    seen_   = now.playing;
    since_  = nowMs;
    before_ = now;
    left_   = left;
    right_  = right;
    Orders o;
    o.locators = true;
    o.left     = left;
    o.right    = right;
    o.setCycle = !now.cycle;
    o.cycle    = true;
    o.locate   = !now.playing || now.position < left || now.position >= right;     // it plays on when it is in the box already
    o.position = left;
    o.play     = !now.playing;
    return o;
}

bool Loop::follow(const Transport& now, double left, double right, uint64_t nowMs, Orders& out)
{
    out = {};
    if (now.playing) seen_ = true;
    else if (seen_ || nowMs - since_ > kBeginMs) return false;
    if ((!same(left, left_) || !same(right, right_)) && ours(now)) {
        out.locators = true;
        out.left     = left_  = left;
        out.right    = right_ = right;
    }
    return true;
}

Orders Loop::end(const Transport& now, bool late)
{
    Orders o;
    if (!on_) return o;
    on_ = false;
    if (late && !ours(now)) return o;
    o.locators = ours(now) && !(same(before_.left, left_) && same(before_.right, right_));
    o.left     = before_.left;
    o.right    = before_.right;
    o.setCycle = !before_.cycle && now.cycle;
    o.cycle    = false;
    if (late) return o;
    o.stop     = !before_.playing && now.playing;
    // The cursor too, unless the user has put it somewhere else since.
    o.locate   = back_ && !before_.playing && now.position >= left_ - kSamePlace && now.position <= right_ + kSamePlace;
    o.position = before_.position;
    return o;
}

} // namespace cuantify::fx
