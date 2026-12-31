#include "effects_notes.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace cuantify::fxnotes {

namespace {

constexpr double kAround = 2.0 * kTicksPerBar;          // what is this near to a box can matter for it
constexpr int    kMostParts = 64;
constexpr int    kMostBars  = 512;
constexpr int    kMostChords = 512;
constexpr int32_t kChordRow = 48;                       // the octave the Chord Track is laid in

std::vector<CuArrNote> notesOf(const Services& s, CuArrPartId part)
{
    const int count = s.arrange->noteList(part, nullptr, 0);
    if (count <= 0) return {};
    std::vector<CuArrNote> notes(static_cast<size_t>(count));
    const int got = s.arrange->noteList(part, notes.data(), count);
    notes.resize(static_cast<size_t>(std::clamp(got, 0, count)));
    std::erase_if(notes, [](const CuArrNote& n) { return (n.flags & CU_ARR_NOTE_MUTED) != 0; });
    return notes;
}

RawNote rawOf(const CuArrNote& n) { return { n.startPpq * kPpq, n.lengthPpq * kPpq, n.pitch, n.velocity, n.id }; }

bool near(const RawNote& n, const fx::Box& box)
{
    return n.startTicks < box.end + kAround && n.startTicks + n.lengthTicks > box.start - kAround;
}

void addChordTrack(const Services& s, const fx::Box& box, std::vector<RawNote>& harmony)
{
    if (!CU_SVC_HAS_FN(CuGlobalApi, s.global, chordList)) return;
    std::vector<CuGlbChord> chords(kMostChords);
    chords[0].structSize = sizeof(CuGlbChord);
    const int count = std::min(s.global->chordList(0.0, box.end / kPpq, chords.data(), kMostChords), kMostChords);
    for (int i = 0; i < count; ++i) {
        const CuGlbChord& c = chords[static_cast<size_t>(i)];
        const double start = c.ppq * kPpq, end = i + 1 < count ? chords[static_cast<size_t>(i) + 1].ppq * kPpq : box.end;
        if (c.notes == 0 || end <= box.start || end <= start) continue;
        harmony.push_back({ start, end - start, kChordRow + c.root, 100, 0 });
        for (int32_t k = 0; k < kOctave - 1; ++k) if (c.notes >> k & 1u) harmony.push_back({ start, end - start, kChordRow + c.root + k + 1, 100, 0 });
    }
}

Wrote reasonOf(int status)
{
    switch (status) {
    case CU_ARR_OK:        return Wrote::Done;
    case CU_ARR_BUSY:      return Wrote::Busy;
    case CU_ARR_RECORDING: return Wrote::Recording;
    case CU_ARR_LOCKED:    return Wrote::Locked;
    }
    return Wrote::Refused;
}

} // namespace

bool find(const CuHost* host, Services& out, const char*& missing)
{
    out = { cuGetArrangeApi(host), cuGetViewApi(host), cuGetPopupApi(host), cuGetGlobalApi(host) };
    missing = !CU_SVC_HAS_FN(CuArrangeApi, out.arrange, rowState) ? CU_SVC_ARRANGE_NAME
            : !CU_SVC_HAS_FN(CuViewApi, out.view, editorParts)    ? CU_SVC_VIEW_NAME
            : !CU_SVC_HAS_FN(CuPopupApi, out.popup, space)        ? CU_SVC_POPUP_NAME
                                                                  : nullptr;
    return missing == nullptr;
}

CuArrPartId activePart(const Services& s, CuView editor)
{
    CuArrPartId part = 0;
    return s.view->editorParts(editor, &part, 1) > 0 ? part : 0;
}

bool read(const Services& s, CuView editor, PartNotes& out)
{
    out = {};
    CuArrProject project{ sizeof project };
    if (s.arrange->projectInfo(&project) != CU_ARR_OK) return false;
    CuArrPartId parts[kMostParts] = {};
    const int count = std::min(s.view->editorParts(editor, parts, kMostParts), kMostParts);
    if (count <= 0) return false;
    out.project = project.projectId;
    out.part    = parts[0];
    CuArrPart info{ sizeof info };
    if (s.arrange->partInfo(out.part, &info) != CU_ARR_OK) return false;
    out.locked  = (info.flags & CU_ARR_PART_LOCKED) != 0;
    out.start   = info.startPpq * kPpq;
    out.end     = info.endPpq * kPpq;
    for (const CuArrNote& n : notesOf(s, out.part)) {
        out.notes.push_back(rawOf(n));
        out.channels.emplace(n.id, n.channel);
        if (n.flags & CU_ARR_NOTE_SELECTED) out.selected.push_back(n.id);
    }
    for (int i = 1; i < count; ++i) for (const CuArrNote& n : notesOf(s, parts[i])) out.others.push_back(rawOf(n));
    return true;
}

bool same(const PartNotes& a, const PartNotes& b)
{
    const auto equal = [](const std::vector<RawNote>& x, const std::vector<RawNote>& y) {
        return std::equal(x.begin(), x.end(), y.begin(), y.end(), [](const RawNote& m, const RawNote& n) {
            return m.id == n.id && m.startTicks == n.startTicks && m.lengthTicks == n.lengthTicks && m.pitch == n.pitch && m.velocity == n.velocity;
        });
    };
    return a.project == b.project && a.part == b.part && equal(a.notes, b.notes) && equal(a.others, b.others) && a.channels == b.channels;
}

void fill(const Services& s, const PartNotes& p, fx::Input& input)
{
    input.notes.clear();
    input.harmony.clear();
    input.metres.clear();
    for (const RawNote& n : p.notes) if (near(n, input.box)) input.notes.push_back(n);
    for (const RawNote& n : p.others) if (near(n, input.box)) input.harmony.push_back(n);
    addChordTrack(s, input.box, input.harmony);

    CuArrPosition at{ sizeof at };
    double ppq = std::max(0.0, input.box.start / kPpq);
    for (int i = 0; i < kMostBars && s.arrange->posAtPpq(ppq, &at) == CU_ARR_OK && at.barLengthPpq > 0.0; ++i) {
        if (i == 0) input.tempo = at.bpm;
        if (input.metres.empty() || input.metres.back().count != at.sigNumerator || input.metres.back().unit != at.sigDenominator) {
            input.metres.push_back({ at.barPpq * kPpq, at.sigNumerator, at.sigDenominator });
        }
        ppq = at.barPpq + at.barLengthPpq + 1e-6;       // surely in the next one
        if (ppq * kPpq >= input.box.end) break;
    }
}

Wrote write(const CuHost* host, const Services& s, const PartNotes& p, const fx::Result& result, const char* title, uint64_t& row)
{
    row = 0;
    const CuArrangeApi& a = *s.arrange;
    std::vector<CuArrNote> added, changed;
    const auto channelOf = [&](uint64_t id) {
        const auto it = p.channels.find(id);
        return it == p.channels.end() ? uint8_t{ 0 } : it->second;
    };
    for (const fx::Piece& x : result.pieces) {
        const auto old = std::find_if(p.notes.begin(), p.notes.end(), [&](const RawNote& n) { return n.id == x.id; });
        if (old == p.notes.end()) continue;
        CuArrNote n{};
        n.id        = x.copy ? 0 : x.id;
        n.startPpq  = x.start / kPpq;
        n.lengthPpq = x.length / kPpq;
        n.pitch     = static_cast<uint8_t>(old->pitch);
        n.velocity  = static_cast<uint8_t>(old->velocity);
        n.channel   = channelOf(x.id);
        (x.copy ? added : changed).push_back(n);
    }
    // The new ones play on the channel of what they replace, else on that of the part's first note.
    const uint64_t like = !result.gone.empty() ? result.gone[0] : !result.pieces.empty() ? result.pieces[0].id : p.notes.empty() ? 0 : p.notes[0].id;
    for (const RawNote& x : result.notes) {
        CuArrNote n{};
        n.startPpq  = x.startTicks / kPpq;
        n.lengthPpq = x.lengthTicks / kPpq;
        n.pitch     = static_cast<uint8_t>(x.pitch);
        n.velocity  = static_cast<uint8_t>(x.velocity);
        n.channel   = channelOf(like);
        added.push_back(n);
    }

    if (const int ready = a.canEdit(host, p.project); ready != CU_ARR_OK) return reasonOf(ready);
    if (const int begun = a.begin(host, p.project); begun != CU_ARR_OK) return reasonOf(begun);
    if (!result.gone.empty()) a.notesDelete(host, p.part, result.gone.data(), static_cast<int>(result.gone.size()));
    if (!changed.empty()) a.notesChange(host, p.part, changed.data(), static_cast<int>(changed.size()), CU_ARR_NOTE_START | CU_ARR_NOTE_LENGTH);
    if (!added.empty()) a.notesAdd(host, p.part, added.data(), static_cast<int>(added.size()), nullptr);
    return reasonOf(a.commit(host, title, &row));       // with the first refusal of the calls above, taken back already
}

std::string refusal(const CuHost* host, const Services& s)
{
    CuArrError e{ sizeof e };
    return s.arrange->lastError(host, &e) == CU_ARR_OK ? "status " + std::to_string(e.status) + ", " + e.textUtf8 : "unknown";
}

} // namespace cuantify::fxnotes
