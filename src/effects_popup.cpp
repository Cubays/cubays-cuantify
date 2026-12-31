#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "effects_popup.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <vector>
#include "effects/grid_editor.h"
#include "effects/popup_layout.h"

namespace cuantify::fxpopup {

namespace {

using fx::Area;
using fx::Control;
using fx::ControlKind;

constexpr float kRow      = 25.0f;                      // list row height
constexpr float kListLeft = 26.0f;                      // room for checkmark
constexpr float kSepH     = 8.0f;                       // preset menu separator band
constexpr float kHeadH    = 20.0f;                      // preset menu section heading
constexpr int   kArrow = 0, kHand = 1, kSizeWE = 4;     // canvasSetCursor

const CuHost*     H = nullptr;
const CuPopupApi* g_api = nullptr;
Actions           g_do{};
View              g_view;
fx::ChainLayout   g_layout;

struct Pointer { float x = -1.0f, y = -1.0f; bool inside = false; };

struct Main {
    fx::GridEditor grid;
    size_t   editingSlot = SIZE_MAX;
    bool     moving = false, pinned = false;
    float    gripX = 0, gripY = 0;
    int      curvePoint = -1;
    CuCanvas canvas = nullptr;
    CuView   view   = nullptr;
    int32_t  x = 0, y = 0;
    Pointer  at;
    bool     dragging = false;
    bool     dragFeel = false;
    size_t   dragSlot = 0;
    size_t   dragCtrl = 0;
    double   from     = 0.0;
    float    fromX    = 0.0f;
} g_main;

bool zh = false;

struct List {
    CuCanvas  canvas = nullptr;
    size_t    mode = kPickerList;                       // kPickerList, kPresetList, or control index
    size_t    slot = 0;
    int32_t   marked = -1;
    ULONGLONG closedAt = 0;
    size_t    closedMode = kPickerList;
    size_t    closedSlot = 0;
} g_list;

CuRect rectOf(const Area& a) { return { a.x, a.y, a.w, a.h }; }
CuColor style(CuColorRole role) { return H->styleColor(role); }
CuColor colOr(CuColorRole role, CuColor fallback)
{
    const CuColor c = style(role);
    return c == 0xFFFF00FFu ? fallback : c;
}
CuColor loopColour() { return H->skinColor("sequencer.cycle", style(CU_COL_ACCENT)); }
CuColor over(CuColor surface, float white) { return cuOverlay(surface, CU_WHITE, white); }
float luminance(CuColor col)
{
    return 0.299f * ((col >> 16) & 0xFFu) + 0.587f * ((col >> 8) & 0xFFu) + 0.114f * (col & 0xFFu);
}
CuColor contrastInk(CuColor fill)
{
    return luminance(fill) > 145.0f ? cuOverlay(fill, CU_BLACK, 0.82f) : CU_WHITE;
}

bool validSlot(size_t s) { return s < g_view.slots.size() && g_view.slots[s].effect != nullptr; }
const SlotView* slotPtr(size_t s) { return validSlot(s) ? &g_view.slots[s] : nullptr; }
const SlotView* activeSlot() { return slotPtr(g_view.activeSlot < g_view.slots.size() ? g_view.activeSlot : 0); }
const SlotView* editorSlot() { return g_main.editingSlot < g_view.slots.size() ? slotPtr(g_main.editingSlot) : nullptr; }
float editorY()
{
    return g_main.editingSlot < g_layout.cards.size() ? g_layout.cards[g_main.editingSlot].editor.y : 0.0f;
}
bool slotIsArp(const SlotView* s) { return s && s->effect && std::string_view(s->effect->id) == "arp"; }
bool slotIsSlice(const SlotView* s) { return s && s->effect && std::string_view(s->effect->id) == "slice"; }
bool slotApplies(const SlotView& s, size_t i) { return i < s.applies.size() ? s.applies[i] : true; }
double slotValue(const SlotView& s, size_t i) { return i < s.values.size() ? s.values[i] : 0.0; }
double feelValue(size_t i) { return i < g_view.feel.size() ? g_view.feel[i] : 0.0; }

// --- drawing primitives ------------------------------------------------------------------------------------------------

void line(CuCanvas c, float x1, float y1, float x2, float y2, CuColor col, float width = 1.5f)
{
    H->drawLine(c, { x1, y1 }, { x2, y2 }, col, width);
}

void drawChevron(CuCanvas c, const Area& a, int dir, CuColor col)
{
    // dir: 0=up arrow (reorder), 1=down arrow (reorder), 2=down chevron (expanded), 3=right chevron (collapsed)
    const float cx = a.x + a.w * 0.5f;
    const float cy = a.y + a.h * 0.5f;
    if (dir == 0) {
        line(c, cx, cy + 4.0f, cx, cy - 3.5f, col, 1.3f);
        line(c, cx - 3.0f, cy - 0.5f, cx, cy - 3.5f, col, 1.3f);
        line(c, cx, cy - 3.5f, cx + 3.0f, cy - 0.5f, col, 1.3f);
    } else if (dir == 1) {
        line(c, cx, cy - 4.0f, cx, cy + 3.5f, col, 1.3f);
        line(c, cx - 3.0f, cy + 0.5f, cx, cy + 3.5f, col, 1.3f);
        line(c, cx, cy + 3.5f, cx + 3.0f, cy + 0.5f, col, 1.3f);
    } else if (dir == 2) {
        line(c, cx - 3.5f, cy - 1.5f, cx, cy + 2.0f, col, 1.3f);
        line(c, cx, cy + 2.0f, cx + 3.5f, cy - 1.5f, col, 1.3f);
    } else {
        line(c, cx - 1.5f, cy - 3.5f, cx + 2.0f, cy, col, 1.3f);
        line(c, cx + 2.0f, cy, cx - 1.5f, cy + 3.5f, col, 1.3f);
    }
}

void drawCopyIcon(CuCanvas c, const Area& a, CuColor ink)
{
    const float ox = a.x + (a.w - 11.0f) * 0.5f;
    const float oy = a.y + (a.h - 12.5f) * 0.5f;
    line(c, ox, oy + 7.5f, ox, oy + 0.5f, ink, 1.3f);
    line(c, ox, oy + 0.5f, ox + 7.0f, oy + 0.5f, ink, 1.3f);
    line(c, ox + 7.0f, oy + 0.5f, ox + 7.0f, oy + 2.5f, ink, 1.3f);
    H->drawStrokeRect(c, { ox + 3.0f, oy + 3.5f, 8.0f, 9.0f }, ink, 1.3f, 1.3f);
}

void drawPasteIcon(CuCanvas c, const Area& a, CuColor ink)
{
    const float cx = a.x + a.w * 0.5f;
    const float top = a.y + (a.h - 12.0f) * 0.5f;
    H->drawStrokeRect(c, { cx - 4.5f, top + 1.5f, 9.0f, 10.5f }, ink, 1.3f, 1.3f);
    H->drawFillRect(c, { cx - 2.3f, top, 4.6f, 2.8f }, ink, 0.8f);
    line(c, cx, top + 4.6f, cx, top + 9.2f, ink, 1.2f);
    line(c, cx - 2.2f, top + 7.2f, cx, top + 9.4f, ink, 1.2f);
    line(c, cx + 2.2f, top + 7.2f, cx, top + 9.4f, ink, 1.2f);
}

void drawSteps(CuCanvas c, float x, float y, const std::string& steps, CuColor text, bool muted = false)
{
    const CuColor panel = style(CU_COL_PANEL);
    const CuColor hitCol = muted ? cuOverlay(panel, style(CU_COL_TEXT_DIM), 0.45f)
                                 : cuOverlay(text, style(CU_COL_ACCENT), 0.55f);
    for (size_t i = 0; i < steps.size(); ++i) {
        const bool hit = steps[i] == '1';
        const float h = hit ? 10.0f : 3.0f;
        const CuColor offCol = over(panel, (i / 4) % 2 == 0 ? 0.18f : 0.11f);
        H->drawFillRect(c, { x, y - h / 2.0f, 4.0f, h }, hit ? hitCol : offCol, 1.0f);
        x += i % 4 == 3 ? 7.0f : 5.5f;
    }
}

// Balanced 3x5 effect picker menu (15 effects). Ornament and Sparkle are intentionally hidden from the picker only.
struct Entry { const char* id; const char* label; const char* english; };
constexpr Entry menu[] = {
    // Rhythm / 节奏
    {"chop","切和弦","Chop"}, {"arp","琶音","Arp"}, {"roll","连打","Roll"},
    {"rhythm","节奏","Rhythm"}, {"warp","速度曲线","Time Warp"},
    // Melody / 旋律
    {"run","跑音","Run"}, {"follow","和弦跟随","Follow"}, {"harmony","和声","Harmony"},
    {"bass","低音","Bass"}, {"connect","连接","Connect"},
    // Variation / 变化
    {"slice","局部变奏","Slice"}, {"shape","轮廓","Shape"}, {"velocity","力度曲线","Velocity"},
    {"recombine","重组","Recombine"}, {"seed","随机","Seed"},
};
constexpr int kRows = 5, kEntries = int(std::size(menu));
constexpr float kColumn = 176.0f, kHead = 30.0f, kItem = 29.0f;

const Entry* findEntry(std::string_view id)
{
    for (const auto& item : menu) if (item.id == id) return &item;
    return nullptr;
}

const char* tr(const char* en)
{
    if (!zh) return en;
    static constexpr const char* labels[][2] = {
        // Unified parameter & effect names
        {"Rhythm","节奏型"},{"Gate","音长"},{"Accent","重音"},{"Length","时值"},{"Max len","音长基准"},
        {"Duration","时值处理"},{"Length var","音长变化"},{"Velocity var","力度变化"},
        {"Vel spread","力度跨度"},{"Vel contour","力度走向"},{"Chance","触发概率"},
        {"Swing","摇摆"},{"Rotate","旋转"},{"Order","顺序"},{"Method","方式"},{"Rate","速率"},
        {"Octaves","八度"},{"Repeat","重复"},{"Chord","和弦"},{"Direction","方向"},
        {"Curve","曲线"},{"Accel","加减速"},{"Motion","速度模式"},{"Style","风格"},
        {"Start vel","起始力度"},{"End vel","结束力度"},{"Notes","取音"},{"Notes out","音符数"},
        {"Stride","间隔级数"},{"Climb","移调"},{"Depth","深度"},{"End rate","结束速率"},
        {"Decay","衰减"},{"Bounce","弹跳"},{"Range","范围"},{"Slice","处理"},{"Width","宽度"},
        {"Active","生效位置"},{"Hits","连击"},{"Cycle","周期"},{"Steps","步数"},{"Mix","混合"},
        {"Density","密度"},{"Height","高度"},{"Placement","位置"},{"Kind","类型"},{"Count","数量"},
        {"Target","目标"},{"Timing","起音偏移"},{"Velocity","力度"},{"Drawn","手绘"},
        {"Pulses","击数"},{"Voices","声部上限"},{"Drift","偏移"},{"Voice","声部"},{"Guide","依据"},
        {"Pattern","走向"},{"Property","重排对象"},{"Ends","首尾"},{"Pitch","音高"},{"Lock","锁定"},
        {"Include","参与"},{"Time Warp","速度曲线"},{"Ornament","装饰音"},{"Sparkle","闪光"},
        // Effect names (fallback when an effect is hidden from menu[])
        {"Chop","切和弦"},{"Arp","琶音"},{"Roll","连打"},{"Run","跑音"},{"Follow","和弦跟随"},
        {"Harmony","和声"},{"Bass","低音"},{"Connect","连接"},{"Recombine","重组"},{"Seed","随机"},
        {"Shape","轮廓"},
        // Option values
        {"Shuffle","洗牌"},{"Reverse","倒序"},{"To next","延至下音"},{"One step","一个步长"},
        {"Up","上行"},{"Down","下行"},{"Up / Down","来回"},{"Jump","跳进"},{"Restart","重新开始"},
        {"Continue","继续"},{"Fill","铺满"},{"Scale","音阶"},{"Chromatic","半音"},{"Even","均匀"},
        {"Ramp","渐变"},{"Ball","弹跳"},{"Auto","自动"},{"Flat","平稳"},{"Louder","渐强"},
        {"Softer","渐弱"},{"Arch","拱形"},{"Natural","自然"},{"All","全部"},{"On beat","正拍"},
        {"Long","长音"},{"Nearest","最近"},{"Retrigger","重复触发"},{"1 beat","1 拍"},
        {"2 beats","2 拍"},{"4 beats","4 拍"},{"8 beats","8 拍"},{"Faster","加快"},
        {"Slower","减慢"},{"Wave","波浪"},{"Rise","上行"},{"Fall","下行"},{"Stretch","拉伸"},
        {"Keep","保留"},{"Upper","上方音"},{"Octave","八度"},{"Trill","颤音"},{"Phrases","乐句开头"},
        {"Free","自由"},{"Offbeats","反拍"},{"Gaps","空隙"},{"Late","靠后"},{"Early","靠前"},
        {"3rd below","下三度"},{"3rd above","上三度"},{"6th below","下六度"},{"6th above","上六度"},
        {"Octave down","下八度"},{"Interval","音程"},{"Root","根音"},{"Fifths","根五交替"},
        {"Passing","经过音"},{"Octave jump","八度跳"},
        // UI chrome
        {"Back","返回"},{"Trigger","触发"},{"Degree","级数"},{"Ratchet","细分"},{"Reset","重置"},
        {"Replace","替换"},{"Add","新增"},{"Limit","已达上限"},{"No match","未匹配"},{"No fit","无法重排"},
        {"Feel","人味"},{"Draw","绘制"},{"Custom","自定义"},{"Dry","原音"},{"Wet","效果"},
        {"Loop","循环试听"},{"Save group","存为音符组"},{"Apply","写入"},{"Preset","预设"},
        {"Bypassed","已旁通"},{"Save as\xE2\x80\xA6","另存为\xE2\x80\xA6"},{"Update","更新当前预设"},
        {"Rename\xE2\x80\xA6","重命名\xE2\x80\xA6"},{"Delete","删除"},{"Saved presets","已存预设"},
        {"Copy chain","复制整链"},{"Paste chain","粘贴整链"},
        {"+ Add effect","+ 添加效果"},{"Max 4","已满 4 个"},{"(None)","（无）"},{"Bar end","小节尾"},
    };
    for (const auto& pair : labels) if (std::string_view(en) == pair[0]) return pair[1];
    return en;
}

const char* effectDisplayName(const fx::Effect& e)
{
    if (const Entry* item = findEntry(e.id)) return zh ? item->label : item->english;
    return tr(e.name);
}

const char* parameterName(const Control& c)
{
    return tr(c.name);
}

const char* optionLabel(const fx::Effect& e, const Control& c, const char* raw)
{
    if (std::string_view(e.id) == "sparkle" && std::string_view(c.id) == "rhythm" && std::string_view(raw) == "Ends") {
        return tr("Bar end");
    }
    return tr(raw);
}

void drawEffectIcon(CuCanvas c, std::string_view id, const char* fallbackIcon, float x, float y, CuColor ink)
{
    const auto bar = [&](float dx, float dy, float w, float h) { H->drawFillRect(c, { x + dx, y + dy, w, h }, ink, 0.8f); };
    const auto stroke = [&](float a, float b, float d, float e) { line(c, x + a, y + b, x + d, y + e, ink); };
    if (id == "velocity" || id == "rhythm" || id == "roll") {
        for (int i = 0; i < 4; ++i) {
            const float h = id == "velocity" ? 4 + i * 3.f : id == "roll" ? 9.f : i % 2 ? 6.f : 12.f;
            bar(1 + 4.f * i, 14 - h, 2, h);
        }
    } else if (id == "arp") {
        bar(1.5f, 11.0f, 3.5f, 2.5f); bar(6.25f, 6.75f, 3.5f, 2.5f); bar(11.0f, 2.5f, 3.5f, 2.5f);
    } else if (id == "run") {
        for (int i = 0; i < 4; ++i) bar(1.0f + i * 3.2f, 11.5f - i * 2.8f, 3.0f, 2.2f);
        stroke(2.0f, 9.5f, 13.0f, 1.5f);
    } else if (id == "follow") {
        const CuColor guide = cuOverlay(style(CU_COL_BACKGROUND), ink, 0.45f);
        bar(1.5f, 3.0f, 5.5f, 2.5f); bar(9.0f, 1.5f, 5.5f, 2.5f);
        H->drawFillRect(c, { x + 1.5f, y + 9.0f, 13.0f, 1.5f }, guide, 0.7f);
        H->drawFillRect(c, { x + 1.5f, y + 12.5f, 13.0f, 1.5f }, guide, 0.7f);
    } else if (id == "shape") {
        stroke(1, 12, 5, 4); stroke(5, 4, 10, 12); stroke(10, 12, 15, 5);
    } else if (id == "warp") {
        constexpr int kSegs = 8;
        float px = x + 1.5f, py = y + 12.5f;
        for (int i = 1; i <= kSegs; ++i) {
            const float t = static_cast<float>(i) / kSegs;
            const float nx = x + 1.5f + 13.0f * t;
            const float ny = y + 12.5f - 9.0f * (3.0f * t * t - 2.0f * t * t * t);
            H->drawLine(c, { px, py }, { nx, ny }, ink, 1.6f);
            px = nx;
            py = ny;
        }
    } else if (id == "bass") {
        bar(1, 13, 14, 2); stroke(8, 1, 8, 10); stroke(4, 6, 8, 10); stroke(8, 10, 12, 6);
    } else if (id == "connect") {
        bar(1, 12, 5, 3); bar(10, 1, 5, 3); stroke(5, 11, 11, 5);
    } else if (id == "harmony") {
        for (int i = 0; i < 3; ++i) bar(1, 2 + i * 5.f, 10, 2);
        bar(13, 1, 1.5f, 14);
    } else if (id == "slice") {
        H->drawStrokeRect(c, { x + 1, y + 4, 14, 8 }, ink, 1, 1.5f);
        bar(5, 1, 1.5f, 14); bar(10, 1, 1.5f, 14);
    } else if (id == "recombine") {
        stroke(1, 3, 4, 3); stroke(4, 3, 12, 13); stroke(12, 13, 15, 13);
        stroke(1, 13, 4, 13); stroke(4, 13, 6, 10); stroke(10, 6, 12, 3); stroke(12, 3, 15, 3);
        stroke(12, 1, 15, 3); stroke(12, 5, 15, 3); stroke(12, 11, 15, 13); stroke(12, 15, 15, 13);
    } else if (id == "ornament") {
        H->drawFillRect(c, { x + 1.5f, y + 9.5f, 3.5f, 2.8f }, ink, 1.4f);
        line(c, x + 4.5f, y + 5.0f, x + 4.5f, y + 11.0f, ink, 1.2f);
        line(c, x + 3.0f, y + 7.5f, x + 6.5f, y + 5.0f, ink, 1.0f);
        line(c, x + 4.5f, y + 13.5f, x + 9.0f, y + 13.5f, ink, 1.0f);
        H->drawFillRect(c, { x + 8.5f, y + 8.5f, 5.5f, 4.0f }, ink, 2.0f);
        line(c, x + 13.2f, y + 2.0f, x + 13.2f, y + 10.5f, ink, 1.5f);
    } else if (id == "sparkle") {
        line(c, x + 7.0f, y + 2.0f, x + 7.0f, y + 14.0f, ink, 1.6f);
        line(c, x + 1.0f, y + 8.0f, x + 13.0f, y + 8.0f, ink, 1.6f);
        H->drawFillRect(c, { x + 5.25f, y + 6.25f, 3.5f, 3.5f }, ink, 1.75f);
        line(c, x + 12.5f, y + 1.5f, x + 12.5f, y + 5.5f, ink, 1.1f);
        line(c, x + 10.5f, y + 3.5f, x + 14.5f, y + 3.5f, ink, 1.1f);
    } else if (fallbackIcon) {
        H->drawIcon(c, { x, y, 16, 16 }, H->iconGlyph(fallbackIcon), ink, 16);
    }
}

void arrow(CuCanvas c, const Area& a, CuColor col)
{
    H->drawIcon(c, { a.right() - 16.0f, a.y, 12.0f, a.h }, H->iconGlyph("popupArrowIcon"), col, 9.0f);
}

enum class BoxStyle { Normal, Active, Field, Accent, Subtle };

CuColor drawButtonBox(CuCanvas c, const Area& a, BoxStyle kind = BoxStyle::Normal, bool enabled = true)
{
    const bool hot = enabled && !g_main.dragging && g_main.at.inside && a.holds(g_main.at.x, g_main.at.y);
    CuColor fill = style(CU_COL_BUTTON_ZONE);
    CuColor border = style(CU_COL_DIVIDER);
    CuColor ink = style(CU_COL_TEXT);
    if (!enabled) {
        fill = style(CU_COL_PANEL);
        border = colOr(CU_COL_POPUP_BORDER, style(CU_COL_DIVIDER));
        ink = style(CU_COL_TEXT_DISABLED);
    } else if (kind == BoxStyle::Active) {
        fill = style(CU_COL_SELECTION);
        border = colOr(CU_COL_SELECTION_BORDER, style(CU_COL_TEXT_DIM));
        ink = CU_WHITE;
    } else if (kind == BoxStyle::Field) {
        fill = style(CU_COL_FIELD);
    } else if (kind == BoxStyle::Subtle) {
        fill = style(CU_COL_PANEL);
        border = colOr(CU_COL_BUTTON_BORDER, style(CU_COL_POPUP_BORDER));
        ink = style(CU_COL_GLYPH);
    } else if (kind == BoxStyle::Accent) {
        fill = cuOverlay(style(CU_COL_FIELD), style(CU_COL_ACCENT), 0.42f);
        border = cuOverlay(style(CU_COL_DIVIDER), style(CU_COL_ACCENT), 0.60f);
        ink = CU_WHITE;
    }
    H->drawFillRect(c, rectOf(a), hot ? over(fill, 0.05f) : fill, 3.0f);
    H->drawStrokeRect(c, { a.x + 0.5f, a.y + 0.5f, a.w - 1.0f, a.h - 1.0f }, border, 3.0f, 1.0f);
    return ink;
}

bool parameterIcon(CuCanvas c, const Control& control, float x, float y, CuColor ink)
{
    const auto bar = [&](float dx, float dy, float w, float h) { H->drawFillRect(c, { x + dx, y + dy, w, h }, ink, 0.5f); };
    const std::string_view id = control.id;
    if (id == "rate" || id == "size") {
        bar(1, 2, 1.5f, 9); bar(6, 4, 1.5f, 7); bar(11, 2, 1.5f, 9);
    } else if (id == "gate") {
        bar(1, 4, 11, 5); bar(11, 2, 1, 9);
    } else if (id == "accent") {
        bar(1, 7, 2, 4); bar(5, 4, 2, 7); bar(9, 1, 2, 10);
    } else if (control.kind == ControlKind::Pattern) {
        bar(1, 3, 2, 8); bar(5, 5, 2, 4); bar(9, 3, 2, 8);
    } else {
        return false;
    }
    return true;
}

std::string readingText(const fx::Effect& e, const Control& c, double value)
{
    auto text = fx::reading(c, value);
    if (c.kind == ControlKind::Choice) return optionLabel(e, c, text.c_str());
    if (zh && text.starts_with("Faster ")) return "加快 " + text.substr(7);
    if (zh && text.starts_with("Slower ")) return "减慢 " + text.substr(7);
    return tr(text.c_str());
}

std::string slotSummary(const SlotView& s)
{
    if (!s.effect) return {};
    const auto order = fx::displayOrder(*s.effect);
    std::string out;
    if (s.bypassed) out = tr("Bypassed");
    int shown = 0;
    for (size_t k = 0; k < s.effect->controls.size() && shown < 3; ++k) {
        const size_t ci = order[k];
        if (!slotApplies(s, ci)) continue;
        const Control& c = s.effect->controls[ci];
        if (c.kind == ControlKind::Pattern) {
            if (s.sequence && s.sequence->enabled) {
                if (!out.empty()) out += "  \xC2\xB7  ";
                out += std::to_string(s.sequence->length) + (zh ? " 步" : " st");
                ++shown;
            }
            continue;
        }
        std::string val = readingText(*s.effect, c, slotValue(s, ci));
        if (const size_t sp = val.find(" %"); sp != std::string::npos) val.erase(sp, 1);
        if (!out.empty()) out += "  \xC2\xB7  ";
        if (c.kind == ControlKind::Choice) out += val;
        else out += std::string(parameterName(c)) + " " + val;
        ++shown;
    }
    return out;
}

// --- inline editors (translated vertically into the open card's editor rect) -------------------------------------------

void drawBeatTick(CuCanvas c, float x, float w, float oy)
{
    H->drawFillRect(c, { x + (w - 10.0f) * 0.5f, oy + fx::GridEditor::strip.y - 3.0f, 10.0f, 2.0f }, style(CU_COL_TEXT_DIM), 1.0f);
}

CuColor offStepFill(CuColor panel, int step, bool hot)
{
    const CuColor base = over(panel, (step / 4) % 2 == 0 ? 0.14f : 0.08f);
    return hot ? over(base, 0.05f) : base;
}

Area shiftY(const Area& a, float oy) { return { a.x, a.y + oy, a.w, a.h }; }

void drawMask(CuCanvas c, const SlotView& slot, float oy)
{
    using G = fx::GridEditor;
    const CuColor panel = style(CU_COL_PANEL);
    const Area back = shiftY(G::back, oy);
    const CuColor backInk = drawButtonBox(c, back);
    H->drawText(c, rectOf(back), tr("Back"), CU_FONT_LABEL, backInk, CU_ALIGN_CENTER);
    const auto caption = readingText(*slot.effect, slot.effect->controls[0], slotValue(slot, 0))
        + "  /  " + readingText(*slot.effect, slot.effect->controls[1], slotValue(slot, 1));
    H->drawText(c, { 72.0f, oy + 4.0f, fx::kPopupWidth - 144.0f, 24.0f }, caption.c_str(), CU_FONT_LABEL, style(CU_COL_TEXT), CU_ALIGN_CENTER);
    for (int i = 0; i < G::visible; ++i) {
        const bool on = fx::patternHit(slotValue(slot, 2), i);
        const Area tile{ G::left + i * G::cell + 1.0f, oy + G::strip.y, G::cell - 2.0f, G::strip.h };
        const bool hot = g_main.at.inside && tile.holds(g_main.at.x, g_main.at.y);
        if (i % 4 == 0) drawBeatTick(c, tile.x, tile.w, oy);
        if (on) {
            const CuColor base = cuOverlay(panel, style(CU_COL_ACCENT), 0.78f);
            const CuColor fill = hot ? over(base, 0.06f) : base;
            H->drawFillRect(c, rectOf(tile), fill, 2.0f);
            H->drawText(c, rectOf(tile), std::to_string(i + 1).c_str(), CU_FONT_LABEL, contrastInk(fill), CU_ALIGN_CENTER);
        } else {
            H->drawFillRect(c, rectOf(tile), offStepFill(panel, i, hot), 2.0f);
            H->drawText(c, rectOf(tile), std::to_string(i + 1).c_str(), CU_FONT_LABEL, style(i % 4 == 0 ? CU_COL_TEXT : CU_COL_TEXT_DIM), CU_ALIGN_CENTER);
        }
    }
}

void setEditorOpen(size_t slot, bool open)
{
    if (slot >= g_view.slots.size()) return;
    if (g_do.slotEditor) {
        g_do.slotEditor(slot, open);
        return;
    }
    for (size_t i = 0; i < g_view.slots.size(); ++i) g_view.slots[i].editorOpen = (i == slot && open);
    g_main.editingSlot = open ? slot : SIZE_MAX;
    g_main.grid.drag = fx::GridEditor::Idle;
    g_main.curvePoint = -1;
    std::vector<fx::CardSpec> specs;
    specs.reserve(g_view.slots.size());
    for (const auto& s : g_view.slots) specs.push_back({ s.effect, s.collapsed, s.editorOpen });
    g_layout = fx::chainLayoutOf(specs, g_view.dice);
    if (g_main.canvas) place(g_main.view, g_main.x, g_main.y);
}

void mouseMask(CuCanvas c, const SlotView& slot, const CuMouseEvent& e, float oy)
{
    using G = fx::GridEditor;
    const float x = e.pos.x, y = e.pos.y - oy;
    auto& grid = g_main.grid;
    const bool down = e.kind == CU_MOUSE_DOWN && e.buttons == CU_BUTTON_LEFT;
    if (e.kind == CU_MOUSE_UP || e.kind == CU_MOUSE_CAPTURE_LOST) {
        const bool held = grid.drag == G::Paint;
        grid.drag = G::Idle;
        if (held && e.kind == CU_MOUSE_UP) H->canvasCaptureMouse(c, 0);
    } else if (down && G::back.holds(x, y)) {
        setEditorOpen(g_main.editingSlot, false);
    } else if ((down && G::strip.holds(x, y)) || (grid.drag == G::Paint && e.kind == CU_MOUSE_MOVE)) {
        const int i = grid.index(x);
        unsigned mask = static_cast<unsigned>(slotValue(slot, 2));
        if (down) {
            grid.last = i;
            grid.brush = !fx::patternHit(mask, i);
            grid.drag = G::Paint;
            H->canvasCaptureMouse(c, 1);
        }
        for (int j = (std::min)(grid.last, i); j <= (std::max)(grid.last, i); ++j) {
            if (grid.brush) mask |= 1u << j; else mask &= ~(1u << j);
        }
        grid.last = i;
        if (g_do.set) g_do.set(2, mask);
    }
    if (c == g_main.canvas) {
        H->canvasSetCursor(c, kHand);
        H->canvasInvalidate(c);
    }
}

void drawGrid(CuCanvas c, const SlotView& slot, float oy)
{
    using G = fx::GridEditor;
    const G& grid = g_main.grid;
    const auto& seq = *slot.sequence;
    const bool arp = slotIsArp(&slot);
    const auto button = [&](const Area& raw, const std::string& text, bool active = false) {
        const Area a = shiftY(raw, oy);
        const CuColor ink = drawButtonBox(c, a, active ? BoxStyle::Active : BoxStyle::Normal);
        H->drawText(c, rectOf(a), text.c_str(), CU_FONT_LABEL, ink, CU_ALIGN_CENTER);
    };
    button(G::back, tr("Back"));
    button(G::toggle, seq.enabled ? (zh ? "自定义 开" : "Custom On") : (zh ? "自定义 关" : "Custom Off"), seq.enabled);
    const Area length = arp ? Area{ G::length.x, G::length.y, G::even.right() - G::length.x, G::length.h } : G::length;
    button(length, std::to_string(seq.length) + (zh ? " 步" : " steps"));
    if (!arp) button(G::even, zh ? "均分" : "Even");
    const char* fields[] = { arp ? "Degree" : "Trigger", "Accent", "Velocity", "Gate", "Octave", "Ratchet" };
    button(G::lane, (zh ? "编辑  " : "Edit  ") + std::string(tr(fields[grid.field])), true);
    button(G::previous, "<");
    const Area pos = shiftY(G::position, oy);
    H->drawFillRect(c, rectOf(pos), style(CU_COL_FIELD), 3.0f);
    H->drawStrokeRect(c, { pos.x + 0.5f, pos.y + 0.5f, pos.w - 1.0f, pos.h - 1.0f }, colOr(CU_COL_POPUP_BORDER, style(CU_COL_DIVIDER)), 3.0f, 1.0f);
    const std::string posText = std::to_string(grid.first + 1) + "\xE2\x80\x93" + std::to_string((std::min)(grid.first + G::visible, seq.length))
        + "  \xC2\xB7  " + std::to_string(seq.countHits()) + (zh ? " 击" : " hits");
    H->drawText(c, rectOf(pos), posText.c_str(), CU_FONT_LABEL, style(CU_COL_TEXT), CU_ALIGN_CENTER);
    button(G::next, ">");
    {
        const Area cp = shiftY(G::copy, oy);
        const CuColor cpInk = drawButtonBox(c, cp, BoxStyle::Subtle);
        drawCopyIcon(c, cp, cpInk);
        const Area ps = shiftY(G::paste, oy);
        const CuColor psInk = drawButtonBox(c, ps, BoxStyle::Subtle);
        drawPasteIcon(c, ps, psInk);
    }

    const CuColor panel = style(CU_COL_PANEL);
    const CuColor accent = style(CU_COL_ACCENT);
    const CuColor warning = style(CU_COL_WARNING);
    const float barTop = oy + G::strip.y + 15.0f;
    const float barBottom = oy + G::strip.bottom() - 1.0f;
    const float barH = barBottom - barTop;
    for (int i = 0; i < G::visible && i + grid.first < seq.length; ++i) {
        const int j = i + grid.first;
        const auto& h = seq.hits[j];
        const float x = G::left + i * G::cell + 1.0f;
        const float w = G::cell - 2.0f;
        const CuRect tile{ x, oy + G::strip.y, w, G::strip.h };
        const bool hot = g_main.at.inside && Area{ tile.x, tile.y, tile.w, tile.h }.holds(g_main.at.x, g_main.at.y);
        if (j % 4 == 0) drawBeatTick(c, x, w, oy);
        const auto lineText = [&](float y, float height, const std::string& text, CuColor color) {
            H->drawText(c, { x, y, w, height }, text.c_str(), CU_FONT_SMALL, color, CU_ALIGN_CENTER);
        };
        if (!h.note) {
            H->drawFillRect(c, tile, offStepFill(panel, j, hot), 2.0f);
            lineText(oy + G::strip.y + 2.0f, 13.0f, std::to_string(j + 1), style(j % 4 == 0 ? CU_COL_TEXT : CU_COL_TEXT_DIM));
            lineText(barTop, oy + G::strip.bottom() - barTop, "-", style(CU_COL_TEXT_DISABLED));
            continue;
        }
        const bool mutedNonAccent = grid.field == G::Accent && !h.accent;
        const CuColor hue = h.accent ? warning : (mutedNonAccent ? cuOverlay(panel, accent, 0.55f) : accent);
        const CuColor wellBase = cuOverlay(panel, hue, 0.28f);
        H->drawFillRect(c, tile, hot ? over(wellBase, 0.05f) : wellBase, 2.0f);
        if (h.accent && grid.field != G::Accent) {
            H->drawFillRect(c, { x + 1.0f, oy + G::strip.y, w - 2.0f, 2.0f }, warning, 1.0f);
        }
        float frac = 1.0f;
        switch (grid.field) {
        case G::Gate:   frac = h.gate ? std::clamp(h.gate / 100.0f, 0.18f, 1.0f) : 0.70f; break;
        case G::Octave: frac = std::clamp((h.octave + 2) / 4.0f, 0.18f, 1.0f); break;
        case G::Divide: frac = std::clamp(h.divisions / 4.0f, 0.25f, 1.0f); break;
        default:        frac = std::clamp(h.level / 150.0f, 0.22f, 1.0f); break;
        }
        const float fillH = barH * frac;
        const CuColor fillBase = cuOverlay(panel, hue, mutedNonAccent ? 0.45f : 0.80f);
        const CuColor padFill = hot ? over(fillBase, 0.06f) : fillBase;
        H->drawFillRect(c, { x + 1.0f, barBottom - fillH, w - 2.0f, fillH }, padFill, 1.5f);
        lineText(oy + G::strip.y + 2.0f, 13.0f, std::to_string(j + 1), j % 4 == 0 ? CU_WHITE : style(CU_COL_TEXT));
        const int val = grid.value(h);
        const std::string text = grid.field == G::Gate && !val ? tr("Auto") :
            grid.field == G::Divide ? "x" + std::to_string(val) : std::to_string(val);
        const bool inBar = fillH >= barH * 0.54f;
        const float textY = inBar ? (barBottom - fillH) : barTop;
        const float textH = inBar ? fillH : (std::max)(12.0f, barH - fillH);
        lineText(textY, textH, text, inBar ? contrastInk(padFill) : CU_WHITE);
    }
    if (seq.length > G::visible) {
        H->drawFillRect(c, rectOf(shiftY(G::scroll, oy)), style(CU_COL_BUTTON_ZONE), 3.0f);
        const Area t = shiftY(grid.thumb(seq.length), oy);
        H->drawFillRect(c, { t.x + 1.0f, t.y + 2.0f, (std::max)(8.0f, t.w - 2.0f), t.h - 4.0f }, colOr(CU_COL_SCROLLBAR_THUMB_HI, style(CU_COL_GLYPH)), 3.0f);
    }
}

void mouseGrid(CuCanvas c, const SlotView& slot, const CuMouseEvent& e, float oy)
{
    using G = fx::GridEditor;
    G& grid = g_main.grid;
    auto seq = *slot.sequence;
    const float x = e.pos.x, y = e.pos.y - oy;
    const bool arp = slotIsArp(&slot);
    const bool onEven = !arp && G::even.holds(x, y);
    const bool onLength = G::length.holds(x, y) || (arp && G::even.holds(x, y));
    if (e.kind == CU_MOUSE_UP || e.kind == CU_MOUSE_CAPTURE_LOST) {
        const bool held = grid.drag != G::Idle;
        grid.drag = G::Idle;
        grid.last = -1;
        if (held && e.kind == CU_MOUSE_UP) H->canvasCaptureMouse(c, 0);
    } else if (e.kind == CU_MOUSE_DOWN && e.buttons == CU_BUTTON_LEFT) {
        grid.last = -1;
        if (G::back.holds(x, y)) setEditorOpen(g_main.editingSlot, false);
        else if (G::copy.holds(x, y)) {
            if (g_do.copySteps) g_do.copySteps(g_main.editingSlot, grid.first);
            return;
        } else if (G::paste.holds(x, y)) {
            if (g_do.pasteSteps) g_do.pasteSteps(g_main.editingSlot, grid.first);
            return;
        } else if (G::toggle.holds(x, y)) seq.enabled = !seq.enabled;
        else if (G::previous.holds(x, y)) grid.move(grid.first - G::visible, seq.length);
        else if (G::next.holds(x, y)) grid.move(grid.first + G::visible, seq.length);
        else if (G::lane.holds(x, y)) grid.changeLane(arp, 1);
        else if (onEven) {
            grid.drag = G::Distribute;
            grid.downX = x;
            grid.originalHits = seq.countHits();
            seq.distribute(grid.originalHits);
        } else if (onLength) {
            grid.drag = G::Resize;
            grid.downX = x;
            grid.originalLength = seq.length;
        } else if (G::scroll.holds(x, y) && seq.length > G::visible) {
            grid.drag = G::Scroll;
            const Area a = grid.thumb(seq.length);
            grid.offset = a.holds(x, y) ? x - a.x : a.w / 2;
            grid.scrollTo(x, seq.length);
        } else if (G::strip.holds(x, y) && grid.index(x) < seq.length) {
            grid.drag = G::Paint;
            grid.paint(seq, arp, x, y);
        }
        if (grid.drag != G::Idle) H->canvasCaptureMouse(c, 1);
    } else if (e.kind == CU_MOUSE_MOVE) {
        if (grid.drag == G::Scroll) grid.scrollTo(x, seq.length);
        if (grid.drag == G::Paint) grid.paint(seq, arp, x, y);
        if (grid.drag == G::Distribute) seq.distribute(grid.originalHits + int(std::lround((x - grid.downX) / 2)));
        if (grid.drag == G::Resize) {
            seq.length = std::clamp(grid.originalLength + int(std::lround((x - grid.downX) / 2)), 1, fx::Sequence::capacity);
            grid.move(grid.first, seq.length);
            seq.enabled = true;
        }
    } else if (e.kind == CU_MOUSE_WHEEL && grid.drag == G::Idle) {
        grid.wheel = grid.wheel * e.wheelY < 0 ? e.wheelY : grid.wheel + e.wheelY;
        const int n = int(grid.wheel);
        grid.wheel -= n;
        if (!n) return;
        if (onEven) seq.distribute(seq.countHits() + n);
        else if (onLength) {
            seq.length = std::clamp(seq.length + n, 1, fx::Sequence::capacity);
            grid.move(grid.first, seq.length);
            seq.enabled = true;
        } else if (G::lane.holds(x, y)) grid.changeLane(arp, n);
        else if (G::scroll.holds(x, y) || G::position.holds(x, y)) grid.move(grid.first - n * 4, seq.length);
        else if (G::strip.holds(x, y)) { grid.last = -1; grid.paint(seq, arp, x, y, n); grid.last = -1; }
    }
    if (seq != *slot.sequence && g_do.sequence) g_do.sequence(seq);
    if (c == g_main.canvas) {
        H->canvasSetCursor(c, onLength || onEven ? kSizeWE : kHand);
        H->canvasInvalidate(c);
    }
}

constexpr Area kCurveBack{ 8.0f, 4.0f, 58.0f, 24.0f };
constexpr Area kCurveReset{ fx::kPopupWidth - 74.0f, 4.0f, 66.0f, 24.0f };
constexpr Area kPlot{ 10.0f, 38.0f, fx::kPopupWidth - 20.0f, 54.0f };

void drawCurve(CuCanvas c, const SlotView& slot, float oy)
{
    const auto& curve = *slot.curve;
    const CuColor blue = style(CU_COL_ACCENT);
    const Area back = shiftY(kCurveBack, oy);
    const Area reset = shiftY(kCurveReset, oy);
    const Area plot = shiftY(kPlot, oy);
    const CuColor backInk = drawButtonBox(c, back);
    H->drawText(c, rectOf(back), tr("Back"), CU_FONT_LABEL, backInk, CU_ALIGN_CENTER);
    const CuColor resetInk = drawButtonBox(c, reset, BoxStyle::Normal, curve.drawn);
    H->drawText(c, rectOf(reset), tr("Reset"), CU_FONT_LABEL, resetInk, CU_ALIGN_CENTER);
    const auto caption = std::string(effectDisplayName(*slot.effect)) + "  /  " + readingText(*slot.effect, slot.effect->controls[1], slotValue(slot, 1));
    H->drawText(c, { 74.0f, oy + 4.0f, fx::kPopupWidth - 148.0f, 24.0f }, caption.c_str(), CU_FONT_LABEL, style(CU_COL_TEXT), CU_ALIGN_CENTER);
    H->drawFillRect(c, rectOf(plot), style(CU_COL_FIELD), 2.0f);
    for (int i = 1; i < 16; ++i) {
        const float x = plot.x + plot.w * i / 16.0f;
        H->drawLine(c, { x, plot.y + 1.0f }, { x, plot.bottom() - 1.0f }, style(i % 4 ? CU_COL_BACKGROUND : CU_COL_DIVIDER), 1.0f);
    }
    H->drawLine(c, { plot.x + 1.0f, plot.y + plot.h / 2.0f }, { plot.right() - 1.0f, plot.y + plot.h / 2.0f }, style(CU_COL_DIVIDER), 1.0f);
    const float px0 = plot.x + 3.0f, pxW = plot.w - 6.0f, pyB = plot.bottom() - 3.0f, pyH = plot.h - 6.0f;
    const auto pointAt = [&](double u) -> CuPoint {
        return { px0 + pxW * float(u), pyB - pyH * float(curve.value(slotValue(slot, 0), u)) };
    };
    CuPoint last = pointAt(0.0);
    for (int i = 1; i <= fx::Envelope::segments; ++i) {
        const CuPoint next = pointAt(double(i) / fx::Envelope::segments);
        line(c, last.x, last.y, next.x, next.y, blue, 2.0f);
        last = next;
    }
    for (int i = 0; i <= 4; ++i) {
        H->drawCircle(c, pointAt(double(i) / 4.0), 2.5f, blue, 1, 0.0f);
    }
    H->drawStrokeRect(c, { plot.x + 0.5f, plot.y + 0.5f, plot.w - 1.0f, plot.h - 1.0f }, style(CU_COL_DIVIDER), 2.0f, 1.0f);
}

void mouseCurve(CuCanvas c, const SlotView& slot, const CuMouseEvent& e, float oy)
{
    const float x = e.pos.x, y = e.pos.y - oy;
    const bool down = e.kind == CU_MOUSE_DOWN && e.buttons == CU_BUTTON_LEFT;
    if (e.kind == CU_MOUSE_UP || e.kind == CU_MOUSE_CAPTURE_LOST) {
        const bool held = g_main.curvePoint >= 0;
        g_main.curvePoint = -1;
        if (held && e.kind == CU_MOUSE_UP) H->canvasCaptureMouse(c, 0);
    } else if (down && kCurveBack.holds(x, y)) {
        setEditorOpen(g_main.editingSlot, false);
    } else if (down && kCurveReset.holds(x, y)) {
        if (g_do.curve) g_do.curve({});
    } else if ((down && kPlot.holds(x, y)) || (e.kind == CU_MOUSE_MOVE && g_main.curvePoint >= 0)) {
        if (down) H->canvasCaptureMouse(c, 1);
        auto curve = *slot.curve;
        g_main.curvePoint = curve.paint(slotValue(slot, 0), g_main.curvePoint, (x - kPlot.x) / kPlot.w, (kPlot.bottom() - y) / kPlot.h);
        if (g_do.curve) g_do.curve(curve);
    }
    if (c == g_main.canvas) {
        H->canvasSetCursor(c, kHand);
        H->canvasInvalidate(c);
    }
}

// --- toolbar, cards, footer --------------------------------------------------------------------------------------------

void drawToolbar(CuCanvas c)
{
    const auto& l = g_layout;
    const auto label = [&](Area a, const char* title, CuColor ink, CuFontRole font = CU_FONT_LABEL) {
        H->drawText(c, rectOf(a), title, font, ink, CU_ALIGN_CENTER);
    };
    H->drawFillRect(c, { 0.0f, 0.0f, fx::kPopupWidth, 1.0f + fx::kTabsHeight }, style(CU_COL_BACKGROUND), 0.0f);
    for (int i = 0; i < 5; ++i) for (int j = 0; j < 2; ++j)
        H->drawFillRect(c, { 6.0f + 4.0f * j, 9.5f + 4.0f * i, 2.0f, 2.0f }, style(CU_COL_TEXT_DIM), 1.0f);

    // Preset dropdown button
    const CuColor presetInk = drawButtonBox(c, l.preset, BoxStyle::Field);
    std::string presetLabel = g_view.presetName.empty() ? std::string(tr("Preset")) : g_view.presetName;
    if (g_view.presetDirty && !g_view.presetName.empty()) presetLabel += " *";
    H->pushClip(c, { l.preset.x + 8.0f, l.preset.y, l.preset.w - 26.0f, l.preset.h });
    H->drawText(c, { l.preset.x + 8.0f, l.preset.y, l.preset.w - 26.0f, l.preset.h },
                presetLabel.c_str(), CU_FONT_LABEL, g_view.presetName.empty() ? style(CU_COL_TEXT_DIM) : presetInk, CU_ALIGN_LEFT);
    H->popClip(c);
    arrow(c, l.preset, style(CU_COL_TEXT));

    const CuColor cpInk = drawButtonBox(c, l.presetCopy, BoxStyle::Subtle);
    drawCopyIcon(c, l.presetCopy, cpInk);
    const CuColor psInk = drawButtonBox(c, l.presetPaste, BoxStyle::Subtle);
    drawPasteIcon(c, l.presetPaste, psInk);

    // Compact single-line count readout
    const SlotView* first = activeSlot();
    const bool conflict = !g_view.made && first && first->effect && std::string_view(first->effect->id) == "recombine";
    const bool noGuide = !g_view.made && first && first->effect && std::string_view(first->effect->id) == "follow";
    std::string countText;
    CuColor countInk = style(CU_COL_TEXT);
    CuFontRole countFont = CU_FONT_LABEL;
    if (g_view.original) {
        countText = tr("Dry");
        countInk = style(CU_COL_TEXT_DIM);
    } else if (conflict) {
        countText = tr("No fit");
        countInk = style(CU_COL_WARNING);
        countFont = CU_FONT_SMALL;
    } else if (noGuide) {
        countText = tr("No match");
        countInk = style(CU_COL_WARNING);
        countFont = CU_FONT_SMALL;
    } else if (g_view.limited) {
        countText = std::to_string(g_view.made) + (zh ? " \xC2\xB7 \xE4\xB8\x8A\xE9\x99\x90" : " \xC2\xB7 max");
        countInk = style(CU_COL_WARNING);
        countFont = CU_FONT_SMALL;
    } else if (g_view.replaced) {
        countText = std::to_string(g_view.replaced) + " \xE2\x86\x92 " + std::to_string(g_view.made);
    } else {
        countText = "+" + std::to_string(g_view.made);
    }
    label(l.count, countText.c_str(), countInk, countFont);

    // Seamless segmented button group for Dry | Wet
    const Area seg{ l.original.x, l.original.y, l.original.w + l.preview.w, l.original.h };
    const CuColor selBorder = colOr(CU_COL_SELECTION_BORDER, style(CU_COL_TEXT_DIM));
    const auto drawHalf = [&](const Area& half, bool on) {
        const bool hot = !g_main.dragging && g_main.at.inside && half.holds(g_main.at.x, g_main.at.y);
        const CuColor fill = style(on ? CU_COL_SELECTION : CU_COL_BUTTON_ZONE);
        H->pushClip(c, rectOf(half));
        H->drawFillRect(c, rectOf(seg), hot ? over(fill, 0.05f) : fill, 3.0f);
        H->popClip(c);
        return on ? CU_WHITE : style(CU_COL_TEXT);
    };
    const CuColor dryInk = drawHalf(l.original, g_view.original);
    const CuColor wetInk = drawHalf(l.preview, !g_view.original);
    H->drawStrokeRect(c, { seg.x + 0.5f, seg.y + 0.5f, seg.w - 1.0f, seg.h - 1.0f }, style(CU_COL_DIVIDER), 3.0f, 1.0f);
    H->pushClip(c, rectOf(g_view.original ? l.original : l.preview));
    H->drawStrokeRect(c, { seg.x + 0.5f, seg.y + 0.5f, seg.w - 1.0f, seg.h - 1.0f }, selBorder, 3.0f, 1.0f);
    H->popClip(c);
    H->drawFillRect(c, { l.preview.x - 0.5f, seg.y + 0.5f, 1.0f, seg.h - 1.0f }, selBorder, 0.0f);
    label(l.original, tr("Dry"), dryInk);
    label(l.preview, tr("Wet"), wetInk);

    // Loop toggle
    CuColor cycleInk{};
    if (g_view.loop) {
        const CuColor lc = loopColour();
        const bool hot = g_view.mayLoop && !g_main.dragging && g_main.at.inside && l.loop.holds(g_main.at.x, g_main.at.y);
        const CuColor border = luminance(lc) > 145.0f ? cuOverlay(lc, CU_BLACK, 0.25f) : style(CU_COL_DIVIDER);
        cycleInk = contrastInk(lc);
        H->drawFillRect(c, rectOf(l.loop), hot ? over(lc, 0.05f) : lc, 3.0f);
        H->drawStrokeRect(c, { l.loop.x + 0.5f, l.loop.y + 0.5f, l.loop.w - 1.0f, l.loop.h - 1.0f }, border, 3.0f, 1.0f);
    } else {
        cycleInk = drawButtonBox(c, l.loop, BoxStyle::Normal, g_view.mayLoop);
    }
    H->drawIcon(c, { l.loop.x + 6.0f, l.loop.y, 15.0f, l.loop.h }, H->iconGlyph("cycleIcon"), cycleInk, 13.5f);
    label({ l.loop.x + 21.0f, l.loop.y, l.loop.w - 24.0f, l.loop.h }, tr("Loop"), cycleInk);

    const bool made = g_view.made > 0;
    const CuColor capInk = drawButtonBox(c, l.capture, BoxStyle::Normal, made);
    label(l.capture, tr("Save group"), capInk);
    const CuColor makeInk = drawButtonBox(c, l.make, made ? BoxStyle::Accent : BoxStyle::Normal, made);
    label(l.make, tr("Apply"), makeInk);

    const Area& x = l.cancel;
    const bool hotX = !g_main.dragging && g_main.at.inside && x.holds(g_main.at.x, g_main.at.y);
    if (hotX) H->drawFillRect(c, rectOf(x), over(style(CU_COL_BUTTON_ZONE), 0.05f), 3.0f);
    H->drawIcon(c, rectOf(x), H->iconGlyph("crossIcon"), style(hotX ? CU_COL_GLYPH : CU_COL_TEXT_DIM), 12.5f);

    H->drawFillRect(c, { 0.0f, 1.0f + fx::kTabsHeight, fx::kPopupWidth, 1.0f }, style(CU_COL_DIVIDER), 0.0f);
}

void drawCardCell(CuCanvas c, size_t slotIdx, size_t ctrlIdx)
{
    const SlotView& slot = g_view.slots[slotIdx];
    const fx::CardLayout& cl = g_layout.cards[slotIdx];
    const Control& control = slot.effect->controls[ctrlIdx];
    const Area& a = cl.cells[ctrlIdx];
    const double value = slotValue(slot, ctrlIdx);
    const bool applies = slotApplies(slot, ctrlIdx);
    const bool muted = slot.bypassed || !applies;
    const bool aimed = !muted && g_view.activeSlot == slotIdx && g_view.activeControl == ctrlIdx;
    const bool hot = applies && !g_main.dragging && g_main.at.inside && a.holds(g_main.at.x, g_main.at.y);

    const CuRect bg{ a.x + 2.0f, a.y + 1.0f, a.w - 4.0f, a.h - 2.0f };
    if (aimed) {
        H->drawFillRect(c, bg, cuOverlay(style(CU_COL_PANEL), style(CU_COL_BACKGROUND), 0.72f), 3.0f);
        H->drawStrokeRect(c, { bg.x + 0.5f, bg.y + 0.5f, bg.w - 1.0f, bg.h - 1.0f },
                          colOr(CU_COL_SELECTION_BORDER, style(CU_COL_DIVIDER)), 3.0f, 1.0f);
    } else if (hot) {
        H->drawFillRect(c, bg, over(style(CU_COL_BACKGROUND), 0.05f), 3.0f);
    }

    const CuColor panel = style(CU_COL_PANEL);
    const CuColor text = muted ? style(CU_COL_TEXT_DISABLED) : aimed ? CU_WHITE : style(CU_COL_TEXT);
    const CuColor captionInk = muted ? style(CU_COL_TEXT_DISABLED) : style(aimed ? CU_COL_TEXT : CU_COL_TEXT_DIM);
    const float left = a.x + 8.0f, wide = a.w - 12.0f;
    const float icon = parameterIcon(c, control, left, a.y + 3.0f, aimed ? style(CU_COL_ACCENT) : captionInk) ? 16.0f : 0.0f;
    H->pushClip(c, { left + icon, a.y + 1.0f, (std::max)(0.0f, wide - icon), 16.0f });
    H->drawText(c, { left + icon, a.y + 2.0f, (std::max)(0.0f, wide - icon), 15.0f },
                parameterName(control), CU_FONT_LABEL, captionInk, CU_ALIGN_LEFT);
    H->popClip(c);

    const bool hasArrow = applies && control.kind != ControlKind::Number;
    if (hasArrow) arrow(c, { a.x, a.y + 18.0f, a.w, 21.0f }, muted ? style(CU_COL_TEXT_DISABLED) : style(CU_COL_TEXT));
    const float valWide = (std::max)(0.0f, wide - (hasArrow ? 16.0f : 0.0f));

    H->pushClip(c, { left, a.y + 17.0f, valWide, 22.0f });
    if (ctrlIdx == 0 && slot.curve && slot.curve->drawn) {
        H->drawText(c, { left, a.y + 18.0f, valWide, 21.0f }, tr("Drawn"), CU_FONT_TITLE, text, CU_ALIGN_LEFT);
    } else if (control.kind == ControlKind::Pattern && slot.sequence && slot.sequence->enabled) {
        const std::string name = std::to_string(slot.sequence->length) + (zh ? " 步" : " steps");
        H->drawText(c, { left, a.y + 18.0f, valWide, 21.0f }, name.c_str(), CU_FONT_TITLE, text, CU_ALIGN_LEFT);
    } else if (control.kind == ControlKind::Pattern) {
        drawSteps(c, left, a.y + 28.5f, fx::reading(control, value), text, slot.bypassed);
    } else {
        const std::string vtext = applies ? readingText(*slot.effect, control, value) : "-";
        H->drawText(c, { left, a.y + 18.0f, valWide, 21.0f }, vtext.c_str(), CU_FONT_TITLE, text, CU_ALIGN_LEFT);
    }
    H->popClip(c);

    if (!applies || control.kind != ControlKind::Number) return;
    const float track = a.w - 16.0f, y = a.bottom() - 4.0f;
    H->drawFillRect(c, { left, y, track, 2.0f }, colOr(CU_COL_POPUP_BORDER, style(CU_COL_DIVIDER)), 1.0f);
    const fx::Lit lit = fx::litOf(control, value);
    const float from = left + track * static_cast<float>(lit.from), to = left + track * static_cast<float>(lit.to);
    const CuColor barCol = slot.bypassed ? cuOverlay(panel, style(CU_COL_TEXT_DIM), 0.35f) : style(CU_COL_ACCENT);
    if (to > from) H->drawFillRect(c, { from, y, (std::max)(2.0f, to - from), 2.0f }, barCol, 1.0f);
    if (control.min < 0.0 && control.max > 0.0) {
        const float zeroX = left + track * static_cast<float>(-control.min / (control.max - control.min));
        H->drawFillRect(c, { std::round(zeroX), y - 1.0f, 1.0f, 4.0f }, style(CU_COL_DIVIDER), 0.0f);
    }
}

void drawCard(CuCanvas c, size_t idx)
{
    const SlotView& slot = g_view.slots[idx];
    const fx::CardLayout& cl = g_layout.cards[idx];
    if (!slot.effect) return;
    const bool multi = g_view.slots.size() > 1;
    const bool isActive = multi && g_view.activeSlot == idx;
    const CuColor panel = style(CU_COL_PANEL);
    const CuColor cardFill = slot.bypassed ? cuOverlay(panel, CU_BLACK, 0.14f) : style(CU_COL_BACKGROUND);
    const CuColor headerFill = slot.bypassed ? cuOverlay(panel, CU_BLACK, 0.18f) : over(panel, 0.03f);
    const CuColor borderCol = slot.bypassed ? colOr(CU_COL_POPUP_BORDER, style(CU_COL_DIVIDER))
                            : isActive      ? colOr(CU_COL_SELECTION_BORDER, style(CU_COL_DIVIDER))
                                            : colOr(CU_COL_BUTTON_BORDER, style(CU_COL_DIVIDER));

    // Card frame & header band
    H->drawFillRect(c, rectOf(cl.card), cardFill, 3.0f);
    H->pushClip(c, { cl.card.x + 1.0f, cl.card.y + 1.0f, cl.card.w - 2.0f, fx::kCardHeaderH - 1.0f });
    H->drawFillRect(c, rectOf(cl.card), headerFill, 3.0f);
    H->popClip(c);

    // Slot index badge (1..4)
    const CuColor badgeFill = slot.bypassed ? panel : isActive ? style(CU_COL_SELECTION) : style(CU_COL_FIELD_DEEP);
    const CuColor badgeBorder = slot.bypassed ? colOr(CU_COL_POPUP_BORDER, style(CU_COL_DIVIDER))
                              : isActive      ? colOr(CU_COL_SELECTION_BORDER, style(CU_COL_TEXT_DIM))
                                              : colOr(CU_COL_BUTTON_BORDER, style(CU_COL_DIVIDER));
    const CuColor badgeInk = slot.bypassed ? style(CU_COL_TEXT_DISABLED) : isActive ? CU_WHITE : style(CU_COL_TEXT);
    H->drawFillRect(c, rectOf(cl.badge), badgeFill, 3.0f);
    H->drawStrokeRect(c, { cl.badge.x + 0.5f, cl.badge.y + 0.5f, cl.badge.w - 1.0f, cl.badge.h - 1.0f }, badgeBorder, 3.0f, 1.0f);
    H->drawText(c, rectOf(cl.badge), std::to_string(idx + 1).c_str(), CU_FONT_SMALL, badgeInk, CU_ALIGN_CENTER);

    // Effect picker button in card header
    const CuColor pickerInk = drawButtonBox(c, cl.picker, BoxStyle::Field, !slot.bypassed);
    const CuColor iconCol = slot.bypassed ? style(CU_COL_TEXT_DISABLED) : style(CU_COL_ACCENT);
    drawEffectIcon(c, slot.effect->id, slot.effect->icon, cl.picker.x + 7.0f, cl.picker.y + 3.0f, iconCol);
    H->pushClip(c, { cl.picker.x + 28.0f, cl.picker.y, cl.picker.w - 44.0f, cl.picker.h });
    H->drawText(c, { cl.picker.x + 28.0f, cl.picker.y, cl.picker.w - 44.0f, cl.picker.h },
                effectDisplayName(*slot.effect), CU_FONT_LABEL, slot.bypassed ? style(CU_COL_TEXT_DISABLED) : pickerInk, CU_ALIGN_LEFT);
    H->popClip(c);
    arrow(c, cl.picker, slot.bypassed ? style(CU_COL_TEXT_DISABLED) : style(CU_COL_TEXT));

    // Right-side header controls
    float leftRightBtn = cl.copy.x;
    if (cl.edit.w > 0.0f) {
        leftRightBtn = cl.edit.x;
        const bool edOn = slot.editorOpen || (slot.curve && slot.curve->drawn) || (slot.sequence && slot.sequence->enabled);
        const CuColor edInk = drawButtonBox(c, cl.edit, edOn && !slot.bypassed ? BoxStyle::Active : BoxStyle::Subtle, !slot.bypassed);
        const float gx = cl.edit.x + 6.0f, gy = cl.edit.y + 6.0f;
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j)
            H->drawFillRect(c, { gx + 3.3f * i, gy + 3.3f * j, 2.3f, 2.3f }, edInk, 0.4f);
        H->drawText(c, { cl.edit.x + 17.0f, cl.edit.y, cl.edit.w - 19.0f, cl.edit.h },
                    tr(slot.curve ? "Draw" : "Custom"), CU_FONT_LABEL, edInk, CU_ALIGN_CENTER);
    }
    {
        const CuColor cpInk = drawButtonBox(c, cl.copy, BoxStyle::Subtle);
        drawCopyIcon(c, cl.copy, cpInk);
        const CuColor psInk = drawButtonBox(c, cl.paste, BoxStyle::Subtle);
        drawPasteIcon(c, cl.paste, psInk);
    }
    // Bypass toggle (onOffIcon)
    {
        const bool hot = !g_main.dragging && g_main.at.inside && cl.bypass.holds(g_main.at.x, g_main.at.y);
        const CuColor fill = slot.bypassed ? panel : style(CU_COL_BUTTON_ZONE);
        const CuColor bdr = slot.bypassed ? colOr(CU_COL_POPUP_BORDER, style(CU_COL_DIVIDER)) : colOr(CU_COL_BUTTON_BORDER, style(CU_COL_DIVIDER));
        H->drawFillRect(c, rectOf(cl.bypass), hot ? over(fill, 0.06f) : fill, 3.0f);
        H->drawStrokeRect(c, { cl.bypass.x + 0.5f, cl.bypass.y + 0.5f, cl.bypass.w - 1.0f, cl.bypass.h - 1.0f }, bdr, 3.0f, 1.0f);
        H->drawIcon(c, rectOf(cl.bypass), H->iconGlyph("onOffIcon"),
                    slot.bypassed ? style(CU_COL_TEXT_DISABLED) : style(CU_COL_ACCENT), 13.0f);
    }
    if (cl.up.w > 0.0f) {
        const bool canUp = idx > 0;
        const CuColor ink = drawButtonBox(c, cl.up, BoxStyle::Subtle, canUp);
        drawChevron(c, cl.up, 0, ink);
    }
    if (cl.down.w > 0.0f) {
        const bool canDown = idx + 1 < g_view.slots.size();
        const CuColor ink = drawButtonBox(c, cl.down, BoxStyle::Subtle, canDown);
        drawChevron(c, cl.down, 1, ink);
    }
    {
        const CuColor ink = drawButtonBox(c, cl.collapse, BoxStyle::Subtle, true);
        drawChevron(c, cl.collapse, slot.collapsed ? 3 : 2, ink);
    }
    if (cl.remove.w > 0.0f) {
        const CuColor ink = drawButtonBox(c, cl.remove, BoxStyle::Subtle, true);
        H->drawIcon(c, rectOf(cl.remove), H->iconGlyph("crossIcon"), ink, 10.0f);
    }

    // Summary strip (collapsed) or muted Bypassed state label (expanded + bypassed)
    const float sumX = cl.picker.right() + 10.0f;
    const float sumW = leftRightBtn - 8.0f - sumX;
    if (sumW > 12.0f) {
        H->pushClip(c, { sumX, cl.header.y, sumW, cl.header.h });
        if (slot.collapsed) {
            const std::string sum = slotSummary(slot);
            H->drawText(c, { sumX, cl.header.y, sumW, cl.header.h }, sum.c_str(), CU_FONT_SMALL,
                        style(slot.bypassed ? CU_COL_TEXT_DISABLED : CU_COL_TEXT_DIM), CU_ALIGN_LEFT);
        } else if (slot.bypassed) {
            H->drawText(c, { sumX, cl.header.y, sumW, cl.header.h }, tr("Bypassed"), CU_FONT_SMALL,
                        style(CU_COL_TEXT_DISABLED), CU_ALIGN_RIGHT);
        }
        H->popClip(c);
    }

    // Body rows
    if (!slot.collapsed && !cl.cells.empty()) {
        H->drawFillRect(c, { cl.card.x + 1.0f, cl.card.y + fx::kCardHeaderH, cl.card.w - 2.0f, 1.0f },
                        colOr(CU_COL_POPUP_BORDER, style(CU_COL_DIVIDER)), 0.0f);
        const size_t count = slot.effect->controls.size();
        const size_t firstCount = count == 3 ? 3 : count >= 9 ? 5 : (std::min)(size_t{4}, count);
        if (count > firstCount) {
            H->drawFillRect(c, { cl.card.x + 8.0f, cl.card.y + fx::kCardHeaderH + fx::kRowPitch, cl.card.w - 16.0f, 1.0f },
                            colOr(CU_COL_POPUP_BORDER, style(CU_COL_DIVIDER)), 0.0f);
        }
        for (size_t ci = 0; ci < cl.cells.size(); ++ci) {
            if (cl.cells[ci].w > 0.0f) drawCardCell(c, idx, ci);
        }
    }

    // Inline editor inside this card (at most one card open)
    if (cl.editor.h > 0.0f && g_main.editingSlot == idx) {
        const float oy = cl.editor.y;
        H->pushClip(c, { cl.editor.x + 1.0f, oy, cl.editor.w - 2.0f, cl.editor.h - 1.0f });
        H->drawFillRect(c, { cl.editor.x + 1.0f, oy, cl.editor.w - 2.0f, cl.editor.h }, panel, 0.0f);
        H->drawFillRect(c, { cl.editor.x + 1.0f, oy, cl.editor.w - 2.0f, 32.0f }, style(CU_COL_BACKGROUND), 0.0f);
        H->drawFillRect(c, { cl.editor.x + 1.0f, oy, cl.editor.w - 2.0f, 1.0f }, style(CU_COL_DIVIDER), 0.0f);
        H->drawFillRect(c, { cl.editor.x + 1.0f, oy + 32.0f, cl.editor.w - 2.0f, 1.0f }, style(CU_COL_DIVIDER), 0.0f);
        if (slotIsSlice(&slot)) drawMask(c, slot, oy);
        else if (slot.curve) drawCurve(c, slot, oy);
        else if (slot.sequence) drawGrid(c, slot, oy);
        H->popClip(c);
    }

    // Crisp card border on top
    H->drawStrokeRect(c, { cl.card.x + 0.5f, cl.card.y + 0.5f, cl.card.w - 1.0f, cl.card.h - 1.0f }, borderCol, 3.0f, 1.0f);
}

void drawFooter(CuCanvas c)
{
    const auto& l = g_layout;
    const SlotView* act = activeSlot();
    const size_t actN = act && act->effect ? act->effect->controls.size() : 0;
    const bool feelFocused = act && g_view.activeControl >= actN;

    H->drawFillRect(c, rectOf(l.footer), style(CU_COL_BACKGROUND), 0.0f);
    H->drawFillRect(c, { 0.0f, l.footer.y, fx::kPopupWidth, 1.0f }, style(CU_COL_DIVIDER), 0.0f);

    // Compact Feel pill (54 px)
    const CuColor feelInk = drawButtonBox(c, l.feel, feelFocused ? BoxStyle::Active : BoxStyle::Normal);
    const float fx0 = l.feel.x + 6.0f, fy0 = l.feel.y + l.feel.h * 0.5f;
    line(c, fx0, fy0, fx0 + 2.0f, fy0, feelInk, 1.2f);
    line(c, fx0 + 2.0f, fy0, fx0 + 3.8f, fy0 - 4.0f, feelInk, 1.2f);
    line(c, fx0 + 3.8f, fy0 - 4.0f, fx0 + 6.8f, fy0 + 4.0f, feelInk, 1.2f);
    line(c, fx0 + 6.8f, fy0 + 4.0f, fx0 + 9.0f, fy0, feelInk, 1.2f);
    line(c, fx0 + 9.0f, fy0, fx0 + 11.0f, fy0, feelInk, 1.2f);
    H->drawText(c, { l.feel.x + 19.0f, l.feel.y, l.feel.w - 21.0f, l.feel.h }, tr("Feel"), CU_FONT_LABEL, feelInk, CU_ALIGN_CENTER);

    // Compact single-row Feel cells (Timing, Length var, Velocity var)
    for (size_t i = 0; i < 3 && i < l.feelCells.size(); ++i) {
        const Area& a = l.feelCells[i];
        const Control& ctrl = fx::kFeel[i];
        const double val = feelValue(i);
        const bool aimed = feelFocused && (g_view.activeControl == actN + i);
        const bool hot = !g_main.dragging && g_main.at.inside && a.holds(g_main.at.x, g_main.at.y);
        const CuColor bg = aimed ? style(CU_COL_PANEL) : hot ? over(style(CU_COL_FIELD), 0.05f) : style(CU_COL_FIELD);
        const CuColor bdr = aimed ? colOr(CU_COL_SELECTION_BORDER, style(CU_COL_TEXT_DIM))
                                  : colOr(CU_COL_POPUP_BORDER, style(CU_COL_DIVIDER));
        H->drawFillRect(c, rectOf(a), bg, 3.0f);
        H->drawStrokeRect(c, { a.x + 0.5f, a.y + 0.5f, a.w - 1.0f, a.h - 1.0f }, bdr, 3.0f, 1.0f);

        const std::string vtext = fx::reading(ctrl, val);
        const float valW = H->measureText(c, vtext.c_str(), CU_FONT_DATA) + 2.0f;
        H->pushClip(c, { a.x + 6.0f, a.y, (std::max)(0.0f, a.w - 12.0f - valW - 4.0f), a.h - 3.0f });
        H->drawText(c, { a.x + 6.0f, a.y, (std::max)(0.0f, a.w - 12.0f - valW - 4.0f), a.h - 3.0f },
                    parameterName(ctrl), CU_FONT_LABEL, style(aimed ? CU_COL_TEXT : CU_COL_TEXT_DIM), CU_ALIGN_LEFT);
        H->popClip(c);
        H->drawText(c, { a.x + 6.0f, a.y, a.w - 12.0f, a.h - 3.0f },
                    vtext.c_str(), CU_FONT_DATA, aimed ? CU_WHITE : style(CU_COL_TEXT), CU_ALIGN_RIGHT);

        const float track = a.w - 12.0f, y = a.bottom() - 4.0f;
        H->drawFillRect(c, { a.x + 6.0f, y, track, 2.0f }, colOr(CU_COL_POPUP_BORDER, style(CU_COL_DIVIDER)), 1.0f);
        const fx::Lit lit = fx::litOf(ctrl, val);
        const float to = a.x + 6.0f + track * static_cast<float>(lit.to);
        if (to > a.x + 6.0f) H->drawFillRect(c, { a.x + 6.0f, y, (std::max)(2.0f, to - (a.x + 6.0f)), 2.0f }, style(CU_COL_ACCENT), 1.0f);
    }

    // Global dice button
    {
        const CuColor ink = drawButtonBox(c, l.dice, BoxStyle::Normal, g_view.dice);
        H->drawIcon(c, rectOf(l.dice), H->iconGlyph("randomIcon"), ink, 16.0f);
    }

    // Add effect / Max 4 button
    const bool canAdd = g_view.slots.size() < fx::kMaxChainSlots;
    const CuColor addInk = drawButtonBox(c, l.add, BoxStyle::Normal, canAdd);
    H->drawText(c, rectOf(l.add), tr(canAdd ? "+ Add effect" : "Max 4"), CU_FONT_LABEL, addInk, CU_ALIGN_CENTER);
}

void paintMain(void*, CuCanvas c)
{
    if (g_view.slots.empty()) return;
    const CuRect all = H->canvasBounds(c);
    H->drawFillRect(c, all, style(CU_COL_PANEL), 0.0f);
    drawToolbar(c);
    for (size_t i = 0; i < g_layout.cards.size() && i < g_view.slots.size(); ++i) drawCard(c, i);
    drawFooter(c);
    H->drawStrokeRect(c, { 0.5f, 0.5f, all.w - 1.0f, all.h - 1.0f }, style(CU_COL_DIVIDER), 0.0f, 1.0f);
}

// --- dropdown lists: 3x5 effect picker, preset menu, control choice/pattern --------------------------------------------

const SlotView* listSlot() { return slotPtr(g_list.slot); }
const Control* listControl()
{
    const SlotView* s = listSlot();
    return (s && s->effect && g_list.mode < s->effect->controls.size()) ? &s->effect->controls[g_list.mode] : nullptr;
}
bool hasCustomRow(const SlotView& s, const Control& c)
{
    return c.kind == ControlKind::Pattern && (s.sequence || slotIsSlice(&s));
}
int32_t controlRowCount(const SlotView& s, const Control& c)
{
    return static_cast<int32_t>(c.options.size()) + (hasCustomRow(s, c) ? 1 : 0);
}

const char* const kPresetActions[] = { "Save as\xE2\x80\xA6", "Update", "Rename\xE2\x80\xA6", "Delete", "Copy chain", "Paste chain" };
constexpr int kPresetCrudCount   = 4;
constexpr int kPresetActionCount = 6;

bool presetActionEnabled(int i)
{
    if (i == 0 || i == 4 || i == 5) return true;
    if (i == 1) return !g_view.presetName.empty() && g_view.presetDirty;
    return !g_view.presetName.empty();
}

int presetSelectableCount()
{
    return kPresetActionCount + static_cast<int>(g_view.presets.size());
}

float presetRowY(int logicalRow)
{
    if (logicalRow < kPresetCrudCount) return 4.0f + kRow * float(logicalRow);
    if (logicalRow < kPresetActionCount) return 4.0f + kRow * float(logicalRow) + kSepH;
    return 4.0f + kRow * float(kPresetActionCount) + kSepH * 2.0f + kHeadH + kRow * float(logicalRow - kPresetActionCount);
}

float presetMenuHeight()
{
    const int savedRows = (std::max)(1, static_cast<int>(g_view.presets.size()));
    return 4.0f + kRow * float(kPresetActionCount) + kSepH * 2.0f + kHeadH + kRow * float(savedRows) + 4.0f;
}

int presetRowAtY(float y)
{
    if (y >= 4.0f && y < 4.0f + kRow * kPresetCrudCount) {
        return int((y - 4.0f) / kRow);
    }
    const float clipTop = 4.0f + kRow * kPresetCrudCount + kSepH;
    if (y >= clipTop && y < clipTop + kRow * (kPresetActionCount - kPresetCrudCount)) {
        return kPresetCrudCount + int((y - clipTop) / kRow);
    }
    const float listTop = 4.0f + kRow * kPresetActionCount + kSepH * 2.0f + kHeadH;
    if (y >= listTop && !g_view.presets.empty()) {
        const int idx = int((y - listTop) / kRow);
        if (idx >= 0 && idx < static_cast<int>(g_view.presets.size())) return kPresetActionCount + idx;
    }
    return -1;
}

int listSize()
{
    if (g_list.mode == kPickerList) return kEntries;
    if (g_list.mode == kPresetList) return presetSelectableCount();
    const SlotView* s = listSlot();
    const Control* c = listControl();
    return (s && c) ? controlRowCount(*s, *c) : 0;
}

void pick(int32_t option)
{
    if (option < 0 || option >= listSize()) return;
    if (g_list.mode == kPickerList) {
        const size_t targetSlot = g_list.slot;
        const auto* effect = fx::findEffect(menu[option].id);
        const auto all = fx::effects();
        const auto it = std::find(all.begin(), all.end(), effect);
        closeList();
        if (g_main.canvas && it != all.end()) {
            const size_t index = static_cast<size_t>(it - all.begin());
            if (g_do.slotChoose) g_do.slotChoose(targetSlot, index);
            else if (g_do.choose) g_do.choose(index);
        }
        return;
    }
    if (g_list.mode == kPresetList) {
        if (option < kPresetActionCount) {
            if (!presetActionEnabled(option)) return;
            closeList();
            if (option == 4) { if (g_do.copyChain) g_do.copyChain(); }
            else if (option == 5) { if (g_do.pasteChain) g_do.pasteChain(); }
            else if (g_do.presetAction) g_do.presetAction(option);
        } else {
            const size_t presetIdx = static_cast<size_t>(option - kPresetActionCount);
            closeList();
            if (g_do.presetPick) g_do.presetPick(presetIdx);
        }
        return;
    }
    const size_t targetSlot = g_list.slot;
    const size_t ctrlIdx = g_list.mode;
    const SlotView* s = listSlot();
    const Control* c = listControl();
    if (!s || !c) { closeList(); return; }
    if (hasCustomRow(*s, *c)) {
        if (option == 0) {
            if (slotIsSlice(s)) {
                closeList();
                if (g_do.selectSlot && g_view.activeSlot != targetSlot) g_do.selectSlot(targetSlot);
                setEditorOpen(targetSlot, true);
                return;
            }
            if (!s->sequence) { closeList(); return; }
            auto seq = s->draft ? *s->draft : *s->sequence;
            seq.enabled = true;
            closeList();
            if (!g_main.canvas) return;
            if (g_do.selectSlot && g_view.activeSlot != targetSlot) g_do.selectSlot(targetSlot);
            g_main.grid = {};
            setEditorOpen(targetSlot, true);
            if (g_do.sequence) g_do.sequence(seq);
            return;
        }
        --option;
    }
    const double value = fx::valueOfOption(*c, option);
    closeList();
    if (g_do.selectSlot && g_view.activeSlot != targetSlot) g_do.selectSlot(targetSlot);
    if (g_do.set) g_do.set(ctrlIdx, value);
}

void mark(int32_t option)
{
    if (option == g_list.marked) return;
    g_list.marked = option;
    H->canvasInvalidate(g_list.canvas);
}

void paintList(void*, CuCanvas c)
{
    const CuRect all = H->canvasBounds(c);
    const CuColor bg = style(g_list.mode == kPickerList ? CU_COL_BACKGROUND : CU_COL_FIELD);
    H->drawFillRect(c, all, bg, 3.0f);

    if (g_list.mode == kPickerList) {
        const char* headings[] = { zh ? "节奏" : "Rhythm", zh ? "旋律" : "Melody", zh ? "变化" : "Variation" };
        for (int col = 0; col < 3; ++col) {
            const float x = col * kColumn + 10.0f;
            H->drawText(c, { x, 2.0f, kColumn - 20.0f, 24.0f }, headings[col], CU_FONT_LABEL, style(CU_COL_TEXT_DIM), CU_ALIGN_LEFT);
            H->drawFillRect(c, { x, 26.0f, kColumn - 20.0f, 1.0f }, style(CU_COL_DIVIDER), 0.0f);
        }
        const SlotView* target = listSlot();
        const Entry* cur = (target && target->effect) ? findEntry(target->effect->id) : nullptr;
        for (int i = 0; i < kEntries; ++i) {
            const float x = (i / kRows) * kColumn + 5.0f;
            const float y = kHead + (i % kRows) * kItem;
            const float w = kColumn - 10.0f;
            const float h = kItem;
            const bool active = cur && (&menu[i] == cur);
            const bool marked = g_list.marked == i;
            if (marked) H->drawFillRect(c, { x, y, w, h }, style(CU_COL_SELECTION), 2.0f);
            else if (active) H->drawFillRect(c, { x, y, w, h }, over(bg, 0.06f), 2.0f);
            const CuColor ink = (marked || active) ? CU_WHITE : style(CU_COL_TEXT);
            const char* title = zh ? menu[i].label : menu[i].english;
            const fx::Effect* fxPtr = fx::findEffect(menu[i].id);
            drawEffectIcon(c, menu[i].id, fxPtr ? fxPtr->icon : nullptr, x + 6.0f, y + 6.0f, ink);
            const float left = x + 29.0f;
            H->drawText(c, { left, y, w - (left - x) - 20.0f, h }, title, CU_FONT_TITLE, ink, CU_ALIGN_LEFT);
            if (zh) {
                const float sub = left + H->measureText(c, title, CU_FONT_TITLE) + 5.0f;
                const float subW = (std::max)(0.0f, x + w - 20.0f - sub);
                const CuColor subInk = (marked || active) ? cuOverlay(style(CU_COL_SELECTION), CU_WHITE, 0.72f) : style(CU_COL_TEXT_DIM);
                if (subW > 0.0f) H->drawText(c, { sub, y + 1.0f, subW, h }, menu[i].english, CU_FONT_SMALL, subInk, CU_ALIGN_LEFT);
            }
            if (active) H->drawIcon(c, { x + w - 18.0f, y, 16.0f, h }, H->iconGlyph("checkmarkIcon"), style(CU_COL_TEXT), 12.0f);
        }
        H->drawStrokeRect(c, { 0.5f, 0.5f, all.w - 1.0f, all.h - 1.0f }, style(CU_COL_DIVIDER), 3.0f, 1.0f);
        return;
    }

    if (g_list.mode == kPresetList) {
        for (int i = 0; i < kPresetActionCount; ++i) {
            const float y = presetRowY(i);
            const bool enabled = presetActionEnabled(i);
            const bool marked = enabled && g_list.marked == i;
            if (marked) H->drawFillRect(c, { 4.0f, y, all.w - 8.0f, kRow }, style(CU_COL_SELECTION), 2.0f);
            const CuColor ink = !enabled ? style(CU_COL_TEXT_DISABLED) : marked ? CU_WHITE : style(CU_COL_TEXT);
            H->drawText(c, { 12.0f, y, all.w - 24.0f, kRow }, tr(kPresetActions[i]), CU_FONT_LABEL, ink, CU_ALIGN_LEFT);
        }
        const float sep1Y = 4.0f + kRow * kPresetCrudCount;
        H->drawFillRect(c, { 8.0f, sep1Y + kSepH * 0.5f, all.w - 16.0f, 1.0f }, style(CU_COL_DIVIDER), 0.0f);
        const float sepY = 4.0f + kRow * kPresetActionCount + kSepH;
        H->drawFillRect(c, { 8.0f, sepY + kSepH * 0.5f, all.w - 16.0f, 1.0f }, style(CU_COL_DIVIDER), 0.0f);
        H->drawText(c, { 12.0f, sepY + kSepH, all.w - 24.0f, kHeadH }, tr("Saved presets"), CU_FONT_SMALL, style(CU_COL_TEXT_DIM), CU_ALIGN_LEFT);
        if (g_view.presets.empty()) {
            H->drawText(c, { kListLeft, sepY + kSepH + kHeadH, all.w - kListLeft - 10.0f, kRow },
                        tr("(None)"), CU_FONT_LABEL, style(CU_COL_TEXT_DISABLED), CU_ALIGN_LEFT);
        } else {
            for (size_t i = 0; i < g_view.presets.size(); ++i) {
                const auto& p = g_view.presets[i];
                const int logical = kPresetActionCount + static_cast<int>(i);
                const float y = presetRowY(logical);
                const bool marked = g_list.marked == logical;
                if (marked) H->drawFillRect(c, { 4.0f, y, all.w - 8.0f, kRow }, style(CU_COL_SELECTION), 2.0f);
                else if (p.active) H->drawFillRect(c, { 4.0f, y, all.w - 8.0f, kRow }, over(bg, 0.06f), 2.0f);
                const CuColor ink = (marked || p.active) ? CU_WHITE : style(CU_COL_TEXT);
                if (p.active) H->drawIcon(c, { 6.0f, y, 16.0f, kRow }, H->iconGlyph("checkmarkIcon"), ink, 12.0f);
                const Area pill{ all.w - 30.0f, y + 4.5f, 18.0f, 16.0f };
                H->drawFillRect(c, rectOf(pill), marked ? over(style(CU_COL_SELECTION), 0.14f) : style(CU_COL_BACKGROUND), 3.0f);
                H->drawText(c, rectOf(pill), std::to_string(p.slotCount).c_str(), CU_FONT_SMALL,
                            marked ? CU_WHITE : style(CU_COL_TEXT_DIM), CU_ALIGN_CENTER);
                H->pushClip(c, { kListLeft, y, (std::max)(0.0f, pill.x - kListLeft - 6.0f), kRow });
                H->drawText(c, { kListLeft, y, (std::max)(0.0f, pill.x - kListLeft - 6.0f), kRow },
                            p.name.c_str(), CU_FONT_LABEL, ink, CU_ALIGN_LEFT);
                H->popClip(c);
            }
        }
        H->drawStrokeRect(c, { 0.5f, 0.5f, all.w - 1.0f, all.h - 1.0f }, style(CU_COL_DIVIDER), 3.0f, 1.0f);
        return;
    }

    const SlotView* s = listSlot();
    const Control* control = listControl();
    if (!s || !control) return;
    const bool custom = g_list.mode == 0 && ((s->curve && s->curve->drawn) ||
        (control->kind == ControlKind::Pattern && s->sequence && s->sequence->enabled));
    const int32_t now = custom ? -1 : fx::optionOf(*control, slotValue(*s, g_list.mode));
    const int offset = hasCustomRow(*s, *control) ? 1 : 0;
    for (int row = 0; row < controlRowCount(*s, *control); ++row) {
        const int i = row - offset;
        const float y = 4.0f + kRow * static_cast<float>(row);
        const bool active = i < 0 ? (custom || (slotIsSlice(s) && now < 0)) : (i == now);
        const bool marked = row == g_list.marked;
        if (marked) H->drawFillRect(c, { 4.0f, y, all.w - 8.0f, kRow }, style(CU_COL_SELECTION), 2.0f);
        else if (active) H->drawFillRect(c, { 4.0f, y, all.w - 8.0f, kRow }, over(bg, 0.06f), 2.0f);
        const CuColor text = (marked || active) ? CU_WHITE : style(CU_COL_TEXT);
        if (active) H->drawIcon(c, { 6.0f, y, 16.0f, kRow }, H->iconGlyph("checkmarkIcon"), style(CU_COL_TEXT), 12.0f);
        else if (i < 0) {
            for (int gi = 0; gi < 3; ++gi) for (int gj = 0; gj < 3; ++gj)
                H->drawFillRect(c, { 9.0f + 3.5f * gi, y + 7.5f + 3.5f * gj, 2.5f, 2.5f }, style(CU_COL_TEXT_DIM), 0.5f);
        }
        if (i < 0) {
            const auto* seq = s->draft ? s->draft : s->sequence;
            const auto label = slotIsSlice(s) ? std::string(tr("Custom"))
                : (s->draft ? (zh ? "恢复 " : "Resume ") : (zh ? "自定义 " : "Custom ")) + std::to_string(seq->length) + (zh ? " 步" : " steps");
            H->drawText(c, { kListLeft, y, all.w - kListLeft - 6.0f, kRow }, label.c_str(), CU_FONT_LABEL, text, CU_ALIGN_LEFT);
            H->drawFillRect(c, { 6.0f, y + kRow - 1.0f, all.w - 12.0f, 1.0f }, style(CU_COL_DIVIDER), 0.0f);
        } else if (control->kind == ControlKind::Pattern) {
            drawSteps(c, kListLeft, y + kRow / 2.0f, control->options[i], text);
        } else {
            H->drawText(c, { kListLeft, y, all.w - kListLeft - 6.0f, kRow },
                        optionLabel(*s->effect, *control, control->options[i]), CU_FONT_LABEL, text, CU_ALIGN_LEFT);
        }
    }
    H->drawStrokeRect(c, { 0.5f, 0.5f, all.w - 1.0f, all.h - 1.0f }, style(CU_COL_DIVIDER), 3.0f, 1.0f);
}

void mouseList(void*, CuCanvas c, const CuMouseEvent* e)
{
    if (c != g_list.canvas) return;
    int row = -1;
    if (g_list.mode == kPickerList) {
        const float x = e->pos.x, y = e->pos.y - kHead;
        if (x >= 0 && x < 3 * kColumn && y >= 0 && y < kRows * kItem) row = int(x / kColumn) * kRows + int(y / kItem);
    } else if (g_list.mode == kPresetList) {
        if (e->pos.x >= 0 && e->pos.x < H->canvasBounds(c).w) row = presetRowAtY(e->pos.y);
    } else if (e->pos.y >= 4 && e->pos.x >= 0 && e->pos.x < H->canvasBounds(c).w) {
        row = int((e->pos.y - 4) / kRow);
    }
    if (row >= listSize()) row = -1;
    if (e->kind == CU_MOUSE_MOVE) mark(row);
    if (e->kind == CU_MOUSE_UP && e->buttons == CU_BUTTON_LEFT) pick(row);
}

int keyList(void*, CuCanvas c, const CuKeyEvent* e)
{
    if (c != g_list.canvas) return 1;
    const int32_t n = listSize(), now = g_list.marked;
    if (n <= 0) { if (e->vkey == VK_ESCAPE) closeList(); return 1; }
    if (g_list.mode == kPickerList && (e->vkey == VK_LEFT || e->vkey == VK_RIGHT)) {
        const int i = (std::max)(0, now);
        mark((std::min)(n - 1, ((i / kRows + (e->vkey == VK_RIGHT ? 1 : 2)) % 3) * kRows + i % kRows));
    }
    if (e->vkey == VK_UP) mark(now <= 0 ? n - 1 : now - 1);
    if (e->vkey == VK_DOWN) mark((now + 1) % n);
    if (e->vkey == VK_RETURN) pick(now);
    if (e->vkey == VK_ESCAPE) closeList();
    return 1;
}

void destroyedList(void*, CuCanvas c)
{
    if (c != g_list.canvas) return;
    g_list.canvas     = nullptr;
    g_list.closedAt   = GetTickCount64();
    g_list.closedMode = g_list.mode;
    g_list.closedSlot = g_list.slot;
    if (g_main.canvas) H->canvasInvalidate(g_main.canvas);
}

// --- main popup hit-testing & events -----------------------------------------------------------------------------------

struct Hit {
    enum Kind { None, Cell, Feel } kind = None;
    size_t slot = 0;
    size_t index = 0;
};

Hit cellAt(float x, float y)
{
    for (size_t s = 0; s < g_layout.cards.size() && s < g_view.slots.size(); ++s) {
        if (g_view.slots[s].collapsed) continue;
        const auto& cl = g_layout.cards[s];
        for (size_t i = 0; i < cl.cells.size(); ++i) {
            if (cl.cells[i].holds(x, y)) return { Hit::Cell, s, i };
        }
    }
    for (size_t i = 0; i < g_layout.feelCells.size(); ++i) {
        if (g_layout.feelCells[i].holds(x, y)) return { Hit::Feel, 0, i };
    }
    return {};
}

void openListInternal(size_t mode, size_t slot)
{
    static const uint32_t keys[] = { VK_RETURN, VK_ESCAPE, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT };
    closeList();
    if (!g_main.canvas) return;
    Area cell{};
    float wide = 180.0f;
    float high = 100.0f;
    int32_t marked = -1;

    if (mode == kPickerList) {
        if (slot >= g_layout.cards.size() || slot >= g_view.slots.size()) return;
        cell = g_layout.cards[slot].picker;
        wide = 3 * kColumn;
        high = kHead + kRows * kItem + 5.0f;
        const Entry* cur = g_view.slots[slot].effect ? findEntry(g_view.slots[slot].effect->id) : nullptr;
        marked = cur ? static_cast<int32_t>(cur - menu) : -1;
    } else if (mode == kPresetList) {
        cell = g_layout.preset;
        wide = 204.0f;
        for (const char* act : kPresetActions) {
            wide = (std::max)(wide, H->measureText(g_main.canvas, tr(act), CU_FONT_LABEL) + 28.0f);
        }
        for (const auto& p : g_view.presets) {
            wide = (std::max)(wide, H->measureText(g_main.canvas, p.name.c_str(), CU_FONT_LABEL) + kListLeft + 44.0f);
        }
        wide = (std::min)(wide, 320.0f);
        high = presetMenuHeight();
    } else {
        if (slot >= g_layout.cards.size() || !validSlot(slot)) return;
        const SlotView& s = g_view.slots[slot];
        if (mode >= s.effect->controls.size() || s.effect->controls[mode].kind == ControlKind::Number) return;
        const Control& c = s.effect->controls[mode];
        cell = g_layout.cards[slot].cells[mode];
        wide = cell.w;
        for (const char* o : c.options) {
            const float width = c.kind == ControlKind::Pattern ? 91.0f : H->measureText(g_main.canvas, optionLabel(*s.effect, c, o), CU_FONT_LABEL);
            wide = (std::max)(wide, width + kListLeft + 14.0f);
        }
        high = kRow * float(controlRowCount(s, c)) + 8.0f;
        const bool custom = mode == 0 && ((s.curve && s.curve->drawn) ||
            (c.kind == ControlKind::Pattern && s.sequence && s.sequence->enabled));
        const int32_t now = custom ? -1 : fx::optionOf(c, slotValue(s, mode));
        if (hasCustomRow(s, c)) marked = (custom || (slotIsSlice(&s) && now < 0)) ? 0 : (now >= 0 ? now + 1 : -1);
        else marked = now;
    }

    CuCanvasClass cls{};
    cls.paint     = paintList;
    cls.mouse     = mouseList;
    cls.key       = keyList;
    cls.destroyed = destroyedList;
    CuPopupDesc d{ sizeof d };
    d.flags    = CU_POPUP_CLOSE_ON_PRESS;
    d.canvas   = &cls;
    d.view     = g_main.view;
    d.rect     = { float(g_main.x) + cell.x, float(g_main.y) + cell.bottom() + 2.0f, wide, high };
    CuRect window{};
    if (g_api->space(g_main.view, nullptr, &window) == CU_POPUP_OK) {
        const float above = float(g_main.y) + cell.y - high - 2.0f;
        if (d.rect.y + high > window.y + window.h && above >= window.y) d.rect.y = above;
        d.rect.x = std::clamp(d.rect.x, window.x, window.x + (std::max)(0.0f, window.w - wide));
    }
    d.keys     = keys;
    d.keyCount = mode == kPickerList ? 6 : 4;
    g_list.mode   = mode;
    g_list.slot   = slot;
    g_list.marked = marked;
    CuCanvas made = nullptr;
    if (g_api->open(H, &d, &made) == CU_POPUP_OK) g_list.canvas = made;
}

void toggleList(size_t mode, size_t slot)
{
    if (g_list.canvas && g_list.mode == mode && g_list.slot == slot) closeList();
    else if (!(g_list.closedMode == mode && g_list.closedSlot == slot && GetTickCount64() - g_list.closedAt < 250)) {
        openListInternal(mode, slot);
    }
}

void pressMain(float x, float y)
{
    if (x < 18.0f && y < fx::kTabsHeight) {
        closeList();
        g_main.moving = true;
        g_main.gripX = x;
        g_main.gripY = y;
        H->canvasCaptureMouse(g_main.canvas, 1);
        return;
    }
    if (g_layout.preset.holds(x, y)) return toggleList(kPresetList, 0);
    if (g_layout.presetCopy.holds(x, y)) {
        closeList();
        if (g_do.copyChain) g_do.copyChain();
        return;
    }
    if (g_layout.presetPaste.holds(x, y)) {
        closeList();
        if (g_do.pasteChain) g_do.pasteChain();
        return;
    }
    if (g_layout.original.holds(x, y)) { if (g_do.compare) g_do.compare(true); return; }
    if (g_layout.preview.holds(x, y)) { if (g_do.compare) g_do.compare(false); return; }
    if (g_layout.cancel.holds(x, y)) return close();
    if (g_layout.capture.holds(x, y) && g_view.made && g_do.capture) return g_do.capture();
    if (g_layout.make.holds(x, y) && g_do.make) return g_do.make();
    if (g_layout.loop.holds(x, y) && g_view.mayLoop && g_do.loop) return g_do.loop();
    if (g_layout.dice.holds(x, y) && g_view.dice && g_do.dice) return g_do.dice();
    if (g_layout.add.holds(x, y) && g_view.slots.size() < fx::kMaxChainSlots) {
        closeList();
        if (g_do.addSlot) g_do.addSlot();
        return;
    }
    if (g_layout.feel.holds(x, y)) {
        const SlotView* act = activeSlot();
        const size_t n = act && act->effect ? act->effect->controls.size() : 0;
        const size_t nextAim = g_view.activeControl >= n ? 0 : n;
        if (g_do.aim) g_do.aim(nextAim);
        return;
    }

    // Per-card header buttons
    for (size_t s = 0; s < g_layout.cards.size() && s < g_view.slots.size(); ++s) {
        const auto& cl = g_layout.cards[s];
        if (!cl.header.holds(x, y)) continue;
        if (cl.picker.holds(x, y)) return toggleList(kPickerList, s);
        if (cl.edit.w > 0.0f && cl.edit.holds(x, y) && !g_view.slots[s].bypassed) {
            closeList();
            setEditorOpen(s, !(g_main.editingSlot == s));
            return;
        }
        if (cl.copy.holds(x, y)) {
            closeList();
            if (g_do.copySlot) g_do.copySlot(s);
            return;
        }
        if (cl.paste.holds(x, y)) {
            closeList();
            if (g_do.pasteSlot) g_do.pasteSlot(s);
            return;
        }
        if (cl.bypass.holds(x, y)) {
            closeList();
            if (g_do.slotBypass) g_do.slotBypass(s);
            return;
        }
        if (cl.up.w > 0.0f && cl.up.holds(x, y) && s > 0) {
            closeList();
            if (g_do.slotMove) g_do.slotMove(s, -1);
            return;
        }
        if (cl.down.w > 0.0f && cl.down.holds(x, y) && s + 1 < g_view.slots.size()) {
            closeList();
            if (g_do.slotMove) g_do.slotMove(s, 1);
            return;
        }
        if (cl.collapse.holds(x, y)) {
            closeList();
            if (g_do.slotCollapse) g_do.slotCollapse(s);
            return;
        }
        if (cl.remove.w > 0.0f && cl.remove.holds(x, y)) {
            closeList();
            if (g_do.slotRemove) g_do.slotRemove(s);
            return;
        }
        if (g_do.selectSlot) g_do.selectSlot(s);
        return;
    }

    const Hit hit = cellAt(x, y);
    if (hit.kind == Hit::Feel) {
        const SlotView* act = activeSlot();
        const size_t n = act && act->effect ? act->effect->controls.size() : 0;
        if (g_do.aim) g_do.aim(n + hit.index);
        g_main.dragging = true;
        g_main.dragFeel = true;
        g_main.dragCtrl = hit.index;
        g_main.from     = feelValue(hit.index);
        g_main.fromX    = x;
        H->canvasCaptureMouse(g_main.canvas, 1);
        return;
    }
    if (hit.kind == Hit::Cell && validSlot(hit.slot)) {
        const SlotView& s = g_view.slots[hit.slot];
        if (!slotApplies(s, hit.index)) return;
        if (g_do.selectSlot && g_view.activeSlot != hit.slot) g_do.selectSlot(hit.slot);
        if (g_do.aim) g_do.aim(hit.index);
        const Control& ctrl = s.effect->controls[hit.index];
        if (ctrl.kind != ControlKind::Number) {
            toggleList(hit.index, hit.slot);
            return;
        }
        g_main.dragging = true;
        g_main.dragFeel = false;
        g_main.dragSlot = hit.slot;
        g_main.dragCtrl = hit.index;
        g_main.from     = slotValue(s, hit.index);
        g_main.fromX    = x;
        H->canvasCaptureMouse(g_main.canvas, 1);
    }
}

void endDrag()
{
    if (!g_main.dragging && !g_main.moving) return;
    g_main.moving = false;
    g_main.dragging = false;
    H->canvasCaptureMouse(g_main.canvas, 0);
}

void mouseMain(void*, CuCanvas c, const CuMouseEvent* e)
{
    if (c != g_main.canvas || g_view.slots.empty()) return;
    g_main.at = { e->pos.x, e->pos.y, e->kind != CU_MOUSE_LEAVE };

    // Route events inside the active inline editor (or captured editor drags)
    if (const SlotView* ed = editorSlot()) {
        const Area& edArea = g_layout.cards[g_main.editingSlot].editor;
        const bool edCaptured = g_main.curvePoint >= 0 || g_main.grid.drag != fx::GridEditor::Idle;
        if (edArea.h > 0.0f && (edCaptured || edArea.holds(e->pos.x, e->pos.y))) {
            const float oy = edArea.y;
            if (slotIsSlice(ed)) return mouseMask(c, *ed, *e, oy);
            if (ed->curve) return mouseCurve(c, *ed, *e, oy);
            if (ed->sequence) return mouseGrid(c, *ed, *e, oy);
        }
    }

    const Hit hit = cellAt(e->pos.x, e->pos.y);
    const bool onNumber = hit.kind == Hit::Feel ||
        (hit.kind == Hit::Cell && validSlot(hit.slot) && slotApplies(g_view.slots[hit.slot], hit.index) &&
         g_view.slots[hit.slot].effect->controls[hit.index].kind == ControlKind::Number);
    const bool onChoice = hit.kind == Hit::Cell && validSlot(hit.slot) && slotApplies(g_view.slots[hit.slot], hit.index) &&
        g_view.slots[hit.slot].effect->controls[hit.index].kind != ControlKind::Number;

    switch (e->kind) {
    case CU_MOUSE_DOWN:
        if (e->buttons == CU_BUTTON_LEFT) pressMain(e->pos.x, e->pos.y);
        break;
    case CU_MOUSE_DOUBLE:
        if (hit.kind == Hit::Feel) {
            const double init = fx::kFeel[hit.index].initial;
            if (g_do.setFeel) g_do.setFeel(hit.index, init);
            else if (const SlotView* act = activeSlot(); act && g_do.set) g_do.set(act->effect->controls.size() + hit.index, init);
        } else if (onNumber && hit.kind == Hit::Cell) {
            if (g_do.selectSlot && g_view.activeSlot != hit.slot) g_do.selectSlot(hit.slot);
            if (g_do.set) g_do.set(hit.index, g_view.slots[hit.slot].effect->controls[hit.index].initial);
        } else {
            pressMain(e->pos.x, e->pos.y);
        }
        break;
    case CU_MOUSE_MOVE:
        if (g_main.moving) {
            g_main.pinned = true;
            g_main.x += int(std::lround(e->pos.x - g_main.gripX));
            g_main.y += int(std::lround(e->pos.y - g_main.gripY));
            place(g_main.view, g_main.x, g_main.y);
        } else if (g_main.dragging) {
            if (g_main.dragFeel) {
                const double nv = fx::dragged(fx::kFeel[g_main.dragCtrl], g_main.from, e->pos.x - g_main.fromX);
                if (g_do.setFeel) g_do.setFeel(g_main.dragCtrl, nv);
                else if (const SlotView* act = activeSlot(); act && g_do.set) g_do.set(act->effect->controls.size() + g_main.dragCtrl, nv);
            } else if (validSlot(g_main.dragSlot)) {
                const double nv = fx::dragged(g_view.slots[g_main.dragSlot].effect->controls[g_main.dragCtrl], g_main.from, e->pos.x - g_main.fromX);
                if (g_do.set) g_do.set(g_main.dragCtrl, nv);
            }
        }
        break;
    case CU_MOUSE_WHEEL: {
        static float sum = 0.0f;
        sum = sum * e->wheelY < 0.0f ? e->wheelY : sum + e->wheelY;
        const int32_t notches = static_cast<int32_t>(sum);
        sum -= static_cast<float>(notches);
        if (notches) {
            if (hit.kind == Hit::Feel) {
                if (g_do.turnFeel) g_do.turnFeel(hit.index, notches);
                else if (const SlotView* act = activeSlot(); act && g_do.turn) g_do.turn(act->effect->controls.size() + hit.index, notches);
            } else if (onNumber || onChoice) {
                if (g_do.selectSlot && g_view.activeSlot != hit.slot) g_do.selectSlot(hit.slot);
                if (g_do.turn) g_do.turn(hit.index, notches);
            } else if (g_do.turn) {
                g_do.turn(g_view.activeControl, notches);
            }
        }
        break;
    }
    case CU_MOUSE_UP:
    case CU_MOUSE_CAPTURE_LOST:
        endDrag();
        break;
    case CU_MOUSE_LEAVE:
        break;
    }
    if (c != g_main.canvas) return;
    H->canvasSetCursor(c, onNumber ? kSizeWE : onChoice ? kHand : kArrow);
    H->canvasInvalidate(c);
}

int keyMain(void*, CuCanvas c, const CuKeyEvent* e)
{
    if (c != g_main.canvas) return 1;
    if (const SlotView* ed = editorSlot()) {
        if (e->vkey == VK_ESCAPE || e->vkey == VK_RETURN) {
            if (g_main.curvePoint >= 0 || g_main.grid.drag != fx::GridEditor::Idle) H->canvasCaptureMouse(c, 0);
            g_main.curvePoint = -1;
            g_main.grid.drag = fx::GridEditor::Idle;
            setEditorOpen(g_main.editingSlot, false);
        } else if (ed->sequence) {
            if (e->vkey == VK_LEFT || e->vkey == VK_RIGHT) {
                g_main.grid.move(g_main.grid.first + (e->vkey == VK_LEFT ? -16 : 16), ed->sequence->length);
            } else if (e->vkey == VK_UP || e->vkey == VK_DOWN) {
                g_main.grid.changeLane(slotIsArp(ed), e->vkey == VK_UP ? -1 : 1);
            }
        }
        H->canvasInvalidate(c);
    } else if (g_do.key) {
        g_do.key(e->vkey);
    }
    return 1;
}

void timerMain(void*, CuCanvas c) { if (c == g_main.canvas && g_do.tick) g_do.tick(); }

void destroyedMain(void*, CuCanvas c)
{
    if (c != g_main.canvas) return;
    closeList();
    const auto closedFn = g_do.closed;
    g_main = {};
    if (closedFn) closedFn();
}

} // namespace

bool isOpen() { return g_main.canvas != nullptr; }

bool open(const CuHost* host, const CuPopupApi* api, CuView view, const Actions& actions)
{
    static const uint32_t keys[] = { VK_RETURN, VK_ESCAPE, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, '1', '2', '3', '4' };
    if (isOpen()) return true;
    H = host;
    const char* language = CU_HOST_HAS_FN(H, uiLanguage) ? H->uiLanguage() : nullptr;
    zh = language && std::string_view(language) == "zh";
    g_api = api;
    g_do  = actions;
    CuCanvasClass cls{};
    cls.paint     = paintMain;
    cls.mouse     = mouseMain;
    cls.key       = keyMain;
    cls.timer     = timerMain;
    cls.destroyed = destroyedMain;
    CuPopupDesc d{ sizeof d };
    d.flags    = CU_POPUP_FOCUS_WINDOW;
    d.canvas   = &cls;
    d.view     = view;
    d.keys     = keys;
    d.keyCount = static_cast<int>(std::size(keys));
    g_view = {};
    g_layout = {};
    CuCanvas c = nullptr;
    if (api->open(host, &d, &c) != CU_POPUP_OK) return false;
    g_main = {};
    g_main.canvas = c;
    g_main.view   = view;
    return true;
}

void close()
{
    if (g_main.canvas) g_api->close(H, g_main.canvas);
}

void show(const View& v)
{
    if (!g_main.canvas) return;
    bool slotsChanged = v.slots.size() != g_view.slots.size() || v.activeSlot != g_view.activeSlot;
    for (size_t i = 0; !slotsChanged && i < v.slots.size(); ++i) {
        if (v.slots[i].effect != g_view.slots[i].effect || v.slots[i].collapsed != g_view.slots[i].collapsed) slotsChanged = true;
    }

    size_t edSlot = SIZE_MAX;
    for (size_t i = 0; i < v.slots.size(); ++i) {
        if (v.slots[i].editorOpen && v.slots[i].effect && fx::effectHasEditor(*v.slots[i].effect)) {
            edSlot = i;
            break;
        }
    }
    if (!g_do.slotEditor && !slotsChanged && g_main.editingSlot < v.slots.size() && edSlot == SIZE_MAX) {
        // Preserve locally toggled editor state in Stage 1 single-slot adapter mode.
        edSlot = g_main.editingSlot;
    }
    if (edSlot != g_main.editingSlot) {
        g_main.editingSlot = edSlot;
        g_main.grid = {};
        g_main.curvePoint = -1;
    }
    if (slotsChanged) {
        closeList();
        endDrag();
    }

    g_view = v;
    for (size_t i = 0; i < g_view.slots.size(); ++i) {
        g_view.slots[i].editorOpen = (i == g_main.editingSlot);
    }

    std::vector<fx::CardSpec> specs;
    specs.reserve(g_view.slots.size());
    for (const auto& s : g_view.slots) specs.push_back({ s.effect, s.collapsed, s.editorOpen });
    g_layout = fx::chainLayoutOf(specs, g_view.dice);

    H->canvasInvalidate(g_main.canvas);
    if (g_list.canvas) H->canvasInvalidate(g_list.canvas);
}

float height()
{
    return g_layout.height > 0.0f ? g_layout.height : (fx::kTabsHeight + 3.0f + fx::kCardHeaderH + fx::kRowPitch + fx::kCardGap + fx::kFooterHeight);
}

bool place(CuView view, int32_t x, int32_t y)
{
    if (!g_main.canvas) return false;
    if (g_main.pinned) {
        CuRect window{};
        if (g_api->space(view, nullptr, &window) != CU_POPUP_OK) return false;
        x = std::clamp(g_main.x, int(window.x), int(window.x + (std::max)(0.0f, window.w - fx::kPopupWidth)));
        y = std::clamp(g_main.y, int(window.y), int(window.y + (std::max)(0.0f, window.h - height())));
    }
    if (g_list.canvas && (x != g_main.x || y != g_main.y)) closeList();
    g_main.view = view;
    g_main.x    = x;
    g_main.y    = y;
    const CuRect r{ static_cast<float>(x), static_cast<float>(y), fx::kPopupWidth, height() };
    return g_api->place(H, g_main.canvas, view, &r) == CU_POPUP_OK;
}

void hide()
{
    closeList();
    const CuRect none{};
    if (g_main.canvas) g_api->place(H, g_main.canvas, g_main.view, &none);
}

void openList(size_t control)
{
    if (control == kPresetList) openListInternal(kPresetList, 0);
    else openListInternal(control, g_view.activeSlot);
}

void openSlotPicker(size_t slot) { openListInternal(kPickerList, slot); }
void openPresetMenu() { openListInternal(kPresetList, 0); }
int32_t currentGridPageStart() { return g_main.grid.first; }

bool listIsOpen() { return g_list.canvas != nullptr; }

void closeList()
{
    if (g_list.canvas) g_api->close(H, g_list.canvas);
}

} // namespace cuantify::fxpopup
