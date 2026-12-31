#include "cuantify_effects_selftest.h"

#include "effects/effects.h"
#include "effects/chain.h"
#include "effects/listening.h"
#include "effects/popup_layout.h"
#include "effects/presets.h"
#include "effects/grid_editor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace cuantify;
using namespace cuantify::fx;

int g_failed = 0;
int g_passed = 0;

void check(bool cond, const char* expr, int line)
{
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        std::fprintf(stderr, "FAIL effects line %d: %s\n", line, expr);
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)
#define CHECK_NEAR(a, b, eps) check(std::fabs((a) - (b)) <= (eps), #a " ~= " #b, __LINE__)

constexpr double kBar = kTicksPerBar;
constexpr uint16_t kCMajor = 0xAB5;                     // C D E F G A B

const Effect& effect(const char* id) { return *findEffect(id); }

// Four bars of chords and a melody of two notes, ids from 1.
std::vector<RawNote> song()
{
    const int32_t chords[4][4] = { { 53, 57, 60, 64 }, { 55, 59, 62, 67 }, { 52, 55, 59, 62 }, { 57, 60, 64, 67 } };
    std::vector<RawNote> out;
    for (int32_t bar = 0; bar < 4; ++bar) {
        for (int32_t i = 0; i < 4; ++i) out.push_back({ bar * kBar, kBar, chords[bar][i], 96 - i * 4, out.size() + 1 });
    }
    out.push_back({ 2 * kBar + 480, 240, 72, 92, 17 });
    out.push_back({ 3 * kBar + 480, 480, 83, 100, 18 });
    return out;
}

Input overBox(double start, double end, int32_t low, int32_t high, std::vector<RawNote> notes = song())
{
    Input in;
    in.box.start = start;
    in.box.end   = end;
    in.box.low   = low;
    in.box.high  = high;
    in.notes     = std::move(notes);
    in.scale     = { { 0.0, kCMajor } };
    in.tempo     = 140.0;
    return in;
}

Result plain(const char* id, const Input& in, double human = 0.0) { return apply(effect(id), in, initialValues(effect(id)), human); }

Result with(const char* id, const Input& in, std::initializer_list<std::pair<const char*, const char*>> values)
{
    const Effect& e = effect(id);
    Values v = initialValues(e);
    for (const auto& [control, text] : values) {
        bool known = false;
        for (size_t i = 0; i < e.controls.size(); ++i) {
            if (std::string(control) == e.controls[i].id) known = readStored(e.controls[i], text, v[i]);
        }
        CHECK(known);
    }
    return apply(e, in, v, 0.0);
}

// Item i, or an empty one: a missing note fails its check and not the program.
template <class T>
const T& at(const std::vector<T>& items, size_t i)
{
    static const T none{};
    return i < items.size() ? items[i] : none;
}

std::vector<int32_t> pitches(const Result& r)
{
    std::vector<int32_t> out;
    for (const RawNote& n : r.notes) out.push_back(n.pitch);
    return out;
}
std::vector<double> starts(const Result& r)             // each once
{
    std::vector<double> out;
    for (const RawNote& n : r.notes) if (out.empty() || n.startTicks != out.back()) out.push_back(n.startTicks);
    return out;
}
bool same(const Result& a, const Result& b)
{
    const auto notes = [](const RawNote& x, const RawNote& y) {
        return x.startTicks == y.startTicks && x.lengthTicks == y.lengthTicks && x.pitch == y.pitch && x.velocity == y.velocity;
    };
    const auto pieces = [](const Piece& x, const Piece& y) {
        return x.id == y.id && x.start == y.start && x.length == y.length && x.copy == y.copy;
    };
    return a.gone == b.gone && a.end == b.end && std::equal(a.notes.begin(), a.notes.end(), b.notes.begin(), b.notes.end(), notes) &&
           std::equal(a.pieces.begin(), a.pieces.end(), b.pieces.begin(), b.pieces.end(), pieces);
}
bool allInScale(const Result& r, uint16_t classes)
{
    return std::all_of(r.notes.begin(), r.notes.end(), [&](const RawNote& n) { return (classes >> n.pitch % 12 & 1) != 0; });
}

// ---------------------------------------------------------------------------
// The rules every result keeps, worked out again from what goes in and what comes out.
// ---------------------------------------------------------------------------
struct Span { double start, end; bool isNew; };

std::string brokenRule(const Effect& e, const Input& in, const Result& r)
{
    const double start = in.box.start, end = in.box.end;
    const bool valid = std::isfinite(start) && std::isfinite(end) && end > start;
    if (r.notes.empty()) return r.gone.empty() && r.pieces.empty() ? "" : "no notes, but old ones change";
    if (!valid) return "notes without a box";
    if (r.notes.size() > kMaxNewNotes) return "too many notes";
    if (r.end > end || r.end <= start) return "end";

    std::map<uint64_t, const RawNote*> old;
    for (const RawNote& n : in.notes) old[n.id] = &n;
    const auto inBox = [&](const RawNote& n) {
        if (n.startTicks >= end || n.startTicks + n.lengthTicks <= start) return false;
        if (in.box.onlySelected) return std::find(in.box.selected.begin(), in.box.selected.end(), n.id) != in.box.selected.end();
        return n.pitch >= (std::min)(in.box.low, in.box.high) && n.pitch <= (std::max)(in.box.low, in.box.high);
    };
    std::set<uint64_t> changed(r.gone.begin(), r.gone.end());
    std::set<uint64_t> first;
    if (changed.size() != r.gone.size()) return "gone twice";
    for (const Piece& p : r.pieces) {
        if (!old.count(p.id) || std::count(r.gone.begin(), r.gone.end(), p.id)) return "piece of nothing";
        if (p.copy == first.insert(p.id).second) return "copy";
        const RawNote& n = *old[p.id];
        if (p.length < kSliver - 1e-6 || p.start < n.startTicks || p.start + p.length > n.startTicks + n.lengthTicks + 1e-6) return "piece";
        changed.insert(p.id);
    }
    if (std::none_of(in.notes.begin(), in.notes.end(), inBox)) {    // the rows of an empty box are the limit
        for (const RawNote& n : r.notes) {
            if (n.pitch < (std::min)(in.box.low, in.box.high) || n.pitch > (std::max)(in.box.low, in.box.high)) return "outside the rows";
        }
    }
    for (const uint64_t id : changed) if (!old.count(id) || !inBox(*old[id])) return "an old note outside the box changes";
    if (e.takes == Takes::Layer && (!r.gone.empty() || !r.pieces.empty())) return "layer changed a source note";
    if (e.takes == Takes::Nothing && !r.gone.empty()) return "it adds, but a note goes";

    // What sounds afterwards, by pitch.
    std::map<int32_t, std::vector<Span>> sounds;
    for (const RawNote& n : r.notes) {
        const double to = n.startTicks + n.lengthTicks;
        if (n.pitch < 0 || n.pitch > 127 || n.velocity < 1 || n.velocity > 127) return "pitch or velocity";
        if (n.lengthTicks < kShortestNote - 1e-6) return "too short";
        if (n.startTicks < 0.0 && start >= 0.0) return "before the project";
        if (n.startTicks < start && !std::strstr(e.id, "ornament")) return "before the box";
        if (to > r.end + 1e-6) return "behind the end";
        sounds[n.pitch].push_back({ n.startTicks, to, true });
    }
    for (const RawNote& n : in.notes) {
        if (!changed.count(n.id)) sounds[n.pitch].push_back({ n.startTicks, n.startTicks + n.lengthTicks, false });
    }
    for (const Piece& p : r.pieces) sounds[old[p.id]->pitch].push_back({ p.start, p.start + p.length, false });
    for (const auto& [pitch, spans] : sounds) {
        for (size_t i = 0; i < spans.size(); ++i) {
            for (size_t j = i + 1; j < spans.size(); ++j) {
                if (!spans[i].isNew && !spans[j].isNew) continue;   // two old ones may have been there like this
                if (spans[i].start < spans[j].end - 1e-6 && spans[j].start < spans[i].end - 1e-6) return "two notes on one pitch";
            }
        }
    }
    // Outside the box, and behind the place it stopped at, an old note sounds as before but for less than 1/64.
    for (const RawNote& n : in.notes) {
        for (const auto& [from, to] : { std::pair{ n.startTicks, (std::min)(start, n.startTicks + n.lengthTicks) },
                                        std::pair{ (std::max)(r.end, n.startTicks), n.startTicks + n.lengthTicks } }) {
            if (to - from < kSliver) continue;
            bool there = false;
            for (const Span& s : sounds[n.pitch]) there |= !s.isNew && s.start <= from + 1e-6 && s.end >= to - 1e-6;
            if (!there) return "outside the box something is missing";
        }
    }
    // What is replaced does not sound on in the box.
    if (e.takes != Takes::Nothing) {
        for (const Piece& p : r.pieces) if (p.start < r.end - 1e-6 && p.start + p.length > start + 1e-6) return "a replaced note sounds on";
    }
    return "";
}

void keepsRules(const Effect& e, const Input& in, const Values& v, double human, int line)
{
    const Result r = apply(e, in, v, human);
    const std::string broken = brokenRule(e, in, r);
    if (!broken.empty()) std::fprintf(stderr, "  %s: %s\n", e.id, broken.c_str());
    check(broken.empty(), "a common rule", line);
    check(same(r, apply(e, in, v, human)), "the same input gives the same notes", line);
}
#define KEEPS_RULES(e, in, v, human) keepsRules(e, in, v, human, __LINE__)

// ---------------------------------------------------------------------------
// The list, controls and values
// ---------------------------------------------------------------------------
void testList()
{
    CHECK(effects().size() == 17);
    std::set<std::string> ids;
    for (const Effect* e : effects()) {
        CHECK(ids.insert(e->id).second && *e->id && *e->name && *e->icon && e->run);
        CHECK(findEffect(e->id) == e);
        CHECK(e->main < e->controls.size());
        std::set<std::string> controls{ kHuman.id };
        for (const Control& c : e->controls) {
            CHECK(controls.insert(c.id).second && *c.name);
            CHECK(std::string(c.id).find_first_of(".;=") == std::string::npos);
            CHECK(validValue(c, c.initial) == c.initial);
            CHECK(!reading(c, c.initial).empty());
            CHECK((c.kind == ControlKind::Number) == c.options.empty());
            CHECK(c.kind != ControlKind::Number || (c.max > c.min && c.step > 0.0));
            for (const char* o : c.options) {
                CHECK(std::string(o).find(';') == std::string::npos);
                CHECK(c.kind != ControlKind::Pattern || std::string(o).size() == std::string(c.options[0]).size());
            }
            // From one end to the other and back, every value kept as text.
            double v = turned(c, c.initial, -1000);
            CHECK(turned(c, v, -1) == v);
            std::set<double> seen;
            for (; seen.insert(v).second; v = turned(c, v, 1)) {
                double back = -1.0;
                CHECK(readStored(c, stored(c, v), back) && back == v);
            }
            CHECK(turned(c, v, 1) == v && turned(c, c.initial, 1000) == v);
            CHECK(seen.count(c.initial) && (c.kind == ControlKind::Number ? seen.size() >= 3 : seen.size() == c.options.size() && seen.size() >= 2));
        }
    }
    CHECK(findEffect("glitter") == nullptr);
    CHECK(findEffect("") == nullptr);
}

void testValues()
{
    const Control &rhythm = effect("chop").controls[0], &gate = effect("chop").controls[1];
    const Control &rate = effect("arp").controls[1], &curve = effect("run").controls[2];
    CHECK(reading(gate, 70) == "70 %");
    CHECK(reading(rate, 3) == "1/16");
    CHECK(reading(curve, 0) == "Even");
    CHECK(reading(curve, 30) == "Faster 30");
    CHECK(reading(curve, -100) == "Slower 100");
    CHECK(reading(rhythm, rhythm.initial) == "1001001001001010");
    CHECK(reading(effect("arp").controls[2], 2) == "2");
    CHECK(validValue(gate, 71) == 70 && validValue(gate, -5) == 10 && validValue(gate, 1e300) == 100);
    CHECK(validValue(gate, std::nan("")) == 70);
    CHECK(validValue(rate, static_cast<double>(rate.options.size())) == 3 && validValue(rate, 2.5) == 3 && validValue(rate, -1) == 3);
    CHECK(validValue(rhythm, 65535) == 65535 && validValue(rhythm, 65536) == rhythm.initial && validValue(rhythm, 0) == 0);
    double v = 3;
    CHECK(!readStored(rate, "1/128", v) && !readStored(rate, "", v) && v == 3);
    CHECK(!readStored(gate, "70 %", v) && !readStored(gate, "", v) && !readStored(gate, "nan", v) && v == 3);
    CHECK(readStored(gate, "500", v) && v == 100);
    CHECK(!readStored(rhythm, "101", v) && !readStored(rhythm, "10010010010010x0", v) && v == 100);
    // A pattern of one's own: the wheel goes on to a ready one.
    CHECK(readStored(rhythm, "1000000000000000", v) && v == 1);
    CHECK(reading(rhythm, turned(rhythm, 1, 1)) == rhythm.options[0]);
    CHECK(reading(rhythm, turned(rhythm, 1, -1)) == rhythm.options[0]);
    CHECK(turned(rhythm, 1, 0) == 1);
}

void testMemory()
{
    EffectMemory m;
    CHECK(std::string(m.current().id) == "chop");
    CHECK(m.values(effect("arp")) == initialValues(effect("arp")));
    m.choose(effect("run"));
    m.values(effect("run"))[0] = 3;
    m.values(effect("chop"))[1] = 25;
    m.feel() = {35, 15, 60};
    CHECK(m.values(effect("run"))[0] == 3 && m.values(effect("run"))[1] == 0);

    EffectMemory again;
    again.read(m.text());
    CHECK(again.text() == m.text());
    CHECK(std::string(again.current().id) == "run" && again.feel().timing == 35 && again.feel().length == 15 && again.feel().velocity == 60 && again.values(effect("chop"))[1] == 25);
    // From another version: unknown effects, controls, options and broken text change nothing else.
    EffectMemory other;
    other.read("effect=glitter;glitter.density=40;chop.swing=3;chop.gate=30;arp.rate=1/128;arp.octaves=9;;x;=;human=;run.=1;.=");
    CHECK(std::string(other.current().id) == "chop" && !other.feel().active());
    CHECK(other.values(effect("chop"))[1] == 30 && other.values(effect("arp"))[1] == 3 && other.values(effect("arp"))[2] == 3);
    // Too many or too few values for an effect are no danger either.
    const Input in = overBox(0, kBar, 53, 67);
    CHECK(same(apply(effect("arp"), in, {}, 0), plain("arp", in)));
    auto extra = initialValues(effect("arp"));
    extra.insert(extra.end(), {99, 98});
    CHECK(same(apply(effect("arp"), in, extra, 0), plain("arp", in)));
    CHECK(same(apply(effect("arp"), in, { -7, 1e99, std::nan("") }, std::nan("")), plain("arp", in)));
}

// ---------------------------------------------------------------------------
// What an effect sees
// ---------------------------------------------------------------------------
std::vector<int32_t> chord(const Scene& s, double time, double length = 120.0)
{
    std::vector<int32_t> out;
    for (const Voice& v : s.chordAt(time, length)) out.push_back(v.pitch);
    return out;
}
std::vector<int32_t> stepIndexes(const Scene& s, double length)
{
    std::vector<int32_t> out;
    for (const Step& x : s.steps(length)) out.push_back(x.index);
    return out;
}
int beats(const Scene& s, double length)
{
    int n = 0;
    for (const Step& x : s.steps(length)) n += x.onBeat;
    return n;
}

void testScene()
{
    using P = std::vector<int32_t>;
    Input in = overBox(0, 2 * kBar, 53, 67);
    {
        const Scene s(in, false);
        CHECK(s.source() == Source::Box && s.notes().size() == 8);
        CHECK((chord(s, 0) == P{ 53, 57, 60, 64 }));
        CHECK((chord(s, kBar) == P{ 55, 59, 62, 67 }));
        CHECK((chord(s, kBar - 10) == P{ 55, 59, 62, 67 }));    // a step just before the change belongs to the new chord
        CHECK(s.stepped(0, 60, 2) == 64 && s.stepped(0, 60, -1) == 59 && s.stepped(0, 60, 7) == 72 && s.stepped(0, 60, -8) == 47);
        CHECK(s.stepped(0, 61, 1) == 62 && s.inScale(0, 61) == 60 && s.inScale(0, 60) == 60);
        CHECK(s.highest() == 127);
    }
    in.scale.clear();
    {
        const Scene s(in, false);
        CHECK(s.stepped(0, 61, 2) == 65 && s.stepped(0, 61, -1) == 60 && s.stepped(0, 61, 7) == 73 && s.inScale(0, 61) == 61);
        CHECK(s.rows(0).size() == 15);
    }
    // An empty box above the chords: their pitches in its rows; the rows are the limit.
    in = overBox(0, 2 * kBar, 69, 84);
    {
        const Scene s(in, false);
        CHECK(s.source() == Source::Around && s.lowest() == 69 && s.highest() == 84);
        CHECK((chord(s, 0) == P{ 69, 72, 76, 77, 81, 84 }));
    }
    // Nothing anywhere: a seventh chord of the scale from the lowest row; the Chord Track goes before.
    in = overBox(0, kBar, 60, 84, {});
    CHECK((chord(Scene(in, false), 0) == P{ 60, 64, 67, 71, 72, 76, 79, 83, 84 }));
    in.box.low = 61;
    CHECK((chord(Scene(in, false), 0) == P{ 62, 65, 69, 72, 74, 77, 81, 84 }));
    in.harmony = { { 0, kBar, 40, 80, 0 }, { 0, kBar, 44, 80, 0 }, { 0, kBar, 47, 80, 0 } };
    CHECK((chord(Scene(in, false), 0) == P{ 64, 68, 71, 76, 80, 83 }));
    // One row that is not in the scale.
    in = overBox(0, kBar, 61, 61, {});
    CHECK((chord(Scene(in, false), 0) == P{ 61 }));
    // A chord played by hand, one note after the other; the end of the chord before hangs over into the box.
    in = overBox(kBar, 2 * kBar, 40, 80, { { 0, kBar + 25, 50, 90, 1 }, { kBar, 900, 60, 90, 2 }, { kBar + 22, 900, 64, 90, 3 },
                                         { kBar + 45, 900, 67, 90, 4 } });
    {
        const Scene s(in, false);
        CHECK(s.notes().size() == 3);
        CHECK((chord(s, kBar) == P{ 60, 64, 67 }));
        CHECK((chord(s, kBar + 1200) == P{ 60, 64, 67 }));      // in the rest after it, too
        CHECK(Scene(in, true).notes().size() == 3);
    }
    // Notes selected: only they are in the box, whatever stands between them.
    in = overBox(0, 2 * kBar, 53, 67);
    in.box.onlySelected = true;
    in.box.selected = { 1, 3 };
    CHECK((chord(Scene(in, false), 0) == P{ 53, 60 }));
    in.box.selected.clear();
    CHECK(Scene(in, false).source() == Source::Around);
    // Boxes that are none.
    CHECK(Scene(overBox(480, 480, 0, 127), false).steps(120).empty());
    CHECK(Scene(overBox(std::nan(""), 480, 0, 127), false).steps(120).empty());
}

void testSteps()
{
    Input in = overBox(0, 2 * kBar, 0, 127, {});
    CHECK(stepIndexes(Scene(in, false), 120).size() == 32 && beats(Scene(in, false), 120) == 8);
    CHECK(stepIndexes(Scene(in, false), 160).size() == 24 && beats(Scene(in, false), 160) == 8);
    CHECK(Scene(in, false).steps(120)[16].index == 0);
    in.metres = { { 0, 7, 8 } };                        // two bars and a bit, counted anew in each
    in.box.end = 2 * 1680 + 480;
    CHECK(stepIndexes(Scene(in, false), 120).size() == 32 && beats(Scene(in, false), 120) == 16);
    CHECK(Scene(in, false).steps(120)[14].index == 0 && Scene(in, false).steps(120)[28].index == 0);
    CHECK((stepIndexes(Scene(in, false), 480) == std::vector<int32_t>{ 0, 1, 2, 3, 0, 1, 2, 3, 0 }));   // half a step is left: a step
    in.metres = { { 0, 6, 8 } };
    in.box.end = 1440;
    CHECK(stepIndexes(Scene(in, false), 120).size() == 12 && beats(Scene(in, false), 120) == 2);
    in.metres = { { 0, 4, 4 }, { kBar, 3, 4 } };        // the metre changes in the box
    in.box.end = kBar + 2 * 1440;
    {
        const std::vector<Step> s = Scene(in, false).steps(120);
        CHECK(s.size() == 16 + 24 && s[16].index == 0 && s[28].index == 0 && s[28].start == kBar + 1440);
    }
    // A box that begins 5 ticks before the bar line begins with that bar; the last step takes what is left.
    in.metres.clear();
    in.box.start = kBar - 5;
    in.box.end   = 2 * kBar + 20;
    {
        const std::vector<Step> s = Scene(in, false).steps(120);
        CHECK(s.size() == 16 && s[0].start == kBar - 5 && s[0].onBeat && !s[1].onBeat && s[4].onBeat && s.back().end == in.box.end);
    }
    in.box.end = in.box.start + 20;                     // shorter than any step
    CHECK(Scene(in, false).steps(120).size() == 1 && Scene(in, false).steps(120)[0].end == in.box.end);
    in = overBox(100, 1e12, 0, 127, {});                // longer than any box
    CHECK(Scene(in, false).end() == 100 + kLongestBox);
}

// ---------------------------------------------------------------------------
// The three effects
// ---------------------------------------------------------------------------
void testChop()
{
    using D = std::vector<double>;
    const Input in = overBox(0, 2 * kBar, 53, 67);
    Result r = plain("chop", in);
    CHECK(r.notes.size() == 48 && r.end == 2 * kBar);
    CHECK((r.gone == std::vector<uint64_t>{ 1, 2, 3, 4, 5, 6, 7, 8 }) && r.pieces.empty());
    CHECK((starts(with("chop", overBox(0, kBar, 53, 67), {})) == D{ 0, 360, 720, 1080, 1440, 1680 }));
    CHECK(at(r.notes, 0).pitch == 53 && at(r.notes, 3).pitch == 64);
    CHECK_NEAR(at(r.notes, 0).lengthTicks, 252.0, 1e-9);    // 70 % of 360
    CHECK(at(r.notes, 0).velocity == 104);                  // 96 * 1.08; the next one does not start on a beat: 96 * 0.73
    CHECK(at(r.notes, 4).velocity == 70);
    CHECK((starts(with("chop", overBox(0, kBar, 53, 67), { { "rhythm", "0010001000100010" } })) == D{ 240, 720, 1200, 1680 }));
    // A rhythm of rests only: nothing changes.
    r = with("chop", in, { { "rhythm", "0000000000000000" } });
    CHECK(r.empty() && r.gone.empty() && r.pieces.empty());
    // In bars of 3/4 it begins anew with each.
    Input odd = overBox(0, 2 * 1440, 53, 67);
    odd.metres = { { 0, 3, 4 } };
    CHECK((starts(plain("chop", odd)) == D{ 0, 360, 720, 1080, 1440, 1800, 2160, 2520 }));
    // A melody among the chords stays; alone it is taken.
    r = plain("chop", overBox(2 * kBar, 4 * kBar, 48, 88));
    CHECK(r.gone.size() == 8 && std::count(r.gone.begin(), r.gone.end(), 17u) == 0 && std::count(r.gone.begin(), r.gone.end(), 18u) == 0);
    CHECK((plain("chop", overBox(3 * kBar, 4 * kBar, 80, 88)).gone == std::vector<uint64_t>{ 18 }));
    // A chord that began before the box and goes on behind it: its ends stay.
    r = plain("chop", overBox(480, 960, 53, 67));
    CHECK(r.gone.empty() && r.pieces.size() == 8);
    CHECK(at(r.pieces, 0).id == 1 && at(r.pieces, 0).start == 0 && at(r.pieces, 0).length == 480 && !at(r.pieces, 0).copy);
    CHECK(at(r.pieces, 1).id == 1 && at(r.pieces, 1).start == 960 && at(r.pieces, 1).length == 960 && at(r.pieces, 1).copy);
    CHECK((starts(r) == D{ 480, 840 }));
    // Empty box above: at most four voices, all inside its rows.
    r = plain("chop", overBox(0, 2 * kBar, 69, 84));
    CHECK(r.notes.size() == 48 && r.gone.empty() && r.pieces.empty() && at(r.notes, 0).pitch == 69 && at(r.notes, 3).pitch == 77);
}

void testArp()
{
    using P = std::vector<int32_t>;
    const Input in = overBox(0, kBar, 53, 67);
    Result r = plain("arp", in);
    CHECK((pitches(r) == P{ 53, 57, 60, 64, 65, 69, 72, 76, 53, 57, 60, 64, 65, 69, 72, 76 }));     // octaves above the box
    CHECK(r.gone.size() == 4 && at(r.notes, 0).velocity == 100 && at(r.notes, 1).velocity == 75);
    CHECK_NEAR(at(r.notes, 0).lengthTicks, 96.0, 1e-9);
    const auto first = [&](const char* order, size_t count) {
        P p = pitches(with("arp", in, { { "order", order }, { "octaves", "1" } }));
        p.resize(count);
        return p;
    };
    CHECK((first("Down", 5) == P{ 64, 60, 57, 53, 64 }));
    CHECK((first("Up / Down", 7) == P{ 53, 57, 60, 64, 60, 57, 53 }));
    CHECK((first("Jump", 5) == P{ 53, 60, 57, 64, 53 }));
    // The next chord begins at its first note.
    CHECK(at(pitches(with("arp", overBox(0, 2 * kBar, 53, 67), { { "rate", "1/8T" }, { "octaves", "3" } })), 12) == 55);
    CHECK(with("arp", in, { { "rate", "1/32" } }).notes.size() == 32);
    // Empty box: inside its rows, whatever the octaves say.
    r = with("arp", overBox(0, kBar, 69, 84), { { "octaves", "3" } });
    CHECK((pitches(r) == P{ 69, 72, 76, 77, 81, 84, 69, 72, 76, 77, 81, 84, 69, 72, 76, 77 }));
    CHECK(allInScale(plain("arp", overBox(0, kBar, 61, 80, {})), kCMajor));
    // One note: its octaves. At the top of the keyboard nothing goes above it.
    CHECK((pitches(with("arp", overBox(0, kBar, 60, 60), { { "rate", "1/4" } })) == P{ 60, 72, 60, 72 }));
    CHECK((pitches(with("arp", overBox(0, kBar, 120, 127, { { 0, kBar, 122, 90, 1 } }), { { "rate", "1/4" } })) == P{ 122, 122, 122, 122 }));
    // 7/8 has 14 notes of 1/16 in a bar, the beat on every other one.
    Input odd = overBox(0, 1680, 53, 67);
    odd.metres = { { 0, 7, 8 } };
    r = plain("arp", odd);
    CHECK(r.notes.size() == 14 && at(r.notes, 2).velocity > at(r.notes, 1).velocity);
}

void testRun()
{
    using P = std::vector<int32_t>;
    // Every row of the scale once, over the whole box. Of the chord notes it meets it ends those it starts after.
    Input in = overBox(0, kBar, 60, 72, {});
    Result r = plain("run", in);
    CHECK((pitches(r) == P{ 60, 62, 64, 65, 67, 69, 71, 72 }));
    CHECK(at(r.notes, 1).startTicks == 240 && at(r.notes, 0).velocity == 70 && at(r.notes, 7).velocity == 104);
    in.scale.clear();
    CHECK(plain("run", in).notes.size() == 13);
    in.scale = { { 0, kCMajor }, { 960, 0x5AB } };      // another scale from the middle on
    r = plain("run", in);
    CHECK(std::all_of(r.notes.begin(), r.notes.end(), [](const RawNote& n) {
        return ((n.startTicks < 960 ? kCMajor : 0x5AB) >> n.pitch % 12 & 1) != 0;
    }));
    in.scale = { { 0, kCMajor } };
    CHECK((pitches(with("run", in, { { "direction", "Down" } })) == P{ 72, 71, 69, 67, 65, 64, 62, 60 }));
    CHECK(pitches(with("run", in, { { "direction", "Up / Down" } })).size() == 15);
    CHECK((pitches(with("run", in, { { "rate", "1/8" } })) == P{ 60, 62, 64, 65, 67, 69, 71, 72 }));
    CHECK(with("run", in, { { "rate", "1/32" } }).notes.size() == 32);
    CHECK(at(with("run", in, { { "curve", "100" } }).notes, 1).startTicks > 480);
    CHECK(at(with("run", in, { { "curve", "-100" } }).notes, 1).startTicks < 60);
    // Too many rows for a short box: some are left out, from the bottom to the top.
    in = overBox(0, 240, 24, 96, {});
    r = plain("run", in);
    CHECK(r.notes.size() == 8 && at(r.notes, 0).pitch == 24 && at(r.notes, 7).pitch > 80);

    // Between two notes: both stay as they are, the direction is theirs.
    in = overBox(0, 4 * kBar, 0, 127);
    in.box.onlySelected = true;
    in.box.selected = { 17, 18 };
    r = plain("run", in);
    CHECK((pitches(r) == P{ 74, 76, 77, 79, 81 }));
    CHECK(r.gone.empty() && r.pieces.empty() && at(r.notes, 0).startTicks > 2 * kBar + 480 && at(r.notes, 4).startTicks < 3 * kBar + 480);
    CHECK(!applies(effect("run"), effect("run").controls[1], in) && applies(effect("run"), effect("run").controls[0], in));
    CHECK(applies(effect("run"), effect("run").controls[1], overBox(0, kBar, 53, 67)));
    std::swap(in.notes[16].pitch, in.notes[17].pitch);
    CHECK((pitches(plain("run", in)) == P{ 81, 79, 77, 76, 74 }));
    in.notes[17].pitch = 81;                            // neighbours: nothing fits between
    CHECK(plain("run", in).empty());

    // Over a chord that sounds from before the box to behind it.
    in = overBox(480, 1440, 53, 67);
    r = plain("run", in);
    CHECK(r.gone.empty() && r.notes.size() == 9);
    KEEPS_RULES(effect("run"), in, initialValues(effect("run")), 0);
    double at57 = 0.0;
    for (const RawNote& n : r.notes) if (n.pitch == 57) at57 = n.startTicks;
    CHECK(std::any_of(r.pieces.begin(), r.pieces.end(), [&](const Piece& p) { return p.id == 2 && !p.copy && p.length == at57; }));
    CHECK(std::any_of(r.pieces.begin(), r.pieces.end(), [&](const Piece& p) { return p.id == 2 && p.copy && p.start == 1440; }));
}

void testRoll()
{
    using P = std::vector<int32_t>;
    const Input in = overBox(0, kBar, 0, 127, { { 0, kBar / 2, 60, 100, 1 }, { 5, kBar / 2, 64, 80, 2 }, { kBar / 2, kBar / 2, 67, 90, 3 } });
    Result r = with("roll", in, { { "motion", "Even" }, { "rate", "1/8" } });
    CHECK(r.gone.size() == 3 && r.notes.size() == 12);              // four times both notes of the chord, four times the other
    CHECK((starts(r) == std::vector<double>{ 0, 240, 480, 720, 960, 1200, 1440, 1680 }));
    CHECK(at(r.notes, 0).velocity == 100 && at(r.notes, 1).velocity == 80 && at(r.notes, 2).velocity == 82);
    CHECK_NEAR(at(r.notes, 0).lengthTicks, 180.0, 1e-9);
    const auto gaps = [&](const char* shape, const char* end = "1/32") {
        std::vector<double> t = starts(with("roll", in, { { "motion", shape }, { "end", end } })), out;
        for (size_t i = 1; i < t.size() && t[i] < kBar / 2; ++i) out.push_back(t[i] - t[i - 1]);
        return out;
    };
    const auto falling = [](const std::vector<double>& g) { return g.size() > 3 && std::is_sorted(g.rbegin(), g.rend()) && g.front() > g.back() * 1.5; };
    CHECK(falling(gaps("Ball")) && falling(gaps("Ramp")) && gaps("Ball").front() == 240.0);
    const auto slow = gaps("Ramp", "1/4");
    CHECK(slow.size() >= 2 && slow.front() < slow.back());
    const auto louder = with("roll", in, { {"motion","Ramp"}, {"level","Louder"} });
    const auto softer = with("roll", in, { {"motion","Ramp"}, {"level","Softer"} });
    CHECK(at(louder.notes,0).velocity == 35 && at(softer.notes,0).velocity == 100);
    CHECK(starts(louder) == starts(softer) && louder.notes[2].velocity > 35 && softer.notes[2].velocity < 100);
    EffectMemory old;
    old.read("roll.rate=1/16;roll.shape=Ball");
    CHECK(old.values(effect("roll"))[0] == 3 && old.values(effect("roll"))[1] == 2);
    old.read("roll.shape=Louder;roll.rate=1/8");
    CHECK(old.values(effect("roll"))[2] == 2 && old.values(effect("roll"))[1] == 0);
    const auto bounce = with("roll", overBox(0,kBar,0,127,{{0,kBar,60,100,1}}), {{"decay","16"},{"rate","1/8"},{"gate","61"}});
    CHECK(bounce.notes.size() == 17 && bounce.notes[1].startTicks == 240 && bounce.notes.back().startTicks < 1440);
    // The climb goes over the scale and begins anew after eight.
    r = with("roll", overBox(0, kBar, 0, 127, { { 0, kBar, 60, 100, 1 } }), { { "motion", "Even" }, { "climb", "1" }, { "rate", "1/16" } });
    CHECK((pitches(r) == P{ 60, 62, 64, 65, 67, 69, 71, 72, 60, 62, 64, 65, 67, 69, 71, 72 }));
    CHECK(reading(effect("roll").controls[4], 2) == "+2" && reading(effect("roll").controls[4], -1) == "-1" && reading(effect("roll").controls[4], 0) == "0");
    // An empty box: its lowest row.
    r = plain("roll", overBox(0, kBar, 61, 72, {}));
    CHECK(!r.empty() && at(r.notes, 0).pitch == 62 && r.gone.empty());
}

void testOrnament()
{
    using P = std::vector<int32_t>;
    const std::vector<RawNote> chord = { { kBar, kBar, 60, 100, 1 }, { kBar, kBar, 64, 100, 2 } };
    Input in = overBox(kBar, 2 * kBar, 0, 127, chord);
    Result r = plain("ornament", in);                               // two before the top note, which stays
    CHECK((pitches(r) == P{ 67, 65 }) && r.gone.empty() && r.pieces.empty());
    CHECK((starts(r) == std::vector<double>{ kBar - 120, kBar - 60 }) && at(r.notes, 0).velocity == 62 && at(r.notes, 1).velocity == 70);
    CHECK((pitches(with("ornament", in, { { "kind", "Octave" }, { "count", "3" } })) == P{ 76, 64, 76 }));
    r = with("ornament", in, { { "kind", "Trill" }, { "count", "4" } });
    CHECK((pitches(r) == P{ 65, 65, 65, 65 }) && at(r.notes, 0).startTicks == kBar + 60 && at(r.notes, 1).startTicks == kBar + 180);
    in.first = kBar;                                                // the part begins with the note: no room before it
    r = plain("ornament", in);
    CHECK((starts(r) == std::vector<double>{ kBar, kBar + 60 }) && (pitches(r) == P{ 67, 65 }));
    in.first = kBar - 60;
    CHECK(at(plain("ornament", in).notes, 0).startTicks == kBar);
    in.first = kBar - 120;
    CHECK(at(plain("ornament", in).notes, 0).startTicks == kBar - 120);
    in = overBox(kBar + 480, 2 * kBar, 0, 127, chord);              // it goes on from before the box
    r = plain("ornament", in);
    CHECK((starts(r) == std::vector<double>{ kBar + 480, kBar + 540 }));
    in = overBox(0, kBar, 60, 72, {});                              // empty: a note on every beat, with its own
    CHECK(with("ornament", in, { { "count", "1" } }).notes.size() == 5);
    r = with("ornament", in, { { "count", "1" }, { "target", "All" } });
    CHECK(at(r.notes, 0).pitch == 60 && r.notes.size() == 8);
}

void testSparkle()
{
    Input in = overBox(0, 4 * kBar, 0, 127, { { 0, 4 * kBar, 60, 100, 1 }, { 0, 4 * kBar, 64, 100, 2 }, { 0, 4 * kBar, 67, 100, 3 } });
    const Result few = with("sparkle", in, { { "density", "20" }, { "rhythm", "Free" } }), many = with("sparkle", in, { { "density", "70" }, { "rhythm", "Free" } }), all = with("sparkle", in, { { "density", "100" }, { "rhythm", "Free" } });
    CHECK(few.notes.size() > 3 && few.notes.size() < many.notes.size() && all.notes.size() == 64);
    CHECK(few.gone.empty() && few.pieces.empty());
    const auto offbeats = with("sparkle", in, {{"density", "100"}});
    CHECK(offbeats.notes.size() == 16);
    for (const auto& n : offbeats.notes) CHECK(std::fmod(n.startTicks,kPpq) == kPpq / 2);
    CHECK(with("sparkle", in, {{"density","100"},{"rhythm","Gaps"}}).empty());
    const auto has = [](const Result& r, const RawNote& n) {
        return std::any_of(r.notes.begin(), r.notes.end(), [&](const RawNote& x) { return x.startTicks == n.startTicks && x.pitch == n.pitch && x.velocity == n.velocity; });
    };
    CHECK(std::all_of(few.notes.begin(), few.notes.end(), [&](const RawNote& n) { return has(many, n); }));      // more only adds
    for (const RawNote& n : all.notes) CHECK(n.pitch > 67 && n.pitch <= 91 && (n.pitch % 12 == 0 || n.pitch % 12 == 4 || n.pitch % 12 == 7));
    const auto mean = [](const Result& r) { double sum = 0; for (const RawNote& n : r.notes) sum += n.pitch; return sum / (r.notes.empty() ? 1 : r.notes.size()); };
    CHECK(mean(with("sparkle", in, { { "height", "0" } })) + 6 < mean(with("sparkle", in, { { "height", "100" } })));
    in.seed = 9;
    CHECK(!(with("sparkle", in, { { "density", "20" }, { "rhythm", "Free" } }) == few));
    in = overBox(0, 2 * kBar, 72, 84, {});                          // empty: inside its rows
    for (const RawNote& n : with("sparkle", in, { { "density", "100" }, { "rhythm", "Free" } }).notes) CHECK(n.pitch >= 72 && n.pitch <= 84);
    in = overBox(0, kBar, 0, 127, { { 0, kBar, 127, 100, 1 } });    // nothing is above it
    CHECK(with("sparkle", in, { { "density", "100" }, { "rhythm", "Free" } }).empty());
}

// ---------------------------------------------------------------------------
// The common rules, with effects made for it
// ---------------------------------------------------------------------------
std::vector<NewNote> g_written;                         // what the next two write
void writeThem(const Scene&, const Values&, NewNotes& out) { for (const NewNote& n : g_written) if (!out.add(n)) return; }
const Effect kWrites   = { "writes", "", "", Takes::Nothing, false, {}, 0, writeThem };
const Effect kReplaces = { "replaces", "", "", Takes::Notes, false, {}, 0, writeThem };
const Effect kStands = { "ornament", "", "", Takes::Nothing, false, {}, 0, writeThem };

Result written(const Effect& e, const Input& in, std::vector<NewNote> notes, double human = 0.0)
{
    g_written = std::move(notes);
    KEEPS_RULES(e, in, {}, human);
    return apply(e, in, {}, human);
}

void testEdges()
{
    const Input in = overBox(kBar, 2 * kBar, 50, 70, { { kBar, 480, 60, 90, 1 } });
    // Cut at the end, dropped before the start and behind the end, never too short.
    Result r = written(kWrites, in, { { kBar - 10, 480, 62 }, { kBar, 1, 62 }, { 2 * kBar - 240, 480, 64 }, { 2 * kBar - 5, 100, 65 },
                                      { 2 * kBar, 100, 66 }, { 1e9, 1, 67 }, { std::nan(""), 1, 68 }, { kBar, std::nan(""), 69 } });
    CHECK(r.notes.size() == 2 && at(r.notes, 0).lengthTicks == kShortestNote && at(r.notes, 1).lengthTicks == 240);
    // Pitches: over notes the whole keyboard, in an empty box its rows.
    const std::vector<NewNote> high = { { kBar, 100, 49 }, { kBar, 100, 71 }, { kBar, 100, 127 }, { kBar, 100, 128 }, { kBar, 100, -1 } };
    CHECK(written(kWrites, in, high).notes.size() == 3);
    CHECK(written(kWrites, overBox(kBar, 2 * kBar, 50, 70, {}), high).empty());
    CHECK(written(kWrites, overBox(kBar, 2 * kBar, 71, 50, {}), high).notes.size() == 1);    // low and high the other way round
    // Velocity.
    r = written(kWrites, in, { { kBar, 100, 62, -20.0 }, { kBar, 100, 63, 900.0 } });
    CHECK(at(r.notes, 0).velocity == 1 && at(r.notes, 1).velocity == 127);
    // An ornament stands before a note that begins in the box, and only there.
    r = written(kStands, in, { { kBar - 60, 200, 62, 80, kBar }, { kBar - 60, 50, 63, 80, kBar - 5 }, { kBar - 60, 50, 64, 80, kBar + 700 },
                                 { kBar - 60, 50, 65 } });
    CHECK(r.notes.size() == 1 && at(r.notes, 0).pitch == 62 && at(r.notes, 0).lengthTicks == 60);
    Input first = overBox(0, kBar, 50, 70, { { 0, 480, 60, 90, 1 } });
    CHECK(written(kStands, first, { { -60, 50, 62, 80, 0 } }).empty());                     // not before the project
    // Before the box nothing old changes, also none the effect works on.
    const Input held = overBox(kBar, 2 * kBar, 50, 70, { { 0, kBar, 62, 90, 1 }, { kBar, 480, 60, 90, 2 } });
    CHECK(written(kStands, held, { { kBar - 60, 50, 62, 80, kBar } }).empty());
}

void testOnePitch()
{
    const Input in = overBox(0, kBar, 50, 70, { { 0, 960, 60, 90, 1 }, { 960, 480, 72, 90, 2 }, { 480, 480, 64, 90, 3 } });
    // New ones: the later ends the earlier; together they are one, the louder.
    Result r = written(kWrites, in, { { 0, 900, 62, 50 }, { 480, 100, 62, 60 }, { 485, 300, 62, 80 } });
    CHECK(r.notes.size() == 2 && at(r.notes, 0).lengthTicks == 480 && at(r.notes, 1).velocity == 80 && at(r.notes, 1).lengthTicks == 305);
    // An old one of the box is ended by a later one, stays when both start together, and ends a new one it starts after.
    r = written(kWrites, in, { { 480, 100, 60 } });
    CHECK(r.pieces.size() == 1 && at(r.pieces, 0).id == 1 && at(r.pieces, 0).length == 480 && r.notes.size() == 1);
    CHECK(written(kWrites, in, { { 20, 100, 60 } }).empty());
    r = written(kWrites, in, { { 240, 600, 64 } });
    CHECK(r.pieces.empty() && at(r.notes, 0).lengthTicks == 240);
    // One that is not in the box is left alone: ends the new one, or leaves no place for it.
    r = written(kWrites, in, { { 720, 480, 72 }, { 1200, 700, 72 } });
    CHECK(r.notes.size() == 1 && at(r.notes, 0).startTicks == 720 && at(r.notes, 0).lengthTicks == 240 && r.pieces.empty());
    // It is just ending: the new one waits for it.
    r = written(kWrites, in, { { 1430, 200, 72 } });
    CHECK(r.notes.size() == 1 && at(r.notes, 0).startTicks == 1440 && at(r.notes, 0).lengthTicks == 190);
    // ... and starts together with the next old one then: that one stays.
    Input two = overBox(0, 2 * kBar, 50, 80, { { 1465, 480, 72, 90, 1 }, { 960, 480, 72, 90, 2 } });
    two.box.onlySelected = true;
    two.box.selected = { 1 };
    CHECK(written(kWrites, two, { { 1425, 200, 72 } }).empty());
    // Replacing: no old note is in the way, only what stands before the box and what is not taken.
    r = written(kReplaces, in, { { 480, 100, 60 }, { 960, 100, 72 } });
    CHECK(r.notes.size() == 1 && r.gone.size() == 2 && r.pieces.empty());
}

void testCount()
{
    // 300 notes in time: 256 of them, and from there on the old ones stay.
    std::vector<NewNote> many;
    for (int i = 0; i < 300; ++i) many.push_back({ i * 60.0, 50, 60 + i % 5 });
    const Input in = overBox(0, 300 * 60, 40, 80, { { 0, 300 * 60, 50, 90, 1 }, { 16000, 100, 51, 90, 2 }, { 100, 100, 52, 90, 3 } });
    Result r = written(kReplaces, in, many);
    CHECK(r.notes.size() == 256 && r.end == 256 * 60 && r.gone == std::vector<uint64_t>{ 3 });
    CHECK(r.pieces.size() == 1 && at(r.pieces, 0).start == r.end && !at(r.pieces, 0).copy);
    // Never half a chord.
    many.clear();
    for (int i = 0; i < 100; ++i) for (int k = 0; k < 7; ++k) many.push_back({ i * 120.0 + k, 50, 60 + k });
    r = written(kReplaces, in, many);
    CHECK(r.notes.size() == 252 && r.end == 36 * 120);
    // Endless: as soon as there are enough the effect is told to stop, and the longest box is not worked through.
    r = plain("chop", overBox(0, 1e15, 53, 67));
    CHECK(r.notes.size() > 250 && r.notes.size() <= 256 && r.end < 25 * kBar);
    const Result run = with("run", overBox(0, 1e15, 53, 67, {}), { { "rate", "1/32" } });
    CHECK(run.notes.size() == 256 && run.end == 256 * 60);
}

void testHuman()
{
    Input in = overBox(0, 2 * kBar, 53, 67);
    in.harmony = {{0, 2 * kBar, 48, 80, 998}, {0, 2 * kBar, 52, 80, 999}};
    for (const Effect* e : effects()) {
        // Connect needs actual gaps; the default test chords are fully legato.
        Input phrase = in;
        if (std::string_view(e->id) == "connect")
            for (auto& note : phrase.notes) note.lengthTicks = 480;
        const Result still = plain(e->id, phrase), moved = plain(e->id, phrase, 100);
        CHECK(still.notes.size() == moved.notes.size() && !same(still, moved));
        const double most = kHumanMs * 140.0 * 480.0 / 60000.0;
        std::map<int32_t, std::vector<const RawNote*>> a, b;
        for (const RawNote& n : still.notes) a[n.pitch].push_back(&n);
        for (const RawNote& n : moved.notes) b[n.pitch].push_back(&n);
        bool near = true;
        for (const auto& [pitch, notes] : a) {
            for (size_t i = 0; i < notes.size() && notes.size() == b[pitch].size(); ++i) {
                near &= std::fabs(notes[i]->startTicks - b[pitch][i]->startTicks) <= most + 1e-6;
                near &= std::abs(notes[i]->velocity - b[pitch][i]->velocity) <= 31;
            }
        }
        CHECK(near);
        KEEPS_RULES(*e, phrase, initialValues(*e), 100);
    }
    // However fast the notes are, their order stays.
    for (const double rate : { 3.0, 4.0, 5.0 }) {
        CHECK(pitches(apply(effect("arp"), in, { 0, rate, 3 }, 100)) == pitches(apply(effect("arp"), in, { 0, rate, 3 }, 0)));
    }
    // A new note that lands a little before the replaced one it stands for is not lost.
    Input later = overBox(0, kBar, 50, 70, { { 360, 360, 60, 90, 1 }, { 720, 1200, 64, 90, 2 } });
    const size_t count = plain("chop", later).notes.size();
    for (later.seed = 1; later.seed <= 40; ++later.seed) CHECK(plain("chop", later, 15).notes.size() == count);
    // The dice: another throw, and back.
    Input other = in;
    other.seed = 2;
    CHECK(!same(plain("arp", in, 50), plain("arp", other, 50)));
    CHECK(same(plain("arp", in), plain("arp", other)));
    // Turning another control moves no note that stays: the throw belongs to its place.
    const Result one = apply(effect("arp"), in, { 0, 3, 1 }, 50), two = apply(effect("arp"), in, { 0, 3, 2 }, 50);
    CHECK(at(one.notes, 2).startTicks == at(two.notes, 2).startTicks && at(one.notes, 2).velocity == at(two.notes, 2).velocity);
    const Scene s(in, false);
    CHECK(s.chance(1, 0) == s.chance(1, 0) && s.chance(1, 0) != s.chance(1, 1) && s.chance(1, 0) != s.chance(2, 0));
    double sum = 0.0;
    for (uint32_t i = 0; i < 1000; ++i) sum += s.chance(i, 0);
    CHECK_NEAR(sum / 1000.0, 0.5, 0.05);
}

// 1000 random boxes, each with the three effects and with one that writes anything anywhere.
struct Random {
    uint32_t seed;
    uint32_t next = 0;
    double   unit() { return throwDice(seed, next++, 77); }
    int32_t  upTo(int32_t n) { return static_cast<int32_t>(unit() * n); }
    double   range(double a, double b) { return a + (b - a) * unit(); }
    bool     chance(double p) { return unit() < p; }
};

void testRandom()
{
    size_t notes = 0, cut = 0, gone = 0, full = 0, empty = 0;
    for (uint32_t round = 0; round < 1000; ++round) {
        Random x{ round };
        const bool onGrid = x.chance(0.5);
        const auto time = [&](double most) { const double t = x.unit() * most; return onGrid ? std::round(t / 120.0) * 120.0 : t; };
        Input in;
        in.box.start = time(4 * kBar);
        in.box.end   = in.box.start + (x.chance(0.05) ? x.range(1, 100) : x.chance(0.1) ? x.range(1, 100) * kBar : 120.0 + time(4 * kBar));
        in.box.low   = x.upTo(128);
        in.box.high  = x.chance(0.2) ? x.upTo(128) : in.box.low + x.upTo(25);
        const int32_t count = x.chance(0.2) ? 0 : x.upTo(40), center = x.chance(0.7) ? in.box.low : x.upTo(128);
        for (int32_t i = 0; i < count; ++i) {
            const double start = time(8 * kBar);
            const int32_t voices = x.chance(0.4) ? 1 + x.upTo(5) : 1;
            for (int32_t k = 0; k < voices; ++k) {
                in.notes.push_back({ start + (onGrid ? 0.0 : x.range(0, 20)), x.chance(0.1) ? x.range(0.5, 40) : 30.0 + time(2 * kBar),
                                     std::clamp(center + x.upTo(24) - 6, 0, 127), 1 + x.upTo(127), in.notes.size() + 1 });
            }
        }
        if (x.chance(0.3)) for (int32_t i = 0; i < 4; ++i) in.harmony.push_back({ time(4 * kBar), kBar, x.upTo(128), 80, 0 });
        if (x.chance(0.6)) for (int32_t i = 0; i <= x.upTo(3); ++i) in.scale.push_back({ i * kBar, static_cast<uint16_t>(x.upTo(4096)) });
        if (x.chance(0.6)) {
            const int32_t units[] = { 2, 4, 8, 16 };
            double at = 0.0;
            for (int32_t i = 0; i <= x.upTo(3); ++i) {
                in.metres.push_back({ at, 1 + x.upTo(15), units[x.upTo(4)] });
                at += in.metres.back().bar() * (1 + x.upTo(3));
            }
        }
        if (!in.notes.empty() && x.chance(0.3)) {
            in.box.onlySelected = true;
            for (const RawNote& n : in.notes) if (x.chance(0.4)) in.box.selected.push_back(n.id);
        }
        in.tempo = x.range(40, 300);
        in.seed  = round;
        const double human = x.chance(0.5) ? 0.0 : 5.0 * x.upTo(21);

        for (const Effect* e : effects()) {
            Values v;
            for (const Control& c : e->controls) v.push_back(turned(c, turned(c, c.initial, -1000), x.upTo(24)));
            KEEPS_RULES(*e, in, v, human);
            const Result r = apply(*e, in, v, human);
            notes += r.notes.size();
            cut   += r.pieces.size();
            gone  += r.gone.size();
            full  += r.end < in.box.end;
            empty += r.empty();
        }
        g_written.clear();
        for (int32_t i = x.upTo(400); i > 0; --i) {
            g_written.push_back({ in.box.start + x.range(-500, in.box.end - in.box.start + 500), x.range(-10, 700), x.upTo(140) - 6,
                                  x.range(-50, 200), x.chance(0.3) ? in.box.start + x.range(-100, 1000) : kLeadsNowhere });
        }
        if (x.chance(0.3)) for (const RawNote& n : in.notes) g_written.push_back({ n.startTicks - 60, 50, n.pitch + 1, 80, n.startTicks });
        KEEPS_RULES(kStands, in, {}, human);
        const Effect ornamentsAndReplaces = { "ornament-replaces", "", "", Takes::Notes, false, {}, 0, writeThem };
        KEEPS_RULES(ornamentsAndReplaces, in, {}, human);
    }
    std::printf("note effects, 1000 random boxes: %zu new notes, %zu pieces of old ones, %zu gone; %zu results at the limit, %zu empty\n",
                notes, cut, gone, full, empty);
}

void testCompactEffects()
{
    EffectMemory memory;
    memory.read("human=35");
    CHECK(memory.feel().timing == 35 && memory.feel().velocity == 35 && memory.feel().length == 0);
    const Input lead = overBox(0, kBar, 70, 84, { { 0, 210, 74, 90, 1 }, { 480, 210, 74, 90, 2 },
        { 960, 210, 74, 90, 3 }, { 1440, 210, 74, 90, 4 } });
    Input song = lead;
    song.harmony = { {0, 960, 60, 80, 5}, {960, 960, 65, 80, 6} };
    CHECK(plain("follow", lead).empty());
    CHECK((pitches(plain("follow", song)) == std::vector<int32_t>{72, 72, 77, 77}));
    CHECK(plain("follow", song).gone.size() == 4);
    Input voices = overBox(0,kBar,60,80,{{0,960,74,90,1},{480,240,72,80,2}});
    voices.harmony = {{0,kBar,60,90,3},{0,kBar,64,90,4}};
    // An unselected sustained C in the same part must not absorb the E above it.
    const auto held = overBox(0,kBar,61,80,{{0,kBar,60,90,1},{240,240,64,80,2},{720,240,74,80,3}});
    const auto kept = plain("follow",held);
    CHECK((pitches(kept) == std::vector<int32_t>{64,72}) && kept.gone.size() == 2 && kept.pieces.empty());
    auto otherPart = overBox(0,kBar,61,80,{{240,240,64,80,2}});
    otherPart.harmony = {{0,kBar,60,90,1}};
    CHECK((pitches(plain("follow",otherPart)) == std::vector<int32_t>{60}));
    const auto safe = plain("follow", voices);
    CHECK((pitches(safe) == std::vector<int32_t>{76,72}) && safe.notes[0].lengthTicks == 960);
    Input range = overBox(0, kBar, 60, 72, {});
    range.harmony = { {0,kBar,48,60,0},{0,kBar,52,60,0},{0,kBar,55,60,0} };
    CHECK((pitches(with("run",range,{{"source","Chord"}})) == std::vector<int32_t>{60,64,67,72}));
    CHECK((pitches(with("run",range,{{"source","Chromatic"},{"stride","2"}})) == std::vector<int32_t>{60,62,64,66,68,70,72}));
    CHECK(with("run",range,{{"count","9"}}).notes.size() == 9);
    CHECK(plain("connect",overBox(0,2*kBar,53,67)).empty());
    CHECK(with("connect",lead,{{"density","100"}}).notes.size()==6);
    const Input triad = overBox(0,kBar,60,72,{{0,kBar,64,90,1},{0,kBar,67,90,2},{0,kBar,72,90,3}});
    CHECK((pitches(with("bass",triad,{{"style","Root"}})) == std::vector<int32_t>(8,48)));
    CHECK(plain("bass",triad).gone.empty());
    const auto lowLine = overBox(0,kBar,48,60,{{0,kBar,48,94,1},{480,480,52,90,2}});
    const auto layered = with("bass",lowLine,{{"style","Root"}});
    CHECK(layered.gone.empty() && layered.pieces.empty());
    CHECK(layered.notes.size() == 8 && layered.notes.front().pitch == 36);
    const auto jump = with("bass",lowLine,{{"style","Octave jump"}});
    CHECK(jump.notes.size() == 8 && jump.notes[1].pitch == jump.notes[0].pitch+12 && jump.notes[1].pitch < 48);
    const auto doubled = with("harmony",lowLine,{{"voice","3rd below"},{"guide","Interval"}});
    CHECK(doubled.gone.empty() && doubled.pieces.empty());
    CHECK(plain("harmony",lead).gone.empty() && plain("harmony",lead).notes.size()==4);
    CHECK(with("rhythm",triad,{{"pulses","5"}}).notes.size()==15);
    CHECK(plain("seed",range) == plain("seed",range));
    CHECK(with("seed",range,{{"density","100"},{"voices","1"}}).notes.size()==16);
    CHECK(with("shape",range,{{"form","Rise"},{"density","100"}}).notes.back().pitch==72);
    const Input crossing = overBox(0,960,60,84,{{0,480,60,80,1},{0,480,64,90,2},{480,480,60,96,3},{480,480,72,92,4}});
    const auto clash = with("recombine",crossing,{{"offset","1"},{"ends","Lock"}});
    CHECK(clash.empty() && clash.gone.empty());
    const auto swap = with("recombine",crossing,{{"order","Reverse"},{"ends","Include"}});
    CHECK((pitches(swap)==std::vector<int32_t>{60,72,60,64}));
    const auto warp = plain("warp", lead);
    CHECK(warp.notes.size() == 4 && warp.notes[1].startTicks > 480);
    CHECK((starts(with("warp", lead, {{"amount","0"}})) == std::vector<double>{0,480,960,1440}));
    const auto chopped = plain("slice", lead);
    CHECK(chopped.notes.size() == 6 && chopped.notes[2].startTicks == 960 && chopped.notes[4].startTicks == 1510);
    Envelope hand;
    const auto first = hand.paint(0,-1,1,0);
    hand.paint(0, first, 0, 1);
    CHECK(hand.value(1,0) == 1 && hand.value(1,0.5) == 0.5 && hand.value(1,1) == 0);
    Envelope again;
    CHECK(again.read(hand.text()) && again == hand);
    CHECK(!again.read("bad") && !again.read(std::string(99,'9')) && again == hand);
    auto custom = lead;
    custom.envelope = &hand;
    const auto descending = plain("velocity", custom);
    CHECK(descending.notes.front().velocity > descending.notes.back().velocity && starts(descending) == starts(plain("velocity",lead)));
    CHECK(plain("warp", custom).notes[1].startTicks < 480);
    CHECK(again.read("") && !again.drawn && again.value(0,1) == 1);
    const auto shaped = plain("velocity", lead);
    CHECK(shaped.notes.size() == 4 && shaped.notes[2].velocity > shaped.notes[0].velocity);
    const auto& e = effect("warp");
    const auto v = initialValues(e);
    const auto varied = apply(e, lead, v, Feel{0,100,0});
    CHECK(starts(varied) == starts(warp) && varied.notes[1].velocity == 90 && varied.notes[1].lengthTicks != warp.notes[1].lengthTicks);
    const auto dyn = apply(e, lead, v, Feel{0,0,100});
    CHECK(starts(dyn) == starts(warp) && dyn.notes[1].lengthTicks == warp.notes[1].lengthTicks);
    const Input pad = overBox(0,kBar,0,127,{{0,kBar,60,100,1}});
    Sequence even = Sequence::make(false, 0);
    even.hits[7].level = 53;
    even.distribute(5);
    CHECK(even.countHits()==5 && even.hits[0].note && even.hits[4].note && even.hits[7].note && even.hits[10].note && even.hits[13].note);
    CHECK(even.hits[7].level==53 && even.enabled);
    bool distributes = true;
    for (int n = 1; n <= Sequence::capacity; ++n) {
        even.length = n;
        for (int k = 0; k <= n; ++k) {
            even.distribute(k);
            distributes &= even.countHits() == k;
        }
    }
    CHECK(distributes);
    GridEditor editor;
    Sequence seq = Sequence::make(false, 0);
    seq.length = 128;
    editor.move(999, seq.length);
    CHECK(editor.first == 112);
    CHECK(editor.index(GridEditor::strip.right()-1) == 127);
    editor.paint(seq, false, GridEditor::strip.right()-1, 45);
    CHECK(seq.enabled && seq.hits[127].note == 1 && seq.hits[126].note == 0);
    const auto saved = seq.text();
    Sequence read;
    CHECK(read.read(saved) && read == seq);
    CHECK(!read.read(saved.substr(0, saved.size()-1)) && read == seq);
    CHECK(!read.read("1,129," + saved) && read == seq);
    Input longPad = overBox(0, 8*kBar, 0, 127, {{0,8*kBar,60,96,1}});
    longPad.sequence = &seq;
    const auto tail = plain("chop", longPad);
    CHECK(tail.notes.size() == 1 && tail.notes.front().startTicks == 127*120);
    seq.hits[127].divisions = 3;
    seq.hits[127].octave = 1;
    const auto ratchet = plain("arp", longPad);
    CHECK(ratchet.notes.size() == 3 && ratchet.notes.front().pitch == 72 && ratchet.notes.back().startTicks == 127*120+80);
    CHECK(seq.text().size() < 4096);
    editor.offset = 0;
    editor.scrollTo(GridEditor::left,128);
    CHECK(editor.first == 0 && editor.thumb(128).w == GridEditor::width/8);
    const auto fixed = with("chop", pad, {{"unit","One step"},{"gate","100"}});
    CHECK(!fixed.empty() && fixed.notes[0].lengthTicks == 120);
    CHECK(with("chop", pad, {{"chance","0"}}).empty());
    CHECK(with("roll", pad, {{"fit","Fill"},{"gate","100"},{"decay","16"}}).notes.back().startTicks > 1800);
    CHECK(memory.text().size() < 2048);
}

void testLayout()
{
    const auto apart = [](const Area& a, const Area& b) { return a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y; };
    for (const Effect* e : effects()) {
        const auto inside = [e](const Area& a) { return a.w > 0 && a.h > 0 && a.x >= 1 && a.y >= 1 && a.right() <= kPopupWidth - 1 && a.bottom() <= heightOf(*e) - 1; };
        const PopupLayout l = layoutOf(*e);
        const auto order = displayOrder(*e);
        CHECK(l.cells.size() == e->controls.size() + 3 && order.size() == l.cells.size());
        CHECK(e->controls.size() >= 3 && e->controls.size() <= 9);
        for (size_t i=0; i<order.size(); ++i) {
            CHECK(std::count(order.begin(),order.end(),i)==1);
            if (i) {
                const Area prev = l.cells[order[i-1]], next = l.cells[order[i]];
                CHECK(prev.bottom()<=next.y || (prev.y==next.y && prev.right()<=next.x+0.001f));
            }
            if (i >= e->controls.size()) continue;
            const Control& control = e->controls[i];
            if (control.kind == ControlKind::Pattern) CHECK(order.front()==i && l.cells[i].x==5 && l.cells[i].w>=128);
            if (std::string_view(control.id)=="rate") CHECK(order[1]==i);
            if (std::string_view(control.id)=="gate") CHECK(order[2]==i);
            if (std::string_view(control.id)=="accent") CHECK(order[3]==i);
        }
        {
            std::vector<Area> all = {l.picker, l.feel, l.cancel, l.original, l.preview};
            if (l.grid.w > 0) all.push_back(l.grid);
            for (const Area& c : l.cells) if (c.w > 0) all.push_back(c);
            for (const Area& a : { l.capture, l.page, l.loop, l.make, l.dice, l.count }) all.push_back(a);
            for (size_t i = 0; i < all.size(); ++i) {
                CHECK(inside(all[i]));
                for (size_t j = i + 1; j < all.size(); ++j) CHECK(apart(all[i], all[j]));
            }
            for (const Area& c : l.cells) CHECK(c.w >= 95 && c.h >= 40);
            // Row 1 aligns to Row 0 columns; 9th control (if any) and optional Grid button align to l.count.
            for (size_t i = 4; i < e->controls.size(); ++i) {
                if (i < 8) CHECK(l.cells[order[i]].x == l.cells[order[i - 4]].x && l.cells[order[i]].w == l.cells[order[i - 4]].w);
                else CHECK(l.cells[order[i]].x == l.count.x && l.cells[order[i]].w == l.count.w);
            }
            if (l.grid.w > 0) CHECK(l.grid.x == l.count.x && l.grid.w == l.count.w);
            CHECK(l.original.right() == l.preview.x && l.picker.w >= 134 && l.page.w >= 86);
        }
    }
    {
        const Area ed[] = { GridEditor::back, GridEditor::toggle, GridEditor::length, GridEditor::even,
                            GridEditor::lane, GridEditor::previous, GridEditor::position, GridEditor::next,
                            GridEditor::strip, GridEditor::scroll };
        CHECK(GridEditor::cell == 38.0f && GridEditor::width == 608.0f);
        CHECK(GridEditor::strip.y > 32.0f && GridEditor::scroll.bottom() < kEditorHeight);
        for (size_t i = 0; i < std::size(ed); ++i) {
            CHECK(ed[i].w > 0 && ed[i].h > 0 && ed[i].x >= 1 && ed[i].y >= 1 &&
                  ed[i].right() <= kPopupWidth - 1 && ed[i].bottom() <= kEditorHeight - 1);
            for (size_t j = i + 1; j < std::size(ed); ++j) CHECK(apart(ed[i], ed[j]));
        }
    }

    const Control gate = number("gate", "Gate", 10, 100, 5, 70, "%"), curve = number("curve", "Curve", -100, 100, 10, 0, "");
    CHECK_NEAR(litOf(gate, 55).from, 0.0, 1e-9);
    CHECK_NEAR(litOf(gate, 55).to, 0.5, 1e-9);
    CHECK_NEAR(litOf(curve, -50).from, 0.25, 1e-9);
    CHECK_NEAR(litOf(curve, -50).to, 0.5, 1e-9);
    CHECK(litOf(curve, 0).from == litOf(curve, 0).to);
    const Control& rhythm = effect("chop").controls[0];
    CHECK(optionOf(rhythm, rhythm.initial) == 0 && optionOf(rhythm, 5.0) == -1);
    for (int32_t i = 0; i < static_cast<int32_t>(rhythm.options.size()); ++i) CHECK(optionOf(rhythm, valueOfOption(rhythm, i)) == i);
    CHECK_NEAR(litOf(rhythm, valueOfOption(rhythm, 1)).from, 1.0 / rhythm.options.size(), 1e-9);
    CHECK(dragged(gate, 70, 0) == 70 && dragged(gate, 70, 1000) == 100 && dragged(gate, 70, -1000) == 10 && dragged(gate, 10, 75) == 55);
}

void testPlaces()
{
    const auto over = [](const PxRect& a, const PxRect& b) { return a.l < b.r && a.r > b.l && a.t < b.b && a.b > b.t; };
    const int32_t w = 464, h = 90;
    const auto at = [&](const Spot& s) { return PxRect{ s.x, s.y, s.x + w, s.y + h }; };
    Surroundings s;
    s.shown  = { 0, 0, 1400, 700 };
    s.window = { -60, -80, 1420, 800 };
    s.box    = { 300, 300, 900, 500 };
    Spot p = spotFor(s, w, h, {}, false);
    CHECK(p.side == Side::Above && p.x == 300 && p.y == 300 - 90 - 7);
    CHECK(spotFor(s, w, h, { Side::Above, 310, 190 }, false).y == 190);         // it stays where it is

    s.ghost = { 300, 200, 900, 300 };                   // octaves above the box: it makes way
    p = spotFor(s, w, h, p, false);
    CHECK(p.side == Side::Above && !over(at(p), s.ghost) && !over(at(p), s.box));
    CHECK(spotFor(s, w, h, { Side::Right, 907, 300 }, false).x == 907);         // beside the box the ghost may grow
    s.notes = { { 310, 120, 400, 130 }, { 420, 120, 500, 130 }, { 420, 140, 500, 150 } };
    CHECK(spotFor(s, w, h, {}, false).side == Side::Below);
    CHECK(spotFor(s, w, h, p, false).side == Side::Above);
    CHECK(spotFor(s, w, h, p, true).side == Side::Below);                       // a box of another size
    s.notes.resize(1);
    CHECK(spotFor(s, w, h, p, true).side == Side::Above);                       // not worth a jump

    s.notes.clear();
    s.ghost = {};
    s.box   = { 300, 0, 900, 700 };                     // every pitch: beside it
    CHECK(spotFor(s, w, h, {}, false).side == Side::Right);
    s.box = { 100, -500, 1300, 5000 };                  // no place beside, above or below: the controller lane
    p = spotFor(s, w, h, {}, false);
    CHECK(p.x == 100 && p.y == 707);
    s.box = { 100, 50, 1300, 5000 };                    // only the ruler and the tools are free
    CHECK(at(spotFor(s, w, h, {}, false)).t >= 700);
    CHECK(at(spotFor(s, w, h, { Side::Above, 100, -60 }, false)).t >= 700);
    s.window.b = 730;                                   // a low lane: over the notes sooner than out of the window
    p = spotFor(s, w, h, {}, false);
    CHECK(at(p).b <= 730 && p.y > 600);
    s.window.b = 800;
    s.box      = { 300, 40, 900, 600 };                 // no room above and too little below: half over the lane, not over the tools
    s.shown.r  = 1000;
    CHECK(spotFor(s, w, h, {}, false).side == Side::Below);
    s.shown.r = 1400;
    s.window  = s.shown;                                // no place at all
    s.box     = { 0, 0, 1400, 700 };
    p = spotFor(s, w, h, {}, false);
    CHECK(at(p).l >= 0 && at(p).r <= 1400 && at(p).t >= 0 && at(p).b <= 700);

    s.window = { -60, -80, 1420, 800 };
    s.box    = { -900, 300, -300, 500 };                // scrolled away: it waits at the edge
    p = spotFor(s, w, h, { Side::Above, -900, 203 }, false);
    CHECK(at(p).l >= s.window.l && at(p).r <= s.window.r);
    s.box = { 1390, 300, 1900, 500 };
    p = spotFor(s, w, h, { Side::Above, 1390, 203 }, false);
    CHECK(p.side == Side::Above && at(p).r <= 1400);
}

void testHeard()
{
    Heard h;
    CHECK(h.next(Row::None, false, 1, 0) == Turn::Rest);
    CHECK(h.next(Row::None, true, 1, 0) == Turn::Write);
    h.wrote(1, 1000);
    CHECK(h.inPart() && h.upToDate(1) && !h.upToDate(2));
    CHECK(h.next(Row::Newest, true, 1, 5000) == Turn::Rest);
    CHECK(h.next(Row::Newest, true, 2, 1050) == Turn::Rest);        // too soon
    CHECK(h.next(Row::Newest, true, 3, 1100) == Turn::Rewrite);
    h.tookBack();
    CHECK(h.next(Row::None, true, 3, 1101) == Turn::Write);         // the first half was done, Cubase was busy for the second
    h.wrote(3, 1101);
    CHECK(h.next(Row::Newest, false, 3, 1102) == Turn::TakeBack);   // it stopped
    h.tookBack();
    CHECK(h.next(Row::None, false, 3, 1103) == Turn::Rest);
    h.wrote(3, 2000);
    CHECK(h.next(Row::Undone, true, 3, 2100) == Turn::Rest && !h.inPart());     // the user's Undo: silent ...
    CHECK(h.next(Row::None, true, 3, 9000) == Turn::Rest);
    CHECK(h.next(Row::None, true, 4, 9001) == Turn::Write);         // ... until he turns something,
    h.wrote(4, 9001);
    CHECK(h.next(Row::Undone, true, 4, 9200) == Turn::Rest);
    CHECK(h.next(Row::None, false, 4, 9201) == Turn::Rest);
    CHECK(h.next(Row::None, true, 4, 9202) == Turn::Write);         // ... or plays again
    h.wrote(4, 9202);
    CHECK(h.next(Row::Covered, true, 5, 9900) == Turn::Leave);
    Heard no;
    CHECK(no.next(Row::None, true, 1, 0) == Turn::Write);
    no.refused(1);
    CHECK(no.next(Row::None, true, 1, 500) == Turn::Rest && no.next(Row::None, true, 2, 501) == Turn::Write);
}

void testLoop()
{
    Orders o;
    Transport was;                                                  // it stands at 20, locators 0 to 4, no cycle
    was.position = 20.0;
    was.right    = 4.0;
    Loop l;
    o = l.begin(was, 8.0, 12.0, 0);
    CHECK(l.on() && o.locators && o.left == 8.0 && o.right == 12.0 && o.setCycle && o.cycle && o.locate && o.position == 8.0 && o.play && !o.stop);
    Transport now = was;
    CHECK(l.follow(now, 8.0, 12.0, 100, o) && !o.locators);         // Cubase begins a moment later
    now = { true, false, true, 9.0, 8.0, 12.0 };
    CHECK(l.follow(now, 8.0, 14.0, 200, o) && o.locators && o.right == 14.0);   // the box became longer
    now.right = 14.0001;
    CHECK(l.follow(now, 8.0, 14.0, 300, o) && !o.locators);
    Loop pressed = l, stopped = l, moved = l, off = l;
    o = pressed.end(now);
    CHECK(!pressed.on() && o.locators && o.left == 0.0 && o.right == 4.0 && o.setCycle && !o.cycle && o.stop && o.locate && o.position == 20.0 && !o.play);
    Transport n = now;
    n.playing = false;
    CHECK(!stopped.follow(n, 8.0, 14.0, 400, o));                   // his Stop
    o = stopped.end(n);
    CHECK(!o.stop && o.locate && o.locators && o.setCycle);
    n.position = 40.0;                                              // ... and a click in the ruler
    stopped = l;
    CHECK(!stopped.end(n).locate);
    n = now;
    n.left = 6.0;                                                   // his locators stay
    CHECK(moved.follow(n, 8.0, 16.0, 500, o) && !o.locators);
    o = moved.end(n);
    CHECK(!o.locators && o.setCycle && o.stop);
    n = now;
    n.cycle = false;                                                // his switch
    CHECK(!off.end(n).setCycle);
    Loop recorded = moved = l;                                      // it could only be put back later
    o = recorded.end(now, true);
    CHECK(o.locators && o.left == 0.0 && o.right == 4.0 && o.setCycle && !o.stop && !o.locate);
    n = now;
    n.right = 30.0;
    o = moved.end(n, true);
    CHECK(!moved.on() && !o.locators && !o.setCycle && !o.stop);
    CHECK(!l.end(now).play && !l.end(now).locators);                // once only

    Transport plays{ true, false, true, 10.0, 0.0, 4.0 };           // it plays in the box, with his cycle on
    Loop p;
    o = p.begin(plays, 8.0, 12.0, 0);
    CHECK(o.locators && !o.setCycle && !o.locate && !o.play);
    plays.left  = 8.0;
    plays.right = 12.0;
    o = p.end(plays);
    CHECK(o.locators && !o.setCycle && !o.stop && !o.locate);
    Loop far;                                                       // the cursor was out of sight: it stays in the box
    far.begin(was, 8.0, 12.0, 0, false);
    CHECK(!far.end({ true, false, true, 9.0, 8.0, 12.0 }).locate);
    Loop never;
    never.begin(was, 8.0, 12.0, 0);
    CHECK(!never.follow(was, 8.0, 12.0, 2000, o));
}

void testChainLayout()
{
    const auto apart = [](const Area& a, const Area& b) {
        return a.right() <= b.x || b.right() <= a.x || a.bottom() <= b.y || b.bottom() <= a.y;
    };
    const auto inside = [](const Area& a, float h) {
        return a.w > 0 && a.h > 0 && a.x >= 1 && a.y >= 1 && a.right() <= kPopupWidth - 1 && a.bottom() <= h - 1;
    };

    const Effect* chop = findEffect("chop");
    const Effect* arp  = findEffect("arp");
    const Effect* harm = findEffect("harmony");
    const Effect* vel  = findEffect("velocity");

    const std::vector<std::vector<CardSpec>> cases = {
        { { chop, false, false } },
        { { chop, false, true  } },
        { { harm, false, false } },
        { { chop, false, false }, { harm, false, false } },
        { { chop, false, true  }, { harm, false, false }, { vel, false, false } },
        { { chop, true,  false }, { arp,  true,  false }, { harm, false, false }, { vel, true, false } },
        { { chop, false, false }, { arp,  false, false }, { findEffect("run"), false, false }, { findEffect("roll"), false, false } },
    };

    for (const auto& specs : cases) {
        const ChainLayout l = chainLayoutOf(specs, true);
        CHECK(l.cards.size() == specs.size());
        CHECK(l.height > kTabsHeight + kFooterHeight);

        std::vector<Area> toolbar = {
            l.preset, l.presetCopy, l.presetPaste, l.count, l.original, l.preview, l.loop, l.capture, l.make, l.cancel
        };
        for (size_t i = 0; i < toolbar.size(); ++i) {
            CHECK(inside(toolbar[i], l.height));
            for (size_t j = i + 1; j < toolbar.size(); ++j) CHECK(apart(toolbar[i], toolbar[j]));
        }
        CHECK(l.original.right() == l.preview.x);
        CHECK(l.presetCopy.w == 22.0f && l.presetPaste.w == 22.0f);
        CHECK(l.presetCopy.x >= l.preset.right() && l.presetPaste.x >= l.presetCopy.right());

        for (size_t s = 0; s < specs.size(); ++s) {
            const CardLayout& cl = l.cards[s];
            CHECK(inside(cl.card, l.height));
            CHECK(inside(cl.header, l.height));
            CHECK(inside(cl.badge, l.height));
            CHECK(inside(cl.picker, l.height));
            CHECK(inside(cl.copy, l.height));
            CHECK(inside(cl.paste, l.height));
            CHECK(inside(cl.bypass, l.height));
            CHECK(inside(cl.collapse, l.height));
            CHECK(cl.copy.w == 22.0f && cl.paste.w == 22.0f);

            std::vector<Area> hdr = { cl.badge, cl.picker, cl.copy, cl.paste, cl.bypass, cl.collapse };
            if (cl.edit.w > 0) hdr.push_back(cl.edit);
            if (cl.up.w > 0) hdr.push_back(cl.up);
            if (cl.down.w > 0) hdr.push_back(cl.down);
            if (cl.remove.w > 0) hdr.push_back(cl.remove);
            for (size_t i = 0; i < hdr.size(); ++i) {
                CHECK(inside(hdr[i], l.height));
                for (size_t j = i + 1; j < hdr.size(); ++j) CHECK(apart(hdr[i], hdr[j]));
            }
            if (!specs[s].collapsed) {
                for (size_t i = 0; i < cl.cells.size(); ++i) {
                    CHECK(inside(cl.cells[i], l.height));
                    for (size_t j = i + 1; j < cl.cells.size(); ++j) CHECK(apart(cl.cells[i], cl.cells[j]));
                    CHECK(apart(cl.cells[i], cl.header));
                }
            }
            if (cl.editor.h > 0) {
                CHECK(inside(cl.editor, l.height));
                CHECK(apart(cl.editor, cl.header));
            }
            if (s > 0) CHECK(apart(l.cards[s - 1].card, cl.card));
            CHECK(apart(cl.card, l.footer));
        }

        std::vector<Area> footer = { l.feel, l.dice, l.add };
        for (const Area& fc : l.feelCells) footer.push_back(fc);
        for (size_t i = 0; i < footer.size(); ++i) {
            CHECK(inside(footer[i], l.height));
            for (size_t j = i + 1; j < footer.size(); ++j) CHECK(apart(footer[i], footer[j]));
        }
        CHECK(l.feelCells.size() == 3);
    }

    // Verify GridEditor copy/paste icons fit strictly inside 8..616 header bar without touching neighbors.
    const Area ed[] = {
        GridEditor::back, GridEditor::toggle, GridEditor::length, GridEditor::even,
        GridEditor::lane, GridEditor::previous, GridEditor::position, GridEditor::next,
        GridEditor::copy, GridEditor::paste, GridEditor::strip, GridEditor::scroll
    };
    CHECK(GridEditor::copy.w == 22.0f && GridEditor::paste.w == 22.0f);
    CHECK(GridEditor::paste.right() == 616.0f);
    for (size_t i = 0; i < std::size(ed); ++i) {
        CHECK(ed[i].w > 0 && ed[i].h > 0 && ed[i].x >= 1 && ed[i].y >= 1 &&
              ed[i].right() <= kPopupWidth - 1 && ed[i].bottom() <= kEditorHeight - 1);
        for (size_t j = i + 1; j < std::size(ed); ++j) CHECK(apart(ed[i], ed[j]));
    }
}

void testChainEngine()
{
    const Input in = overBox(0, 2 * kBar, 53, 67);

    // 1. 1-slot parity with fx::apply (Feel{} and active Feel)
    for (const char* id : { "chop", "arp", "harmony", "velocity" }) {
        ChainState cs;
        cs.slots.push_back(makeSlotState(id));
        const Result single = apply(effect(id), in, cs.slots[0].values, Feel{});
        const Result chained = applyChain(cs, in);
        CHECK(same(single, chained));
    }
    {
        ChainState cs;
        cs.slots.push_back(makeSlotState("chop"));
        cs.feel = { 15.0, 20.0, 25.0 };
        const Result single = apply(effect("chop"), in, cs.slots[0].values, cs.feel);
        const Result chained = applyChain(cs, in);
        // applyChain runs slot 1 with Feel{} (velocity rounded to int) then applies global Feel once at the end,
        // so pitch/timing/structure match identically and velocity may differ by at most 1 rounding step.
        CHECK(single.gone == chained.gone && single.pieces == chained.pieces && single.end == chained.end);
        CHECK(single.notes.size() == chained.notes.size());
        bool parityOk = true;
        for (size_t i = 0; i < single.notes.size() && i < chained.notes.size(); ++i) {
            const auto& a = single.notes[i];
            const auto& b = chained.notes[i];
            parityOk &= (a.pitch == b.pitch && std::fabs(a.startTicks - b.startTicks) < 1e-6 &&
                         std::fabs(a.lengthTicks - b.lengthTicks) < 1e-6 && std::abs(a.velocity - b.velocity) <= 1);
        }
        CHECK(parityOk);
    }

    // 2. Multi-slot chaining: Chop -> Harmony -> Velocity
    {
        ChainState chopOnly;
        chopOnly.slots.push_back(makeSlotState("chop"));
        const Result rChop = applyChain(chopOnly, in);

        ChainState chopHarm = chopOnly;
        chopHarm.slots.push_back(makeSlotState("harmony"));
        const Result rChopHarm = applyChain(chopHarm, in);
        CHECK(rChopHarm.notes.size() > rChop.notes.size());
        CHECK(rChopHarm.gone.size() == 8);
        CHECK(std::count(rChopHarm.gone.begin(), rChopHarm.gone.end(), 0u) == 0);

        ChainState full = chopHarm;
        full.slots.push_back(makeSlotState("velocity"));
        const Result rFull = applyChain(full, in);
        CHECK(rFull.notes.size() == rChopHarm.notes.size());
        bool velDiff = false;
        for (size_t i = 0; i < rFull.notes.size() && i < rChopHarm.notes.size(); ++i) {
            if (rFull.notes[i].velocity != rChopHarm.notes[i].velocity) velDiff = true;
        }
        CHECK(velDiff);
        CHECK(std::count(rFull.gone.begin(), rFull.gone.end(), 0u) == 0);
    }

    // 3. Chop -> Follow with external harmony (Chord Track immutability)
    {
        Input hIn = overBox(0, kBar, 70, 84, { { 0, 240, 74, 90, 1 }, { 480, 240, 74, 90, 2 }, { 960, 240, 74, 90, 3 }, { 1440, 240, 74, 90, 4 } });
        hIn.harmony = { { 0, 960, 60, 80, 901 }, { 960, 960, 65, 80, 902 } };
        const auto harmonyBefore = hIn.harmony;

        ChainState cs;
        SlotState chopSlot = makeSlotState("chop");
        chopSlot.values[0] = patternBits("1010101010101010");
        cs.slots.push_back(std::move(chopSlot));
        cs.slots.push_back(makeSlotState("follow"));
        const Result r = applyChain(cs, hIn);
        CHECK(!r.empty());
        CHECK(std::count(r.gone.begin(), r.gone.end(), 901u) == 0);
        CHECK(std::count(r.gone.begin(), r.gone.end(), 902u) == 0);
        CHECK(hIn.harmony.size() == harmonyBefore.size());
        CHECK(hIn.harmony[0].pitch == harmonyBefore[0].pitch && hIn.harmony[1].pitch == harmonyBefore[1].pitch);
        // Snapped to C (72) in first half and F (77) in second half.
        CHECK(std::any_of(r.notes.begin(), r.notes.end(), [](const RawNote& n) { return n.startTicks < 960 && n.pitch == 72; }));
        CHECK(std::any_of(r.notes.begin(), r.notes.end(), [](const RawNote& n) { return n.startTicks >= 960 && n.pitch == 77; }));
    }

    // 4. Bypass equivalence & all-bypassed empty result
    {
        ChainState two;
        two.slots.push_back(makeSlotState("chop"));
        two.slots.push_back(makeSlotState("velocity"));

        ChainState withBypassed;
        withBypassed.slots.push_back(makeSlotState("chop"));
        SlotState harmBypass = makeSlotState("harmony");
        harmBypass.bypassed = true;
        withBypassed.slots.push_back(std::move(harmBypass));
        withBypassed.slots.push_back(makeSlotState("velocity"));
        CHECK(same(applyChain(two, in), applyChain(withBypassed, in)));

        ChainState allOff;
        SlotState offSlot = makeSlotState("chop");
        offSlot.bypassed = true;
        allOff.slots.push_back(std::move(offSlot));
        CHECK(applyChain(allOff, in).empty());
    }

    // 5. Reorder sensitivity (Chop -> Velocity vs Velocity -> Chop)
    {
        ChainState cv;
        cv.slots.push_back(makeSlotState("chop"));
        cv.slots.push_back(makeSlotState("velocity"));
        cv.slots[1].values[0] = 0.0; // Rise

        ChainState vc;
        vc.slots.push_back(cv.slots[1]);
        vc.slots.push_back(cv.slots[0]);
        const Result rcv = applyChain(cv, in);
        const Result rvc = applyChain(vc, in);
        CHECK(!same(rcv, rvc));
    }

    // 6. Unselected same-part immutability
    {
        Input selIn = overBox(0, kBar, 53, 84, {
            { 0, 1920, 60, 96, 1 },
            { 0, 1920, 64, 96, 2 },
            { 0, 1920, 79, 80, 99 }, // unselected
        });
        selIn.box.onlySelected = true;
        selIn.box.selected = { 1, 2 };

        ChainState cs;
        cs.slots.push_back(makeSlotState("chop"));
        cs.slots.push_back(makeSlotState("velocity"));
        const Result r = applyChain(cs, selIn);
        CHECK(std::count(r.gone.begin(), r.gone.end(), 99u) == 0);
        CHECK(std::none_of(r.pieces.begin(), r.pieces.end(), [](const Piece& p) { return p.id == 99u; }));
        CHECK(std::count(r.gone.begin(), r.gone.end(), 1u) == 1);
        CHECK(std::count(r.gone.begin(), r.gone.end(), 2u) == 1);
    }

    // 7. 256-note limit + finalEnd propagation (both slot 1 limiting and slot 2 limiting earlier)
    {
        Input longIn = overBox(0, 64 * kBar, 53, 67, { { 0, 64 * kBar, 60, 96, 1 } });
        ChainState cs1;
        cs1.slots.push_back(makeSlotState("chop"));
        cs1.slots.push_back(makeSlotState("velocity"));
        const Result r1 = applyChain(cs1, longIn);
        CHECK(r1.notes.size() <= kMaxNewNotes && r1.end < longIn.box.end);
        CHECK(std::all_of(r1.notes.begin(), r1.notes.end(), [&](const RawNote& n) { return n.startTicks + n.lengthTicks <= r1.end + 1e-6; }));
        CHECK(std::any_of(r1.pieces.begin(), r1.pieces.end(), [&](const Piece& p) { return p.id == 1 && p.start >= r1.end - 1e-6; }));

        Input midIn = overBox(0, 4 * kBar, 53, 67, { { 0, 4 * kBar, 60, 96, 1 }, { 0, 4 * kBar, 64, 96, 2 } });
        ChainState cs2;
        cs2.slots.push_back(makeSlotState("chop"));
        SlotState rollSlot = makeSlotState("roll");
        rollSlot.values[0] = 9.0; // 1/64
        rollSlot.values[1] = 0.0; // Even
        cs2.slots.push_back(std::move(rollSlot));
        const Result r2 = applyChain(cs2, midIn);
        CHECK(!r2.empty() && r2.end < midIn.box.end);
        CHECK(std::all_of(r2.notes.begin(), r2.notes.end(), [&](const RawNote& n) { return n.startTicks + n.lengthTicks <= r2.end + 1e-6; }));
        CHECK(std::any_of(r2.pieces.begin(), r2.pieces.end(), [&](const Piece& p) { return p.id == 1 && p.start >= r2.end - 1e-6; }));
        CHECK(std::any_of(r2.pieces.begin(), r2.pieces.end(), [&](const Piece& p) { return p.id == 2 && p.start >= r2.end - 1e-6; }));
    }

    // 8. End-only single-pass Feel (deterministic, seed-sensitive, bounded to single-pass kHumanMs/kHumanVelocity)
    {
        ChainState base;
        base.slots.push_back(makeSlotState("chop"));
        base.slots.push_back(makeSlotState("velocity"));
        const Result still = applyChain(base, in);

        ChainState humanized = base;
        humanized.feel = { 100.0, 0.0, 100.0 };
        const Result h1 = applyChain(humanized, in);
        const Result h2 = applyChain(humanized, in);
        CHECK(same(h1, h2) && !same(still, h1));
        CHECK(h1.notes.size() == still.notes.size());
        const double maxTicks = kHumanMs * in.tempo * kPpq / 60000.0;
        for (size_t i = 0; i < still.notes.size() && i < h1.notes.size(); ++i) {
            CHECK(std::fabs(h1.notes[i].startTicks - still.notes[i].startTicks) <= maxTicks + 1e-6);
            CHECK(std::abs(h1.notes[i].velocity - still.notes[i].velocity) <= static_cast<int32_t>(kHumanVelocity) + 1);
        }
        Input otherSeed = in;
        otherSeed.seed = in.seed + 17;
        CHECK(!same(h1, applyChain(humanized, otherSeed)));
    }

    // 9. Empty-result pass-through (Follow without harmony & Recombine Lock clash)
    {
        ChainState cs;
        cs.slots.push_back(makeSlotState("chop"));
        const Result chopOnly = applyChain(cs, in);
        cs.slots.push_back(makeSlotState("follow")); // no in.harmony -> empty -> pass-through
        CHECK(same(chopOnly, applyChain(cs, in)));

        Input crossing = overBox(0, 960, 60, 84, { { 0, 480, 60, 80, 1 }, { 0, 480, 64, 90, 2 }, { 480, 480, 60, 96, 3 }, { 480, 480, 72, 92, 4 } });
        ChainState rec;
        SlotState recomb = makeSlotState("recombine");
        recomb.values[2] = 1.0; // offset 1 clashes with Lock
        rec.slots.push_back(std::move(recomb));
        CHECK(applyChain(rec, crossing).empty());
    }

    // 10. Real piece accounting across partial box (copy=false + copy=true, no id 0)
    {
        const Input sub = overBox(480, 960, 53, 67);
        ChainState cs;
        cs.slots.push_back(makeSlotState("chop"));
        cs.slots.push_back(makeSlotState("velocity"));
        const Result r = applyChain(cs, sub);
        CHECK(r.gone.empty() && r.pieces.size() == 8);
        for (const Piece& p : r.pieces) CHECK(p.id != 0);
        CHECK(!at(r.pieces, 0).copy && at(r.pieces, 1).copy);
        CHECK(std::all_of(r.notes.begin(), r.notes.end(), [](const RawNote& n) { return n.id == 0; }));
    }

    // 11. Per-slot isolated Sequence / Envelope (no cross-slot clobbering)
    {
        ChainState cs;
        SlotState c1 = makeSlotState("chop");
        c1.sequence = Sequence::make(false, 0);
        c1.sequence.length = 4;
        c1.sequence.hits[0].note = 1;
        c1.sequence.hits[1].note = 0;
        c1.sequence.hits[2].note = 0;
        c1.sequence.hits[3].note = 0;
        c1.sequence.enabled = true;

        SlotState c2 = makeSlotState("chop");
        c2.sequence = Sequence::make(false, 0);
        c2.sequence.length = 4;
        c2.sequence.hits[0].note = 1;
        c2.sequence.hits[1].note = 1;
        c2.sequence.hits[2].note = 1;
        c2.sequence.hits[3].note = 1;
        c2.sequence.enabled = true;

        SlotState v1 = makeSlotState("velocity");
        int p = v1.envelope.paint(0, -1, 0.0, 0.2);
        v1.envelope.paint(0, p, 1.0, 0.2);
        v1.values[2] = 100.0;

        SlotState v2 = makeSlotState("velocity");
        p = v2.envelope.paint(0, -1, 0.0, 0.9);
        v2.envelope.paint(0, p, 1.0, 0.9);
        v2.values[2] = 100.0;

        const Input pad = overBox(0, kBar, 50, 70, { { 0, kBar, 60, 100, 1 } });
        ChainState a; a.slots = { c1, v1 };
        ChainState b; b.slots = { c2, v2 };
        CHECK(applyChain(a, pad).notes.size() < applyChain(b, pad).notes.size());
        CHECK(applyChain(a, pad).notes[0].velocity < applyChain(b, pad).notes[0].velocity);

        ChainState twoVel; twoVel.slots = { c2, v1, v2 };
        CHECK(applyChain(twoVel, pad).notes[0].velocity > applyChain(a, pad).notes[0].velocity);
    }

    // 12. Hidden ornament & sparkle execute safely in chains (pre-box ornament survives)
    {
        const Input bar2 = overBox(kBar, 2 * kBar, 0, 127, { { kBar, kBar, 60, 100, 1 }, { kBar, kBar, 64, 100, 2 } });
        ChainState cs;
        cs.slots.push_back(makeSlotState("ornament"));
        cs.slots.push_back(makeSlotState("velocity"));
        const Result r = applyChain(cs, bar2);
        CHECK(!r.empty());
        CHECK(std::any_of(r.notes.begin(), r.notes.end(), [&](const RawNote& n) { return n.startTicks < kBar; }));

        ChainState sp;
        sp.slots.push_back(makeSlotState("sparkle"));
        sp.slots.push_back(makeSlotState("harmony"));
        CHECK(anyChance(sp));
        sp.slots[0].bypassed = true;
        CHECK(!anyChance(sp));

        ChainState noChance;
        noChance.slots.push_back(makeSlotState("chop"));
        CHECK(!anyChance(noChance));
    }
}

void testPresetsAndClipboard()
{
    // 1. Chain round-trip with UTF-8/Chinese name containing special delimiters, 1..4 slots, custom Sequence/Envelope, Feel
    ChainState chain;
    chain.presetName = "切和弦;v=1|a\\b\n测试";
    chain.feel = { 10.0, 25.0, 40.0 };

    SlotState chop = makeSlotState("chop");
    chop.values[1] = 85.0;
    chop.bypassed = false;
    chop.collapsed = true;
    chop.sequence = Sequence::make(false, 0);
    chop.sequence.enabled = true;
    chop.sequence.length = 24;
    chop.sequence.hits[17].note = 1;
    chop.sequence.hits[17].level = 132;
    chop.sequence.hits[17].gate = 55;
    chop.sequence.hits[17].accent = 1;

    SlotState vel = makeSlotState("velocity");
    vel.bypassed = true;
    int pt = vel.envelope.paint(0, -1, 0.0, 0.25);
    vel.envelope.paint(0, pt, 1.0, 0.95);

    SlotState arp = makeSlotState("arp");
    arp.sequence = Sequence::make(true, 0);
    arp.sequence.enabled = true;
    arp.sequence.length = 12;
    arp.sequence.hits[5].octave = 2;
    arp.sequence.hits[5].divisions = 3;

    chain.slots = { chop, vel, arp };
    const std::string chainText = serializeChain(chain);
    CHECK(chainText.starts_with("cuantify-chain:1\n"));

    ChainState parsedChain;
    CHECK(parseChain(chainText, parsedChain));
    CHECK(parsedChain.presetName == chain.presetName);
    CHECK(parsedChain.slots.size() == 3);
    CHECK(parsedChain.slots[0].collapsed && !parsedChain.slots[0].bypassed);
    CHECK(parsedChain.slots[1].bypassed);
    CHECK(parsedChain.slots[0].sequence == chop.sequence);
    CHECK(parsedChain.slots[1].envelope == vel.envelope);
    CHECK(parsedChain.slots[2].sequence == arp.sequence);
    CHECK(chainsEqual(chain, parsedChain));

    // chainsEqual ignores collapsed & presetName
    ChainState folded = parsedChain;
    folded.presetName = "Different";
    folded.slots[0].collapsed = false;
    CHECK(chainsEqual(chain, folded));
    folded.slots[0].bypassed = true;
    CHECK(!chainsEqual(chain, folded));

    // 2. Single-slot round-trip
    const std::string slotText = serializeSlot(chop);
    CHECK(slotText.starts_with("cuantify-slot:1\n"));
    SlotState parsedSlot;
    CHECK(parseSlot(slotText, parsedSlot));
    CHECK(parsedSlot.effectId == "chop" && parsedSlot.values[1] == 85.0 && parsedSlot.sequence == chop.sequence);

    const std::string velSlotText = serializeSlot(vel);
    CHECK(parseSlot(velSlotText, parsedSlot));
    CHECK(parsedSlot.effectId == "velocity" && parsedSlot.bypassed && parsedSlot.envelope == vel.envelope);

    // 3. Steps page copy/paste (all 6 lanes, page 0 -> page 1, clamped to target.length)
    Sequence src = Sequence::make(true, 0);
    src.length = 32;
    for (int i = 0; i < 16; ++i) {
        src.hits[i] = { i % 9, i % 2, 50 + i * 5, (i * 10) % 101, (i % 5) - 2, (i % 4) + 1 };
    }
    const std::string pageText = serializeStepsPage(src, 0);
    CHECK(pageText.starts_with("cuantify-steps:1\n"));
    StepsPage page;
    CHECK(parseStepsPage(pageText, page) && page.hits.size() == 16);

    Sequence dst = Sequence::make(true, 0);
    dst.length = 24; // only 8 steps fit at pageStart=16
    CHECK(applyStepsPage(dst, 16, page) == 8);
    for (int i = 0; i < 8; ++i) CHECK(dst.hits[16 + i] == src.hits[i]);
    CHECK(applyStepsPage(dst, 24, page) == 0);

    // 4. Invalid / wrong-prefix rejection & unknown-effect skipping
    CHECK(!parseChain("cuantify-chain:2\nfeel|timing=0\n", parsedChain));
    CHECK(!parseChain("garbage", parsedChain));
    CHECK(!parseChain("cuantify-chain:1\nfeel|timing=0\nslot|id=nonexistent|bp=0|cl=0|v=\n", parsedChain));
    CHECK(parseChain("cuantify-chain:1\nfeel|timing=0\nslot|id=nonexistent|bp=0|cl=0|v=\nslot|id=harmony|bp=0|cl=0|v=\n", parsedChain));
    CHECK(parsedChain.slots.size() == 1 && parsedChain.slots[0].effectId == "harmony");
    CHECK(!parseSlot("cuantify-slot:1\nslot|id=nonexistent|bp=0|cl=0|v=\n", parsedSlot));
    CHECK(!parseSlot(chainText, parsedSlot));
    CHECK(!parseStepsPage("cuantify-steps:1\ncount=2\n99,0,100,0,0,1\n0,0,100,0,0,1\n", page));
    CHECK(!parseStepsPage("cuantify-steps:1\ncount=17\n", page));

    // 5. Preset library round-trip & CRUD
    std::vector<ChainPreset> lib;
    CHECK(!upsertPreset(lib, "   ", chain));
    CHECK(upsertPreset(lib, "Groove A", chain));
    ChainState second;
    second.slots.push_back(makeSlotState("harmony"));
    CHECK(upsertPreset(lib, "中文;预设=1", second));
    CHECK(lib.size() == 2 && findPreset(lib, "Groove A") != nullptr);
    CHECK(!renamePreset(lib, "Groove A", "中文;预设=1")); // collision
    CHECK(!renamePreset(lib, "Groove A", "   "));
    CHECK(renamePreset(lib, "Groove A", "Groove B"));
    CHECK(findPreset(lib, "Groove A") == nullptr && findPreset(lib, "Groove B") != nullptr);
    CHECK(findPreset(lib, "Groove B")->chain.presetName == "Groove B");

    const std::string libText = serializePresets(lib);
    CHECK(libText.starts_with("cuantify-presets:1\n"));
    std::vector<ChainPreset> libBack;
    CHECK(parsePresets(libText, libBack) && libBack.size() == 2);
    CHECK(libBack[0].name == "Groove B" && chainsEqual(libBack[0].chain, chain));
    CHECK(libBack[1].name == "中文;预设=1" && chainsEqual(libBack[1].chain, second));
    CHECK(deletePreset(lib, "Groove B") && lib.size() == 1);
    CHECK(!deletePreset(lib, "Groove B"));

    // 6. Legacy migration
    Sequence legacyChop = Sequence::make(false, 0);
    legacyChop.enabled = true;
    legacyChop.length = 12;
    legacyChop.hits[3].level = 140;
    const ChainState migChop = migrateLegacy("effect=chop;chop.gate=45;human=35", legacyChop.text(), "", "", "", "");
    CHECK(migChop.slots.size() == 1 && migChop.slots[0].effectId == "chop");
    CHECK(migChop.slots[0].values[1] == 45.0 && migChop.slots[0].sequence == legacyChop);
    CHECK(migChop.feel.timing == 35.0 && migChop.feel.velocity == 35.0 && migChop.feel.length == 0.0);

    const ChainState migRoll = migrateLegacy("effect=roll;roll.rate=1/8;roll.shape=Ball", "", "", "", "", "");
    CHECK(migRoll.slots.size() == 1 && migRoll.slots[0].effectId == "roll");
    CHECK(migRoll.slots[0].values[0] == 1.0 && migRoll.slots[0].values[1] == 2.0); // legacy Ball doubles 1/8 -> 1/4 (index 1)
}

} // namespace

void testNoteEffects(int& passed, int& failed)
{
    testList();
    testValues();
    testMemory();
    testScene();
    testSteps();
    testChop();
    testArp();
    testRun();
    testRoll();
    testOrnament();
    testSparkle();
    testEdges();
    testOnePitch();
    testCount();
    testHuman();
    testRandom();
    testCompactEffects();
    testLayout();
    testChainLayout();
    testChainEngine();
    testPresetsAndClipboard();
    testPlaces();
    testHeard();
    testLoop();
    passed += g_passed;
    failed += g_failed;
}
