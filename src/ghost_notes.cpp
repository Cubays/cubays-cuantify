#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "ghost_notes.h"

#include <cmath>
#include <cstring>
#include "cubase/events.h"

namespace cuantify::ghost {

namespace cb = cuantify::cubase;
namespace ev = cuantify::cubase::ev;
namespace me = cuantify::cubase::me;
namespace pa = cuantify::cubase::paint;

namespace {

const CuHost* g_host = nullptr;

// The names of the ghost notes: white with a soft dark edge. Cubase picks black or white by the opaque note colour; the ghost's
// body is mostly the editor background (58 %), so on Cubase's dark rows even a pale note colour stays too dark for black text.
// The edge keeps the white readable where the user made the background light.
constexpr uint16_t kNameInk16[4]  = { kOpaque16, kOpaque16, kOpaque16, kOpaque16 };
constexpr uint16_t kNameEdge16[4] = { 0, 0, 0, 0x6000 };
constexpr uint16_t kBlack16[4]    = { 0, 0, 0, kOpaque16 };
// The edge is four of the five text draws of a name: larger groups go without it, or one repaint takes longer than a frame.
constexpr size_t   kNameEdgeMaxNotes = 32;

} // namespace

bool g_namesOff = false;

void setHost(const CuHost* host) { g_host = host; }

void namesBreak(const char* what)
{
    if (g_namesOff) return;
    g_namesOff = true;
    if (cb::lastFault()) {
        g_host->log(g_host, CU_LOG_ERROR, "ghost note names off for this session: exception 0x%08lX in %s",
                    static_cast<unsigned long>(cb::lastFault()), what);
    } else {
        g_host->log(g_host, CU_LOG_WARN, "ghost note names off for this session: %s unavailable", what);
    }
}

Place placeIn(cb::Viewer* viewer, cb::EditCtx* ctx)
{
    return { viewer, ctx, me::transposeDisplayActive(viewer), me::keyboardFolded(viewer), keyRowHeight(me::verticalZoom(viewer)) };
}

Made make(const Place& p, double partStart, double partLength, int32_t pitch, int32_t velocity, me::GhostNote& out)
{
    out.projStart = ev::partToProject(p.ctx, partStart);
    out.projEnd   = ev::partToProject(p.ctx, partStart + partLength);
    if (!std::isfinite(out.projStart) || !std::isfinite(out.projEnd)) return Made::NotShown;

    out.displayPitch = pitch + (p.transposed ? me::transposeOffset(p.viewer, p.ctx, out.projStart) : 0);
    if (out.displayPitch < kMinPitch || out.displayPitch > kMaxPitch) return Made::NotShown;
    if (p.folded) {
        // A pitch the folded keyboard hides is drawn in the bottom row by Cubase: not shown.
        const int32_t bottom = me::pitchBottomY(p.viewer, out.displayPitch);
        if (me::yToPitch(p.viewer, bottom - p.rowHeight / 2) != out.displayPitch) return Made::NotShown;
    }

    me::NoteProbe probe;
    probe.viewer   = p.viewer;
    probe.ctx      = p.ctx;
    probe.pitch    = pitch;
    probe.velocity = velocity;
    probe.start    = partStart;
    probe.length   = partLength;
    if (!me::noteColor(probe)) return Made::NoColour;
    std::memcpy(out.body, probe.color, sizeof out.body);
    out.name.clear();
    if (!g_namesOff) {
        char16_t name[me::kNoteNameChars];
        if (me::noteName(probe, name)) out.name = name;
        else                           namesBreak("the note label");
    }
    return Made::Yes;
}

void paint(const pa::Pass& pass, cb::Viewer* viewer, const std::vector<me::GhostNote>& notes, const std::vector<PxRect>& rects,
           const PxRect& dirty, const Look& look)
{
    const bool solid = look.bodyAlpha == kOpaque16;
    const uint16_t* edge = !solid && notes.size() <= kNameEdgeMaxNotes ? kNameEdge16 : nullptr;
    pa::NoteFont font;
    if (!g_namesOff && me::notesAreNamed(viewer) && !pa::openNoteFont(font)) namesBreak("the note name font");

    for (size_t i = 0; i < rects.size() && i < notes.size(); ++i) {
        if (!rectsIntersect(rects[i], dirty, kDirtyPad)) continue;
        const int32_t rect[4] = { rects[i].l, rects[i].t, rects[i].r, rects[i].b };
        const me::GhostNote& n = notes[i];

        const uint16_t fill[4] = { n.body[0], n.body[1], n.body[2], look.bodyAlpha };
        pa::fillRect(pass, rect, fill);

        // The name between fill and border, as Cubase paints it, at the size it needs on a real note.
        if (!g_namesOff && !n.name.empty() && noteNameShown(rects[i], font.size)) {
            const uint16_t* ink = solid && blackTextOn(n.body) ? kBlack16 : kNameInk16;
            if (!pa::drawNoteText(pass, font, n.name.c_str(), rects[i], ink, edge)) namesBreak("the note name painting");
        }

        // Border exactly as Cubase's own rectangular note border: clip to the note, widen the frame by 5 px each side
        // when the note is under 3 px wide, 1 px pen, frame, restore clip.
        const PxRect fr = ghostBorderFrame(rects[i]);
        const int32_t frame[4] = { fr.l, fr.t, fr.r, fr.b };
        const uint16_t border[4] = { 0, 0, 0, look.borderAlpha }; // unselected active note border: palette colour 0 = black
        pa::frameRectClipped(pass, rect, frame, border, kBorderWidthPx);
    }
    if (!pa::closeNoteFont(font)) namesBreak("the note name font");
}

} // namespace cuantify::ghost
