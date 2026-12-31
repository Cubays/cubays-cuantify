// What the two units of category range_tool share (never included outside them): range_tool.cpp owns the state and the hooks of
// the range itself, range_midi.cpp the hooks of the MIDI functions.
#pragma once

#include <windows.h>
#include "../cuantify_range.h"
#include "internal.h"

namespace cuantify::cubase::rt::state {

// The range of one Key Editor view. `range` is the view's PRangeSelection, null once Cubase destroyed it; `rows` stay, since the
// same range is back with the tool.
struct ViewRange {
    void*     viewer    = nullptr;
    void*     range     = nullptr;
    RangeRows rows;
    int32_t   lastX     = -100000;
    int32_t   lastY     = -100000;
    bool      pressing  = false;   // inside the press hook
    bool      ours      = false;   // the drag is Shift's
    bool      grows     = false;   // ... pressed inside the range: Cubase holds start and end, we move them outwards with the pointer
    bool      stretches = false;   // ... pressed outside it: Cubase moves the start or the end with the pointer
    bool      spanRead  = false;   // `before` and `now` are filled
    SpanColumns columns;           // the range on screen when the drag began
    RangeSpan before, now;         // the span when the drag began and the one set last, in the time of the view
    uint32_t  assigned  = 0;       // times Cubase put a stored range back
};

extern bool         g_on;          // the limit does its work (off after a fault)
extern RefusedEdits g_refused;     // after a fault: ranges no edit takes a note of

bool onUi();
bool editsWatched();                                // is there a limited or a refused range at all (UI thread only)
void partOff(const char* what);

// Runs f with a fault guard; a fault switches the whole range part off for the session. Cubase's own code never runs inside,
// except the small getters f calls.
template <class F>
bool guarded(const char* what, F&& f)
{
    __try {
        f();
        return true;
    } __except (detail::g_lastFault = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        partOff(what);
        return false;
    }
}

ViewRange*        viewState(void* viewer);
void*             viewerShowing(void* selection);   // the editor of ours that works on this selection, or null
const PitchLimit* limitOf(void* viewer);            // the rows the view's range is limited to, or null: every pitch
int32_t           rowOf(void* viewer, void* note, bool transposed);   // the row a note is shown on
bool              isNote(void* event);
bool              isLyric(void* event);
void*             lyricNote(void* viewer, void* lyric);               // the note Cubase shows a lyric at, or null
void              repaint(void* range);             // the events it holds are counted again too

} // namespace cuantify::cubase::rt::state

namespace cuantify::cubase::rt::midi {

// range_tool.cpp's start() finds, checks and hooks these together with its own.
extern const detail::HookBinding kHooks[];
extern const size_t              kHookCount;
// A MIDI function whose notes are limited: true when `name` is one, `at` = an address inside it.
bool setFunction(const char* name, const void* at);
bool functionsSet();

void viewerGone(void* viewer);
void clear();

} // namespace cuantify::cubase::rt::midi
