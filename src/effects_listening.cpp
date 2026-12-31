#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "effects_listening.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <utility>
#include <vector>

namespace cuantify::fxlisten {

namespace {

constexpr UINT      kAgainMs = 30, kLaterMs = 250;
constexpr ULONGLONG kTryForMs = 3000;

const CuHost*     H = nullptr;
fxnotes::Services g_services;
const CuSongApi*  g_song = nullptr;                     // may be missing: then nothing is heard before Enter

fx::Transport g_now;
bool          g_known = false;
fx::Heard     g_heard;
uint64_t      g_row = 0;
fx::Loop      g_loop;
uint32_t      g_writes = 0;                             // since the popup was opened, for the log
double        g_longestMs = 0.0;
uint64_t      g_project = 0;                            // of the row and the loop
void (*g_stay)() = nullptr;

// What is left to do for a project after the popup, or after the loop.
struct Rest {
    uint64_t  project = 0;
    uint64_t  row = 0;
    fx::Loop  loop;
    bool      late = false;                             // it had to wait: it was recording
    bool      locate = false;
    double    position = 0.0;
    ULONGLONG until = 0;
};
std::vector<Rest> g_rests;
UINT_PTR          g_timer = 0;

uint64_t projectNow()
{
    CuArrProject p{ sizeof p };
    return g_services.arrange->projectInfo(&p) == CU_ARR_OK ? p.projectId : 0;
}

fx::Row rowNow()
{
    if (!g_row) return fx::Row::None;
    switch (g_services.arrange->rowState(H, g_row)) {
    case CU_ARR_ROW_NEWEST: return fx::Row::Newest;
    case CU_ARR_ROW_UNDONE: return fx::Row::Undone;
    }
    return fx::Row::Covered;
}

// Refused only for the moment?
bool later(int status) { return status == CU_ARR_BUSY || status == CU_ARR_RECORDING; }

void carryOut(const fx::Orders& o)
{
    if (!g_song) return;
    int worst = CU_SONG_OK;
    const auto done = [&](int status) { if (status != CU_SONG_OK) worst = status; };
    if (o.locators) done(g_song->setLocators(H, o.left, o.right));
    if (o.setCycle) done(g_song->setCycle(H, o.cycle));
    if (o.stop) done(g_song->stop(H));
    if (o.locate && !o.stop) done(g_song->locate(H, o.position));
    if (o.play) done(g_song->play(H));
    if (worst != CU_SONG_OK) H->log(H, CU_LOG_WARN, "note effects: the transport did not follow: status %d", worst);
}

std::vector<Rest>::iterator here()
{
    const uint64_t project = g_rests.empty() ? 0 : projectNow();
    return std::find_if(g_rests.begin(), g_rests.end(), [&](const Rest& r) { return r.project == project; });
}

// True: nothing is left of it.
bool settle(Rest& r)
{
    const uint64_t project = projectNow();
    if (project && project != r.project) {              // no way back: active again, it has another number and its rows are not known
        H->log(H, CU_LOG_INFO, "note effects: another project is active,%s%s", r.row ? " the notes stay" : "", r.loop.on() ? " the locators stay" : "");
        if (r.row && g_stay) g_stay();
        return true;
    }
    if (!project || !look() || g_now.recording) {
        r.late  = true;
        r.until = 0;
        return false;
    }
    const ULONGLONG now = GetTickCount64();
    if (!r.until) r.until = now + kTryForMs;
    if (r.loop.on()) {
        const fx::Orders o = r.loop.end(g_now, r.late);
        carryOut(o);
        r.locate   = o.stop && o.locate;                // once it stands still
        r.position = o.position;
    }
    bool stay = false;
    if (r.row) {
        const int status = g_services.arrange->rowUndo(H, r.row);
        if (!later(status)) {
            r.row = 0;
            stay  = status != CU_ARR_OK;
            if (stay) H->log(H, CU_LOG_INFO, "note effects: the notes stay, their row cannot be taken back: status %d", status);
        }
    }
    if (r.locate && look() && !g_now.playing) {
        g_song->locate(H, r.position);
        r.locate = false;
    }
    if (now > r.until && (r.row || r.locate)) {
        H->log(H, CU_LOG_WARN, "note effects: Cubase stayed busy: %s", r.row ? "the notes stay" : "the play position stays");
        stay  = stay || r.row;
        r.row = 0;
        r.locate = false;
    }
    if (stay && g_stay) g_stay();
    return !r.row && !r.locate;
}

void CALLBACK onTimer(HWND, UINT, UINT_PTR, DWORD);
void settleAll()
{
    std::erase_if(g_rests, settle);
    if (g_timer) KillTimer(nullptr, g_timer);
    g_timer = 0;
    const auto r = here();                              // while the project changes: projectChanged()
    if (r != g_rests.end()) g_timer = SetTimer(nullptr, 0, r->until ? kAgainMs : kLaterMs, &onTimer);
}
void CALLBACK onTimer(HWND, UINT, UINT_PTR, DWORD) { settleAll(); }

// The transport at once if it can be; the row never at once: Cubase may be taking its editor down.
void restOf(uint64_t row, const fx::Loop& loop)
{
    Rest r;
    r.project = g_project;
    r.loop    = loop;
    if (settle(r) && !row) return;
    r.row = row;
    g_rests.push_back(r);
    if (!g_timer) g_timer = SetTimer(nullptr, 0, kAgainMs, &onTimer);
}

} // namespace

void start(const CuHost* host, const fxnotes::Services& services, void (*stay)())
{
    g_stay = stay;
    H = host;
    g_services = services;
    g_song = cuGetSongApi(host);
    if (!CU_SVC_HAS_FN(CuSongApi, g_song, setCycle)) g_song = nullptr;
    if (!g_song) H->log(H, CU_LOG_WARN, "note effects: silent before Enter, no %s", CU_SVC_SONG_NAME);
}

void stop()
{
    if (!H) return;
    over();
    settleAll();
    if (!g_rests.empty()) H->log(H, CU_LOG_INFO, "note effects: something heard stays in %zu project(s)", g_rests.size());
    if (g_timer) KillTimer(nullptr, g_timer);
    g_timer = 0;
    g_rests.clear();
}

bool look()
{
    CuSongTransport t{ sizeof t };
    g_known = g_song && g_song->transport(&t) == CU_SONG_OK;
    if (!g_known) return false;
    g_now = { (t.flags & CU_SONG_PLAYING) != 0, (t.flags & CU_SONG_RECORDING_ON) != 0, (t.flags & CU_SONG_CYCLE) != 0, t.positionPpq, t.leftPpq, t.rightPpq };
    return true;
}

double position() { return g_now.position; }
bool recording() { return g_known && g_now.recording; }

Step follow(const fxnotes::PartNotes& base, const fx::Result& result, const char* title, bool can, uint32_t version, bool atOnce)
{
    if (g_row && projectNow() != g_project) return Step::Same;      // another project is just becoming active: this popup is closed next
    const ULONGLONG now = GetTickCount64();
    const bool wanted = can && g_known && !g_now.recording && (g_now.playing || g_loop.on());
    const fx::Turn turn = g_heard.next(rowNow(), wanted || (atOnce && g_heard.inPart()), version, atOnce ? now + 1000 : now);
    if (turn == fx::Turn::Rest) return Step::Same;
    if (turn == fx::Turn::Leave) {
        keep();
        return Step::Left;
    }
    const auto began = std::chrono::steady_clock::now();
    if (turn != fx::Turn::Write) {
        const int status = g_services.arrange->rowUndo(H, g_row);
        if (status != CU_ARR_OK) return Step::Same;     // the next tick; when his edit came between, it says so then
        g_row = 0;
        g_heard.tookBack();
        if (turn == fx::Turn::TakeBack) return Step::Changed;
    }
    switch (fxnotes::write(H, g_services, base, result, title, g_row)) {
    case fxnotes::Wrote::Done:
        g_project = base.project;
        g_heard.wrote(version, now);
        ++g_writes;
        g_longestMs = std::max(g_longestMs, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
        return g_row ? Step::Changed : (keep(), Step::Left);        // Cubase keeps no history: it could not be taken back
    case fxnotes::Wrote::Busy:
    case fxnotes::Wrote::Recording:
        return Step::Changed;
    case fxnotes::Wrote::Locked:
        g_heard.refused(version);
        return Step::Locked;
    case fxnotes::Wrote::Refused:
        g_heard.refused(version);
        H->log(H, CU_LOG_WARN, "note effects: not heard: %s", fxnotes::refusal(H, g_services).c_str());
        return Step::Changed;
    }
    return Step::Changed;
}

bool inPart() { return g_heard.inPart(); }
bool upToDate(uint32_t version) { return g_heard.upToDate(version); }

uint64_t keep()
{
    const uint64_t row = g_row;
    g_row   = 0;
    g_heard = {};
    return row;
}

bool looping() { return g_loop.on(); }

void loop(double left, double right, bool cursorBack)
{
    if (pending() || !look()) return;                   // the last one is still being put back
    g_project = projectNow();
    carryOut(g_loop.begin(g_now, left, right, GetTickCount64(), cursorBack));
}

bool loopFollows(double left, double right)
{
    if (!g_loop.on()) return true;
    if (!g_known) return true;
    fx::Orders o;
    if (g_loop.follow(g_now, left, right, GetTickCount64(), o)) {
        carryOut(o);
        return true;
    }
    loopEnds();
    return false;
}

void loopEnds()
{
    if (g_loop.on()) restOf(0, std::exchange(g_loop, {}));
}

void over()
{
    const uint64_t row = g_heard.inPart() ? g_row : 0;
    if (row || g_loop.on()) restOf(row, g_loop);
    g_loop  = {};
    g_row   = 0;
    g_heard = {};
    if (g_writes) H->log(H, CU_LOG_INFO, "note effects: heard, written %u time(s), the longest took %.1f ms", g_writes, g_longestMs);
    g_writes    = 0;
    g_longestMs = 0.0;
}

bool pending() { return here() != g_rests.end(); }

void projectChanged() { if (!g_rests.empty()) settleAll(); }

} // namespace cuantify::fxlisten
