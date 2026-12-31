#include "popup_layout.h"
#include "effects.h"

#include <algorithm>
#include <cmath>

namespace cuantify::fx {

namespace {

constexpr float kDiceWide = 28.0f;
constexpr float kCountWide = 98.0f;
constexpr float kLeft = 5.0f;
constexpr float kRight = kPopupWidth - kLeft;
constexpr float kGridLeftEnd = 515.0f;
constexpr double kDragWide = 150.0;
constexpr int32_t kGap = 7;                             // between the popup and the box
constexpr int32_t kEdge = 2;

} // namespace

std::vector<size_t> displayOrder(const Effect& e)
{
    // A pattern or mode leads. Time, gate, then accent stay in the same columns.
    const std::string_view id = e.id;
    std::vector<size_t> order;
    if (id == "chop") order = {0,4,1,2, 3,5,6,7};
    else if (id == "slice") order = {2,1,0,3};
    else if (id == "arp") order = {0,1,3,6, 2,8,7,4,5};
    else if (id == "run") order = {1,0,3,2, 6,7,8,4,5};
    else if (id == "roll") order = {1,0,3,2, 6,7,8,4,5};
    else if (id == "rhythm") order = {0,1,3,2};
    else if (id == "ornament") order = {0,2,1,3};
    else for (size_t i = 0; i < e.controls.size(); ++i) order.push_back(i);
    for (size_t i = 0; i < std::size(kFeel); ++i) order.push_back(e.controls.size()+i);
    return order;
}

bool effectHasEditor(const Effect& e)
{
    const std::string_view id = e.id;
    return id == "chop" || id == "arp" || id == "velocity" || id == "warp" || id == "slice" || id == "shape";
}

ChainLayout chainLayoutOf(std::span<const CardSpec> specs, bool /*anyChance*/)
{
    ChainLayout l;
    l.width       = kPopupWidth;
    l.preset      = {  18.0f, 6.0f, 126.0f, 25.0f };
    l.presetCopy  = { 147.0f, 6.0f,  22.0f, 25.0f };
    l.presetPaste = { 171.0f, 6.0f,  22.0f, 25.0f };
    l.count       = { 198.0f, 6.0f,  62.0f, 25.0f };
    l.original    = { 265.0f, 6.0f,  40.0f, 25.0f };
    l.preview     = { 305.0f, 6.0f,  40.0f, 25.0f };
    l.loop        = { 351.0f, 6.0f,  82.0f, 25.0f };
    l.capture     = { 439.0f, 6.0f,  90.0f, 25.0f };
    l.make        = { 535.0f, 6.0f,  54.0f, 25.0f };
    l.cancel      = { 594.0f, 6.0f,  25.0f, 25.0f };

    constexpr float kCardWidth = kRight - kLeft; // 614.0f
    constexpr float kFirstCardY = 39.0f;
    constexpr float kBtnYOffset = 3.0f;
    constexpr float kBtnH = 22.0f;
    constexpr float kBtnW = 22.0f;
    constexpr float kBtnGap = 2.0f;
    constexpr float kEditW = 64.0f;
    constexpr float kCellH = kRowPitch - 4.0f;   // 43.0f

    const bool multi = specs.size() > 1;
    bool anyEditor = false;
    float cardY = kFirstCardY;
    l.cards.reserve(specs.size());

    for (const CardSpec& spec : specs) {
        CardLayout c;
        c.header = { kLeft, cardY, kCardWidth, kCardHeaderH };
        c.badge  = { 10.0f, cardY + 5.0f, 18.0f, 18.0f };
        c.picker = { 34.0f, cardY + kBtnYOffset, 148.0f, kBtnH };

        float rx = kRight - 5.0f; // 614.0f
        const float by = cardY + kBtnYOffset;
        if (multi) {
            c.remove = { rx - kBtnW, by, kBtnW, kBtnH };
            rx -= kBtnW + kBtnGap;
        }
        c.collapse = { rx - kBtnW, by, kBtnW, kBtnH };
        rx -= kBtnW + kBtnGap;
        if (multi) {
            c.down = { rx - kBtnW, by, kBtnW, kBtnH };
            rx -= kBtnW + kBtnGap;
            c.up = { rx - kBtnW, by, kBtnW, kBtnH };
            rx -= kBtnW + kBtnGap;
        }
        c.bypass = { rx - kBtnW, by, kBtnW, kBtnH };
        rx -= kBtnW + kBtnGap;
        c.paste = { rx - kBtnW, by, kBtnW, kBtnH };
        rx -= kBtnW + kBtnGap;
        c.copy = { rx - kBtnW, by, kBtnW, kBtnH };
        rx -= kBtnW + kBtnGap;

        const bool hasEditor = spec.effect && effectHasEditor(*spec.effect);
        if (hasEditor) {
            c.edit = { rx - kEditW, by, kEditW, kBtnH };
        }

        float cardBottom = cardY + kCardHeaderH;
        if (spec.effect) {
            const auto order = displayOrder(*spec.effect);
            const size_t count = spec.effect->controls.size();
            c.cells.resize(count);
            if (!spec.collapsed && count > 0) {
                const float bodyY = cardBottom;
                const bool pattern = spec.effect->controls[order[0]].kind == ControlKind::Pattern;
                const float w4Pat[4]  = { 170.0f, 148.0f, 148.0f, 148.0f };
                const float w4Even[4] = { 154.0f, 153.0f, 153.0f, 154.0f };
                const float w3[3]     = { 205.0f, 204.0f, 205.0f };
                const float w5[5]     = { 123.0f, 123.0f, 123.0f, 123.0f, 122.0f };
                const float* row0W = count == 3 ? w3 : count >= 9 ? w5 : (pattern ? w4Pat : w4Even);
                const size_t firstCount = count == 3 ? 3 : count >= 9 ? 5 : (std::min)(size_t{4}, count);
                float x = kLeft;
                for (size_t i = 0; i < firstCount; ++i) {
                    c.cells[order[i]] = { x, bodyY + 2.0f, row0W[i], kCellH };
                    x += row0W[i];
                }
                const size_t rows = count > firstCount ? 2 : 1;
                if (rows == 2) {
                    const float* row1W = count >= 9 ? w4Even : (pattern ? w4Pat : w4Even);
                    x = kLeft;
                    for (size_t i = firstCount; i < count; ++i) {
                        const size_t col = i - firstCount;
                        c.cells[order[i]] = { x, bodyY + kRowPitch + 2.0f, row1W[col], kCellH };
                        x += row1W[col];
                    }
                }
                cardBottom = bodyY + kRowPitch * static_cast<float>(rows);
            }
            if (hasEditor && spec.editorOpen && !anyEditor) {
                anyEditor = true;
                c.editor = { kLeft, cardBottom, kCardWidth, kEditorHeight };
                cardBottom += kEditorHeight;
            }
        }
        c.card = { kLeft, cardY, kCardWidth, cardBottom - cardY };
        cardY = cardBottom + kCardGap;
        l.cards.push_back(std::move(c));
    }

    const float fy = cardY;
    l.footer = { 0.0f, fy, kPopupWidth, kFooterHeight };
    l.feel   = { 5.0f, fy + 5.0f, 54.0f, 26.0f };
    l.feelCells = {
        {  65.0f, fy + 4.0f, 122.0f, 28.0f },
        { 191.0f, fy + 4.0f, 128.0f, 28.0f },
        { 323.0f, fy + 4.0f, 134.0f, 28.0f },
    };
    l.dice = { 463.0f, fy + 5.0f, 28.0f, 26.0f };
    l.add  = { 497.0f, fy + 5.0f, 122.0f, 26.0f };
    l.height = fy + kFooterHeight;
    return l;
}

PopupLayout layoutOf(const Effect& e)
{
    PopupLayout l;
    l.picker   = {  18, 6, 134, 25 };
    l.page     = { 158, 6,  86, 25 };
    l.original = { 250, 6,  44, 25 };
    l.preview  = { 294, 6,  44, 25 };
    l.loop     = { 344, 6,  88, 25 };
    l.capture  = { 438, 6,  94, 25 };
    l.make     = { 538, 6,  52, 25 };
    l.cancel   = { 594, 6,  25, 25 };
    const std::string_view id = e.id;
    const bool grid = id == "chop" || id == "arp" || id == "velocity" || id == "warp" || id == "slice" || id == "shape";

    const float top = kTabsHeight + 4.0f, height = kRowPitch - 4.0f;
    l.count = { kRight - kCountWide, top, kCountWide, height };
    const auto order = displayOrder(e);
    const size_t count = e.controls.size(), first = (std::min)(size_t(4), count);
    l.cells.resize(order.size());
    if (first == 3) {
        const float w = (kGridLeftEnd - kLeft) / 3.0f;
        for (size_t i = 0; i < first; ++i)
            l.cells[order[i]] = { kLeft + w * float(i), top, w, height };
    } else {
        const bool pattern = e.controls[order[0]].kind == ControlKind::Pattern;
        const float widths[4] = { pattern ? 141.0f : 129.0f, pattern ? 123.0f : 127.0f, pattern ? 123.0f : 127.0f, pattern ? 123.0f : 127.0f };
        float x = kLeft;
        for (size_t i = 0; i < first; ++i) {
            l.cells[order[i]] = { x, top, widths[i], height };
            x += widths[i];
        }
    }
    for (size_t i = first; i < count; ++i) {
        if (i < 8) {
            const Area& above = l.cells[order[i - 4]];
            l.cells[order[i]] = { above.x, top + kRowPitch, above.w, height };
        } else {
            l.cells[order[i]] = { l.count.x, top + kRowPitch, l.count.w, height };
        }
    }
    const float bottom = top + kRowPitch * (count > first ? 2 : 1);
    l.feel = { 7.0f, bottom + 9.0f, 80.0f, 25.0f };
    if (grid) {
        l.grid = { l.count.x, bottom + 9.0f, l.count.w, 25.0f };
        l.dice = { 485.0f, bottom + 9.0f, kDiceWide, 25.0f };
        const float widths[3] = { 129.0f, 129.0f, 130.0f };
        float x = 93.0f;
        for (size_t i = 0; i < 3; ++i) {
            l.cells[count + i] = { x, bottom, widths[i], height };
            x += widths[i];
        }
    } else {
        l.grid = { l.count.x, bottom + 9.0f, 0.0f, 25.0f };
        l.dice = { 555.0f, bottom + 9.0f, 30.0f, 25.0f };
        const float widths[3] = { 140.0f, 141.0f, 141.0f };
        float x = 93.0f;
        for (size_t i = 0; i < 3; ++i) {
            l.cells[count + i] = { x, bottom, widths[i], height };
            x += widths[i];
        }
    }
    return l;
}

int32_t optionOf(const Control& c, double value)
{
    if (c.kind == ControlKind::Choice) return static_cast<int32_t>(value);
    for (size_t i = 0; i < c.options.size(); ++i) if (patternBits(c.options[i]) == value) return static_cast<int32_t>(i);
    return -1;
}

double valueOfOption(const Control& c, int32_t option)
{
    return c.kind == ControlKind::Pattern ? patternBits(c.options[static_cast<size_t>(option)]) : static_cast<double>(option);
}

Lit litOf(const Control& c, double value)
{
    if (c.kind != ControlKind::Number) {
        const int32_t at = optionOf(c, value);
        const double n = static_cast<double>(c.options.size());
        return at < 0 || n <= 0.0 ? Lit{} : Lit{ at / n, (at + 1) / n };
    }
    if (c.max <= c.min) return {};
    const double at = std::clamp((value - c.min) / (c.max - c.min), 0.0, 1.0);
    if (c.min >= 0.0) return { 0.0, at };
    const double zero = -c.min / (c.max - c.min);       // both ways from its zero
    return { (std::min)(zero, at), (std::max)(zero, at) };
}

double dragged(const Control& c, double value, float dx)
{
    return validValue(c, std::clamp(value + dx / kDragWide * (c.max - c.min), c.min, c.max));
}

Spot spotFor(const Surroundings& s, int32_t w, int32_t h, const Spot& now, bool reshaped)
{
    // What is out of sight needs no room.
    const PxRect& v = s.shown;
    const auto seen = [&](const PxRect& r) {
        return PxRect{ std::clamp(r.l, v.l, v.r), std::clamp(r.t, v.t, v.b), std::clamp(r.r, v.l, v.r), std::clamp(r.b, v.t, v.b) };
    };
    const PxRect box = seen(s.box), all = seen(s.ghost.r > s.ghost.l ? unionRect(s.box, s.ghost) : s.box);
    const auto along = [](int32_t at, int32_t size, int32_t from, int32_t to) { return (std::max)(from + kEdge, (std::min)(at, to - size - kEdge)); };
    const auto hasRoom = [&](const PxRect& p) { return p.l >= s.window.l && p.r <= s.window.r && p.t >= (std::max)(v.t, s.window.t) && p.b <= s.window.b; };
    if (now.side != Side::None && !reshaped) {
        const PxRect p{ now.x, now.y, now.x + w, now.y + h };
        if (hasRoom(p) && !(p.l < all.r && p.r > all.l && p.t < all.b && p.b > all.t)) return now;
    }
    const int32_t x = along(box.l, w, v.l, v.r), y = along(box.t, h, v.t, v.b);
    const Spot spots[] = { { Side::Above, x, all.t - h - kGap }, { Side::Below, x, all.b + kGap }, { Side::Right, all.r + kGap, y }, { Side::Left, all.l - w - kGap, y } };
    constexpr double kLeaning[] = { 0.0, 0.2, 1.2, 1.4 }, kNoRoom = 1000.0, kOutside = 2.5, kBetter = 1.0;

    double cost[4];
    size_t best = 0, at = 4;
    for (size_t i = 0; i < 4; ++i) {
        const PxRect p{ spots[i].x, spots[i].y, spots[i].x + w, spots[i].y + h };
        cost[i] = kLeaning[i];
        if (!hasRoom(p)) cost[i] += kNoRoom;
        const int32_t out = (std::max)({ 0, v.l - p.l, p.r - v.r, p.b - v.b });
        if (out > 0) cost[i] += kOutside + (std::min)(1.0, static_cast<double>(out) / h);   // over the keyboard or a controller lane, or further
        for (const PxRect& n : s.notes) if (n.l < p.r && n.r > p.l && n.t < p.b && n.b > p.t) cost[i] += 1.0;
        if (cost[i] < cost[best]) best = i;
        if (spots[i].side == now.side) at = i;
    }
    if (at < 4 && cost[at] < kNoRoom && cost[at] <= cost[best] + kBetter) best = at;
    Spot spot = spots[best];
    if (cost[best] >= kNoRoom) spot = { Side::None, x, (std::max)(v.t, (std::min)(v.b + kGap, s.window.b - h - kEdge)) };   // the controller lane
    return spot;
}

} // namespace cuantify::fx
