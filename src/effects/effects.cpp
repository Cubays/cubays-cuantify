#include "effects.h"

#include <algorithm>
#include <charconv>
#include <cmath>

// The effects in the order of the popup: one line for each.
#define CUANTIFY_EFFECTS(EFFECT) \
    EFFECT(kChop)                \
    EFFECT(kArp)                 \
    EFFECT(kRun)                 \
    EFFECT(kRoll)                \
    EFFECT(kFollow)              \
    EFFECT(kWarp)                \
    EFFECT(kSlice)               \
    EFFECT(kVelocity)            \
    EFFECT(kOrnament)            \
    EFFECT(kSparkle)             \
    EFFECT(kRecombine)             \
    EFFECT(kConnect)             \
    EFFECT(kShape)             \
    EFFECT(kHarmony)             \
    EFFECT(kRhythm)             \
    EFFECT(kSeed)             \
    EFFECT(kBass)

namespace cuantify::fx {

#define DECLARE_EFFECT(name) extern const Effect name;
#define LIST_EFFECT(name)    &name,
CUANTIFY_EFFECTS(DECLARE_EFFECT)

std::span<const Effect* const> effects()
{
    static const Effect* const list[] = { CUANTIFY_EFFECTS(LIST_EFFECT) };
    return list;
}

const Effect* findEffect(std::string_view id)
{
    for (const Effect* e : effects()) if (id == e->id) return e;
    return nullptr;
}

// ---------------------------------------------------------------------------
// Values
// ---------------------------------------------------------------------------

const Control kFeel[3] = {
    number("timing", "Timing", 0, 100, 5, 0, "%"),
    number("length", "Length var", 0, 100, 5, 0, "%"),
    number("dynamics", "Velocity var", 0, 100, 5, 0, "%"),
};
const Control kHuman = number("human", "Human", 0, 100, 5, 0, "%");

namespace {

std::string numberText(double v)
{
    char buf[32];
    const auto r = std::to_chars(buf, buf + sizeof(buf), v);
    return std::string(buf, r.ptr);
}

int32_t stepCount(const Control& c) { return static_cast<int32_t>(std::string_view(c.options[0]).size()); }

int32_t optionIndex(const Control& c, double value)
{
    for (size_t i = 0; i < c.options.size(); ++i) {
        if (c.kind == ControlKind::Pattern ? patternBits(c.options[i]) == value : static_cast<double>(i) == value) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

Values validValues(const Effect& e, const Values& values)
{
    Values out = initialValues(e);
    for (size_t i = 0; i < out.size() && i < values.size(); ++i) out[i] = validValue(e.controls[i], values[i]);
    return out;
}

} // namespace

Values initialValues(const Effect& e)
{
    Values out;
    for (const Control& c : e.controls) out.push_back(c.initial);
    return out;
}

double validValue(const Control& c, double value)
{
    if (!std::isfinite(value)) return c.initial;
    switch (c.kind) {
    case ControlKind::Number:
        return std::clamp(c.min + std::round((std::clamp(value, c.min, c.max) - c.min) / c.step) * c.step, c.min, c.max);
    case ControlKind::Choice:
        return optionIndex(c, value) >= 0 ? value : c.initial;
    case ControlKind::Pattern:
        return value >= 0.0 && value < std::ldexp(1.0, stepCount(c)) && value == std::floor(value) ? value : c.initial;
    }
    return c.initial;
}

double turned(const Control& c, double value, int32_t notches)
{
    value = validValue(c, value);
    if (!notches) return value;
    if (c.kind == ControlKind::Number) return validValue(c, value + notches * c.step);
    const int32_t last = static_cast<int32_t>(c.options.size()) - 1;
    int32_t at = optionIndex(c, value);
    if (at < 0) at = notches > 0 ? -1 : 0;              // a pattern of one's own: on to the first ready one
    at = std::clamp(at + std::clamp(notches, -last - 1, last + 1), 0, last);
    return c.kind == ControlKind::Pattern ? patternBits(c.options[at]) : static_cast<double>(at);
}

std::string stored(const Control& c, double value)
{
    value = validValue(c, value);
    if (c.kind == ControlKind::Number) return numberText(value);
    if (c.kind == ControlKind::Choice) return c.options[static_cast<size_t>(value)];
    std::string out;
    for (int32_t i = 0; i < stepCount(c); ++i) out += patternHit(value, i) ? '1' : '0';
    return out;
}

std::string reading(const Control& c, double value)
{
    if (c.kind != ControlKind::Number) return stored(c, value);
    value = validValue(c, value);
    if (c.read) return c.read(value);
    return *c.unit ? numberText(value) + " " + c.unit : numberText(value);
}

bool readStored(const Control& c, std::string_view text, double& value)
{
    if (c.kind == ControlKind::Number) {
        double v = 0.0;
        const auto r = std::from_chars(text.data(), text.data() + text.size(), v);
        if (r.ec != std::errc{} || r.ptr != text.data() + text.size() || !std::isfinite(v)) return false;
        value = validValue(c, v);
        return true;
    }
    if (c.kind == ControlKind::Choice) {
        for (size_t i = 0; i < c.options.size(); ++i) {
            if (text == c.options[i]) {
                value = static_cast<double>(i);
                return true;
            }
        }
        return false;
    }
    if (text.size() != static_cast<size_t>(stepCount(c)) || text.find_first_not_of("01") != text.npos) return false;
    value = patternBits(std::string(text).c_str());
    return true;
}

bool applies(const Effect& e, const Control& c, const Input& in)
{
    return !c.applies || c.applies(Scene(in, e.takes == Takes::Chords));
}

const Effect& EffectMemory::current() const
{
    const Effect* e = findEffect(current_);
    return e ? *e : *effects()[0];
}

Values& EffectMemory::values(const Effect& e)
{
    Values& v = values_[e.id];
    if (v.size() != e.controls.size()) v = initialValues(e);
    return v;
}

std::string EffectMemory::text()
{
    std::string out = std::string("effect=") + current().id;
    for (size_t i = 0; i < 3; ++i) out += std::string(";") + kFeel[i].id + "=" + stored(kFeel[i], feel_.at(i));
    for (const Effect* e : effects()) {
        const Values& v = values(*e);
        for (size_t i = 0; i < v.size(); ++i) {
            out += std::string(";") + e->id + "." + e->controls[i].id + "=" + stored(e->controls[i], v[i]);
        }
    }
    return out;
}

void EffectMemory::read(std::string_view text)
{
    // Pre.1 coupled dynamics to speed. It also doubled the displayed rate for Ball.
    std::string_view oldShape;
    if (text.find("roll.motion=") == text.npos) {
        if (const auto start = text.find("roll.shape="); start != text.npos) {
            const auto rest = text.substr(start + 11);
            oldShape = rest.substr(0, rest.find(';'));
        }
    }
    while (!text.empty()) {
        const size_t stop = text.find(';');
        const std::string_view item = text.substr(0, stop);
        text = stop == text.npos ? std::string_view{} : text.substr(stop + 1);
        const size_t is = item.find('=');
        if (is == item.npos) continue;
        const std::string_view key = item.substr(0, is), value = item.substr(is + 1);
        if (key == "effect") {
            if (const Effect* e = findEffect(value)) choose(*e);
        } else if (key == "roll.shape" && !oldShape.empty()) {
            if (value == "Louder" || value == "Softer") {
                read(value == "Louder" ? "roll.motion=Even;roll.level=Louder" : "roll.motion=Even;roll.level=Softer");
            } else if (value == "Faster" || value == "Slower") {
                read(value == "Faster" ? "roll.motion=Ramp;roll.end=1/64" : "roll.motion=Ramp;roll.end=1/4");
            } else if (value == "Even" || value == "Ball") {
                read(value == "Ball" ? "roll.motion=Ball" : "roll.motion=Even");
            }
        } else if (key == "roll.rate" && oldShape == "Ball") {
            constexpr const char* doubled[] = { "1/2", "1/4", "1/4T", "1/8", "1/8T", "1/16", "1/16T", "1/32" };
            for (size_t i = 0; i < std::size(kRateNames); ++i)
                if (value == kRateNames[i]) read(std::string("roll.rate=") + doubled[i]);
        } else if (key == kHuman.id) {
            double both;
            if (readStored(kHuman, value, both)) feel_ = { both, 0, both };
        } else if (key.find('.') == key.npos) {
            for (size_t i = 0; i < 3; ++i) if (key == kFeel[i].id) readStored(kFeel[i], value, feel_.at(i));
        } else if (const size_t dot = key.find('.'); dot != key.npos) {
            const Effect* e = findEffect(key.substr(0, dot));
            for (size_t i = 0; e && i < e->controls.size(); ++i) {
                if (key.substr(dot + 1) == e->controls[i].id) readStored(e->controls[i], value, values(*e)[i]);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// What is done around every effect
// ---------------------------------------------------------------------------

namespace {

constexpr double kTiny = 1e-6;

using Note = PostNote;

struct Old {                                            // an old note while the new ones are fitted in
    const RawNote* note     = nullptr;
    double         start    = 0.0;
    double         end      = 0.0;                      // of what stands
    bool           own      = false;                    // the effect works on it
    bool           replaced = false;

    double noteEnd() const { return note->startTicks + note->lengthTicks; }
};

bool byStart(const Note& a, const Note& b) { return a.start != b.start ? a.start < b.start : a.pitch < b.pitch; }

std::vector<Old> oldNotes(const Input& in, const Scene& s, Takes takes)
{
    std::vector<Old> out;
    // A new voice must fit around every source note, even selected ones.
    const bool replaces = takes == Takes::Notes || takes == Takes::Chords;
    std::vector<uint64_t> own;
    if (takes != Takes::Layer) own = s.taken();
    std::sort(own.begin(), own.end());
    for (const RawNote& n : in.notes) {
        if (!std::isfinite(n.startTicks) || !std::isfinite(n.lengthTicks) || n.lengthTicks <= 0.0) continue;
        Old o{ &n, n.startTicks, n.startTicks + n.lengthTicks };
        o.own      = std::binary_search(own.begin(), own.end(), n.id);
        o.replaced = o.own && replaces;
        if (o.replaced) o.end = (std::max)(o.start, (std::min)(o.end, s.start()));  // only what stands before the box
        out.push_back(o);
    }
    return out;
}

// The notes of the effect inside the edges and rows of the box.
std::vector<Note> insideBox(const std::vector<NewNote>& written, const Scene& s, const std::vector<Old>& old)
{
    const auto beginsAt = [&](double time) {
        if (!(time >= s.start() && time < s.end())) return false;
        for (const Old& o : old) if (o.own && std::fabs(o.note->startTicks - time) < 1.0) return true;
        for (const NewNote& n : written) if (std::fabs(n.start - time) < 1.0) return true;
        return false;
    };
    std::vector<Note> out;
    for (const NewNote& n : written) {
        if (!std::isfinite(n.start) || !std::isfinite(n.length) || !std::isfinite(n.velocity)) continue;
        if (n.pitch < s.lowest() || n.pitch > s.highest()) continue;
        Note x{ std::fabs(n.start - s.start()) <= kTiny ? s.start() : n.start, n.start + n.length, n.pitch, n.velocity, s.end() };
        if (x.start < s.start()) {
            if (n.start < s.first() || !beginsAt(n.leadsTo)) continue;
            x.before = true;
            x.latest = n.leadsTo;
        }
        if (x.start > x.latest - kShortestNote) continue;
        x.end = std::clamp(x.end, x.start + kShortestNote, x.latest);
        out.push_back(x);
    }
    std::stable_sort(out.begin(), out.end(), byStart);
    return out;
}

// Those that start together on one pitch are one.
void joinTogether(std::vector<Note>& notes)
{
    size_t last[kMaxPitch + 1];
    std::fill(std::begin(last), std::end(last), SIZE_MAX);
    size_t kept = 0;
    for (size_t i = 0; i < notes.size(); ++i) {
        const Note n = notes[i];
        const size_t at = last[n.pitch];
        if (at != SIZE_MAX && n.start - notes[at].start < kShortestNote - kTiny) {
            notes[at].end      = (std::max)(notes[at].end, (std::min)(n.end, notes[at].latest));
            notes[at].velocity = (std::max)(notes[at].velocity, n.velocity);
            continue;
        }
        last[n.pitch] = kept;
        notes[kept++] = n;
    }
    notes.resize(kept);
}

// At most kMaxNewNotes, never half a chord. Returns where it stops.
double limitCount(std::vector<Note>& notes, double end)
{
    if (notes.size() <= kMaxNewNotes) return end;
    size_t n = kMaxNewNotes;
    while (n > 1 && notes[kMaxNewNotes].start - notes[n - 1].start < kSliver) --n;
    end = notes[n].start;
    notes.resize(n);
    std::erase_if(notes, [&](const Note& x) { return x.before && x.latest > end - kTiny; });
    for (Note& x : notes) {
        x.latest = (std::min)(x.latest, end);
        x.end    = (std::min)(x.end, end);
    }
    return end;
}

void humanize(std::vector<Note>& notes, const Scene& s, const Input& in, Feel feel)
{
    humanizeNotes(notes, s.start(), in, feel);
}

// A new note against the old ones on its pitch. False = there is no place for it.
bool fitAmongOld(Note& n, std::vector<Old>& old)
{
    for (size_t i = 0; i < old.size(); ++i) {
        const Old& o = old[i];
        if (o.note->pitch != n.pitch || o.end <= n.start || o.end <= o.start) continue;     // the last: replaced as a whole
        if (std::fabs(o.start - n.start) < kSliver - kTiny) return false;           // together: the old one stays
        if (o.start > n.start) {
            n.end = (std::min)(n.end, o.start);
        } else if (!o.own || o.replaced || n.before) {
            if (o.end - n.start >= kSliver) return false;                           // it sounds already
            n.start = o.end;                                                        // ... or is just ending: after it, and
            i = SIZE_MAX;                                                           // the others are looked at again
        }
    }
    if (n.end - n.start < kShortestNote - kTiny) return false;
    for (Old& o : old) if (o.note->pitch == n.pitch && o.start < n.start) o.end = (std::min)(o.end, n.start);
    return true;
}

} // namespace

void humanizeNotes(std::vector<PostNote>& notes, double boxStart, const Input& in, Feel feel)
{
    if (!feel.active()) return;
    const double most = kHumanMs * feel.timing / 100.0 * (in.tempo > 0.0 ? in.tempo : 120.0) * kPpq / 60000.0;
    std::vector<double> moved;
    for (size_t i = 0; i < notes.size(); ++i) {
        const PostNote& n = notes[i];
        double gap = kLeadsNowhere;                     // to the nearest note that starts before or after it
        for (size_t j = i; j-- > 0;) if (notes[j].start < n.start - kTiny) { gap = n.start - notes[j].start; break; }
        for (size_t j = i + 1; j < notes.size(); ++j) {
            if (notes[j].start > n.start + kTiny) { gap = (std::min)(gap, notes[j].start - n.start); break; }
        }
        const double room = (std::min)({ most, gap / 3.0, (std::max)(0.0, (gap - kShortestNote) / 2.0) });
        const uint64_t place = static_cast<uint64_t>(std::llround(n.start)) * 128 + n.pitch;  // the same note, the same throw
        const double first = n.before ? 0.0 : boxStart, last = n.latest - kShortestNote;
        moved.push_back(std::clamp(n.start + (2.0 * throwDice(in.seed, place, 1000) - 1.0) * room, first, (std::max)(first, last)));
    }
    for (size_t i = 0; i < notes.size(); ++i) {
        PostNote& n = notes[i];
        const uint64_t place = static_cast<uint64_t>(std::llround(n.start)) * 128 + n.pitch;
        n.velocity += (2.0 * throwDice(in.seed, place, 1001) - 1.0) * kHumanVelocity * feel.velocity / 100.0;
        n.end += (n.end - n.start) * (throwDice(in.seed, place, 1002) - 0.5) * feel.length / 100.0;
        n.end   = std::clamp(n.end + moved[i] - n.start, moved[i] + kShortestNote, n.latest);
        n.start = moved[i];
    }
    std::stable_sort(notes.begin(), notes.end(), byStart);
}

void mergeAndTrimPitch(std::vector<PostNote>& notes)
{
    std::stable_sort(notes.begin(), notes.end(), byStart);
    joinTogether(notes);
    size_t last[kMaxPitch + 1];
    std::fill(std::begin(last), std::end(last), SIZE_MAX);
    for (size_t i = 0; i < notes.size(); ++i) {
        size_t& before = last[notes[i].pitch];
        if (before != SIZE_MAX) notes[before].end = (std::min)(notes[before].end, notes[i].start);
        before = i;
    }
}

bool Result::operator==(const Result& o) const
{
    return gone == o.gone && pieces == o.pieces && end == o.end &&
           std::equal(notes.begin(), notes.end(), o.notes.begin(), o.notes.end(), [](const RawNote& a, const RawNote& b) {
               return a.startTicks == b.startTicks && a.lengthTicks == b.lengthTicks && a.pitch == b.pitch && a.velocity == b.velocity;
           });
}

Result apply(const Effect& e, const Input& in, const Values& values, double human)
{
    return apply(e, in, values, Feel{human, 0, human});
}

Result apply(const Effect& e, const Input& in, const Values& values, Feel feel)
{
    Result r;
    const Scene s(in, e.takes == Takes::Chords);
    r.end = s.end();
    if (s.end() <= s.start()) return r;

    NewNotes written;
    e.run(s, validValues(e, values), written);
    std::vector<Old> old = oldNotes(in, s, e.takes);
    std::vector<Note> notes = insideBox(written.all(), s, old);
    joinTogether(notes);
    // Decided before Human moves anything: a note that starts with an old one is not needed.
    std::erase_if(notes, [&](const Note& n) {
        return std::any_of(old.begin(), old.end(), [&](const Old& o) {
            return o.note->pitch == n.pitch && o.end > n.start && o.end > o.start && std::fabs(o.start - n.start) < kSliver - kTiny;
        });
    });
    const double end = limitCount(notes, s.end());
    for (size_t i = 0; i < 3; ++i) feel.at(i) = validValue(kFeel[i], feel.at(i));
    humanize(notes, s, in, feel);

    std::vector<Note> fitted;
    for (Note& n : notes) if (fitAmongOld(n, old)) fitted.push_back(n);
    mergeAndTrimPitch(fitted);
    if (fitted.empty()) return r;

    r.end = end;
    for (const Note& n : fitted) {
        r.notes.push_back({ n.start, n.end - n.start, n.pitch, clampVelocity(static_cast<int32_t>(std::lround(n.velocity))), 0 });
    }
    for (const Old& o : old) {
        const RawNote& n = *o.note;
        if (!o.own || n.startTicks >= end || (!o.replaced && o.end >= o.noteEnd())) continue;
        bool copy = false;
        if (o.end - n.startTicks >= kSliver) {
            r.pieces.push_back({ n.id, n.startTicks, o.end - n.startTicks, false });
            copy = true;
        }
        if (o.noteEnd() - end >= kSliver) {
            r.pieces.push_back({ n.id, end, o.noteEnd() - end, copy });
            copy = true;
        }
        if (!copy) r.gone.push_back(n.id);
    }
    return r;
}

} // namespace cuantify::fx
