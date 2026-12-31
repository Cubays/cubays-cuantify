#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "effects_session.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <string>
#include <utility>
#include <vector>
#include "effects/popup_layout.h"
#include "effects/presets.h"
#include "effects_listening.h"
#include "effects_notes.h"
#include "effects_popup.h"
#include "ghost_notes.h"
#include "cubase/events.h"
#include "cubase/midi_editor.h"
#include "cubase/paint.h"
#include "cubase/range_tool.h"

namespace cuantify::fxui {

namespace cb = cuantify::cubase;
namespace ev = cuantify::cubase::ev;
namespace me = cuantify::cubase::me;
namespace pa = cuantify::cubase::paint;
namespace rt = cuantify::cubase::rt;

namespace {

constexpr const char* kChainKey      = "noteEffectsChain";   // settings\cuantify.json: active 1-4 slot chain
constexpr const char* kPresetsKey    = "noteEffectsPresets"; // settings\cuantify.json: saved chain preset library
constexpr const char* kMemoryKey     = "noteEffects";        // legacy single-effect fallback (read-only)
constexpr const char* kShapeCurve    = "noteEffectsShape";
constexpr const char* kWarpCurve     = "noteEffectsWarp";
constexpr const char* kVelocityCurve = "noteEffectsVelocity";
constexpr const char* kChopGrid      = "noteEffectsChop";
constexpr const char* kArpGrid       = "noteEffectsArp";
constexpr ULONGLONG   kStillMs       = 700;                  // after a value was turned the popup keeps its place so long
constexpr ULONGLONG   kWriteForMs    = 2000;                 // Cubase is busy: how long it is tried again
constexpr int         kSlowTicks     = 30;                   // about a second
constexpr int32_t     kRangeEdge     = 5;                    // px beside the start and end of a range where a press moves them
constexpr size_t      kMostNotesLooked = 400;                // that the popup would rather not cover
constexpr double      kSame          = 0.5;                  // ticks

const CuHost*                 H = nullptr;
bool                          g_ready = false;
Config                        g_config{};
fxnotes::Services             g_services;
fx::ChainState                g_chain;
std::vector<fx::ChainPreset>  g_presets;
std::vector<fx::Sequence>     g_chopDrafts;
std::string                   g_savedChain;
std::string                   g_savedPresets;
uint32_t                      g_seed = 1;
cb::Viewer*                   g_used = nullptr;              // the Key Editor used last; viewerGone drops it

struct Hidden {
    int32_t pitch;
    double  start, length;
    bool operator==(const Hidden&) const = default;
};

struct Session {
    bool original = false;
    cb::Viewer*        viewer = nullptr;                // null: no popup
    fxnotes::PartNotes part;
    fx::Input          input;
    fx::Result         result;
    bool               bySelection = false;             // the box is that of selected notes, whatever is selected later
    std::vector<uint64_t> chosen;
    bool               inRange = false;                 // the box is the range on screen
    rt::ShownRange     range;
    bool               everyRow = false;                // a range with every pitch
    int32_t            seenLow = 0, seenHigh = -1;      // the rows that were on screen when it was made: new notes keep to them
    std::vector<me::GhostNote> ghosts, pieces;
    std::vector<Hidden> hidden;                         // by pitch, then start: old notes that are not drawn meanwhile
    std::vector<Hidden> heard;                          // the same of the new notes in the part: what is shown is the ghost
    uint32_t           version = 0;                     // counts the results
    bool               locked = false;                  // Cubase said so
    bool               outside = false;                 // the box lies beside the part
    PxRect             area;                            // what they take on the screen
    size_t             activeSlot = 0;
    size_t             editingSlot = SIZE_MAX;          // at most one inline editor open at a time
    size_t             aim = 0;
    bool               stale = true;                    // the project may have changed
    int                ticks = 0;
    ULONGLONG          stillUntil = 0;
    fx::Spot           spot;
    PxRect             spotBox;                         // where the box was then
    int32_t            spotH = 0;                       // popup height when last placed
    ULONGLONG          writeSince = 0;                  // 0: nothing to write
    double             loopLeft = 0.0, loopRight = 0.0; // quarter notes: what goes round, not while an edge of it is dragged
};
Session g;

struct { cb::Viewer* viewer = nullptr; PxRect box; ULONGLONG until = 0; } g_wrote;   // the second press of a double-click there is not Cubase's

CuView viewOf(cb::Viewer* v) { return reinterpret_cast<CuView>(v); }
PxRect pxOf(const CuRect& r) { return { static_cast<int32_t>(r.x), static_cast<int32_t>(r.y), static_cast<int32_t>(r.x + r.w), static_cast<int32_t>(r.y + r.h) }; }
bool down(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }
bool mouseHeld() { return down(VK_LBUTTON) || down(VK_RBUTTON) || down(VK_MBUTTON); }
bool isZh()
{
    const char* lang = (H && CU_HOST_HAS_FN(H, uiLanguage)) ? H->uiLanguage() : nullptr;
    return lang && std::string_view(lang) == "zh";
}

std::string readSetting(const CuHost* host, const char* key)
{
    if (!host || !key) return {};
    const int need = host->settingGet(host, key, nullptr, 0);
    if (need <= 0) return {};
    std::string buf(static_cast<size_t>(need) + 1, '\0');
    int got = host->settingGet(host, key, buf.data(), static_cast<int>(buf.size()));
    while (got >= static_cast<int>(buf.size()) && buf.size() < (1u << 22)) {
        buf.resize(static_cast<size_t>(got) + 1, '\0');
        got = host->settingGet(host, key, buf.data(), static_cast<int>(buf.size()));
    }
    if (got <= 0) return {};
    buf.resize(static_cast<size_t>((std::min)(got, static_cast<int>(buf.size()) - 1)));
    return buf;
}

std::wstring utf8ToWide(std::string_view s)
{
    if (s.empty()) return {};
    const int need = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (need <= 0) return {};
    std::wstring out(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), need);
    return out;
}

std::string wideToUtf8(std::wstring_view w)
{
    if (w.empty()) return {};
    const int need = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (need <= 0) return {};
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), need, nullptr, nullptr);
    return out;
}

std::wstring trimWide(std::wstring_view w)
{
    while (!w.empty() && std::iswspace(w.front())) w.remove_prefix(1);
    while (!w.empty() && std::iswspace(w.back())) w.remove_suffix(1);
    return std::wstring(w);
}

HWND ownerHwnd()
{
    HWND active = GetActiveWindow();
    if (active && IsWindow(active)) return active;
    HWND fg = GetForegroundWindow();
    if (fg && IsWindow(fg)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        if (pid == GetCurrentProcessId()) return fg;
    }
    return nullptr;
}

bool setClipboardText(std::string_view utf8)
{
    const std::wstring w = utf8ToWide(utf8);
    if (!OpenClipboard(ownerHwnd())) return false;
    EmptyClipboard();
    const size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (mem) {
        if (void* ptr = GlobalLock(mem)) {
            std::memcpy(ptr, w.c_str(), bytes);
            GlobalUnlock(mem);
            ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
        }
        if (!ok) GlobalFree(mem);
    }
    CloseClipboard();
    return ok;
}

std::string getClipboardText()
{
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return {};
    if (!OpenClipboard(ownerHwnd())) return {};
    std::string out;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* w = static_cast<const wchar_t*>(GlobalLock(h))) {
            out = wideToUtf8(w);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}

COLORREF colorRefOf(CuColorRole role, COLORREF fallback)
{
    if (!H || !CU_HOST_HAS_FN(H, styleColor)) return fallback;
    const CuColor c = H->styleColor(role);
    if (c == 0xFFFF00FFu) return fallback;
    return RGB((c >> 16) & 0xFFu, (c >> 8) & 0xFFu, c & 0xFFu);
}

void enableDarkTitleBar(HWND hwnd)
{
    if (HMODULE dwm = LoadLibraryW(L"dwmapi.dll")) {
        using DwmSetFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
        if (auto fn = reinterpret_cast<DwmSetFn>(GetProcAddress(dwm, "DwmSetWindowAttribute"))) {
            BOOL dark = TRUE;
            fn(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);
        }
        FreeLibrary(dwm);
    }
}

void applyDarkTheme(HWND ctrl)
{
    if (!ctrl) return;
    if (HMODULE ux = LoadLibraryW(L"uxtheme.dll")) {
        using SetThemeFn = HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR);
        if (auto fn = reinterpret_cast<SetThemeFn>(GetProcAddress(ux, "SetWindowTheme"))) {
            fn(ctrl, L"DarkMode_Explorer", nullptr);
        }
        FreeLibrary(ux);
    }
}

constexpr int kDlgLabelId = 100;
constexpr int kDlgEditId  = 101;

struct NameDlgData {
    std::wstring prefill;
    std::wstring result;
    COLORREF     bgColor = 0;
    COLORREF     fieldColor = 0;
    COLORREF     textColor = 0;
    HBRUSH       bgBrush = nullptr;
    HBRUSH       fieldBrush = nullptr;
};

INT_PTR CALLBACK nameDlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    auto* data = reinterpret_cast<NameDlgData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        data = reinterpret_cast<NameDlgData*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(data));
        enableDarkTitleBar(hwnd);
        data->bgBrush = CreateSolidBrush(data->bgColor);
        data->fieldBrush = CreateSolidBrush(data->fieldColor);
        applyDarkTheme(GetDlgItem(hwnd, IDOK));
        applyDarkTheme(GetDlgItem(hwnd, IDCANCEL));
        HWND edit = GetDlgItem(hwnd, kDlgEditId);
        SendMessageW(edit, EM_SETLIMITTEXT, 64, 0);
        SetWindowTextW(edit, data->prefill.c_str());
        SendMessageW(edit, EM_SETSEL, 0, -1);
        SetFocus(edit);
        return FALSE;
    }
    case WM_CTLCOLORDLG:
        return data ? reinterpret_cast<INT_PTR>(data->bgBrush) : FALSE;
    case WM_CTLCOLORSTATIC:
        if (data) {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, data->textColor);
            SetBkMode(hdc, TRANSPARENT);
            return reinterpret_cast<INT_PTR>(data->bgBrush);
        }
        return FALSE;
    case WM_CTLCOLOREDIT:
        if (data) {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, data->textColor);
            SetBkColor(hdc, data->fieldColor);
            return reinterpret_cast<INT_PTR>(data->fieldBrush);
        }
        return FALSE;
    case WM_CTLCOLORBTN:
        if (data) {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, data->textColor);
            SetBkColor(hdc, data->bgColor);
            return reinterpret_cast<INT_PTR>(data->bgBrush);
        }
        return FALSE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK && data) {
            wchar_t buf[256] = {};
            GetWindowTextW(GetDlgItem(hwnd, kDlgEditId), buf, 256);
            std::wstring trimmed = trimWide(buf);
            if (trimmed.empty()) {
                MessageBeep(MB_ICONWARNING);
                SetFocus(GetDlgItem(hwnd, kDlgEditId));
                return TRUE;
            }
            data->result = std::move(trimmed);
            EndDialog(hwnd, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) {
            EndDialog(hwnd, IDCANCEL);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        if (data) {
            if (data->bgBrush) { DeleteObject(data->bgBrush); data->bgBrush = nullptr; }
            if (data->fieldBrush) { DeleteObject(data->fieldBrush); data->fieldBrush = nullptr; }
        }
        break;
    }
    return FALSE;
}

void pushWord(std::vector<WORD>& buf, WORD w) { buf.push_back(w); }
void pushDword(std::vector<WORD>& buf, DWORD d)
{
    buf.push_back(static_cast<WORD>(d & 0xFFFFu));
    buf.push_back(static_cast<WORD>((d >> 16) & 0xFFFFu));
}
void alignDword(std::vector<WORD>& buf) { if (buf.size() & 1u) buf.push_back(0); }
void pushWStr(std::vector<WORD>& buf, const wchar_t* s)
{
    for (const wchar_t* p = s; *p; ++p) buf.push_back(static_cast<WORD>(*p));
    buf.push_back(0);
}
void pushDlgItem(std::vector<WORD>& buf, DWORD style, short x, short y, short cx, short cy, WORD id, WORD classAtom, const wchar_t* text)
{
    alignDword(buf);
    pushDword(buf, style);
    pushDword(buf, 0); // exStyle
    pushWord(buf, static_cast<WORD>(x));
    pushWord(buf, static_cast<WORD>(y));
    pushWord(buf, static_cast<WORD>(cx));
    pushWord(buf, static_cast<WORD>(cy));
    pushWord(buf, id);
    pushWord(buf, 0xFFFFu);
    pushWord(buf, classAtom);
    pushWStr(buf, text);
    pushWord(buf, 0); // extra bytes
}

bool promptPresetName(const wchar_t* titleText, const wchar_t* promptText, std::string_view prefillUtf8, std::string& outUtf8)
{
    const bool zh = isZh();
    std::vector<WORD> tpl;
    tpl.reserve(256);
    pushDword(tpl, WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER | DS_SETFONT);
    pushDword(tpl, 0); // exStyle
    pushWord(tpl, 4);  // control count
    pushWord(tpl, 0); pushWord(tpl, 0); pushWord(tpl, 224); pushWord(tpl, 72);
    pushWord(tpl, 0);  // menu
    pushWord(tpl, 0);  // class
    pushWStr(tpl, titleText);
    pushWord(tpl, 9);  // point size
    pushWStr(tpl, zh ? L"Microsoft YaHei UI" : L"Segoe UI");

    pushDlgItem(tpl, WS_CHILD | WS_VISIBLE | SS_LEFT, 10, 10, 204, 12, kDlgLabelId, 0x0082u, promptText);
    pushDlgItem(tpl, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, 10, 24, 204, 15, kDlgEditId, 0x0081u, L"");
    pushDlgItem(tpl, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 114, 48, 46, 15, IDOK, 0x0080u, zh ? L"\u786E\u5B9A" : L"OK");
    pushDlgItem(tpl, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 166, 48, 48, 15, IDCANCEL, 0x0080u, zh ? L"\u53D6\u6D88" : L"Cancel");

    NameDlgData data;
    data.prefill = utf8ToWide(prefillUtf8);
    data.bgColor = colorRefOf(CU_COL_BACKGROUND, RGB(45, 45, 48));
    data.fieldColor = colorRefOf(CU_COL_FIELD, RGB(30, 30, 32));
    data.textColor = colorRefOf(CU_COL_TEXT, RGB(220, 220, 220));

    const INT_PTR ret = DialogBoxIndirectParamW(nullptr, reinterpret_cast<LPCDLGTEMPLATEW>(tpl.data()),
                                                ownerHwnd(), nameDlgProc, reinterpret_cast<LPARAM>(&data));
    if (ret != IDOK) return false;
    outUtf8 = wideToUtf8(data.result);
    return !outUtf8.empty();
}

void ensureValidChain()
{
    std::erase_if(g_chain.slots, [](const fx::SlotState& s) { return fx::findEffect(s.effectId) == nullptr; });
    if (g_chain.slots.size() > fx::kMaxChainSlots) g_chain.slots.resize(fx::kMaxChainSlots);
    if (g_chain.slots.empty()) g_chain.slots.push_back(fx::makeSlotState("chop"));
    for (fx::SlotState& s : g_chain.slots) {
        const fx::Effect* e = fx::findEffect(s.effectId);
        if (s.values.size() != e->controls.size()) s.values = fx::initialValues(*e);
    }
    if (g_chopDrafts.size() != g_chain.slots.size()) g_chopDrafts.assign(g_chain.slots.size(), {});
    if (g.activeSlot >= g_chain.slots.size()) g.activeSlot = g_chain.slots.size() - 1;
    if (g.editingSlot != SIZE_MAX && g.editingSlot >= g_chain.slots.size()) g.editingSlot = SIZE_MAX;
}

const fx::Effect& effectOfSlot(size_t slot)
{
    if (slot < g_chain.slots.size()) {
        if (const fx::Effect* e = fx::findEffect(g_chain.slots[slot].effectId)) return *e;
    }
    return *fx::effects().front();
}
const fx::Effect& effect() { return effectOfSlot(g.activeSlot); }

fx::Envelope* envelopeOfSlot(size_t slot)
{
    if (slot >= g_chain.slots.size()) return nullptr;
    return fx::usesEnvelope(g_chain.slots[slot].effectId) ? &g_chain.slots[slot].envelope : nullptr;
}
fx::Sequence* sequenceOfSlot(size_t slot)
{
    if (slot >= g_chain.slots.size()) return nullptr;
    return fx::usesSequence(g_chain.slots[slot].effectId) ? &g_chain.slots[slot].sequence : nullptr;
}
const fx::Control& controlAt(size_t i) { return i < effect().controls.size() ? effect().controls[i] : fx::kFeel[i - effect().controls.size()]; }
double& valueAtSlot(size_t slot, size_t i)
{
    if (slot < g_chain.slots.size() && i < g_chain.slots[slot].values.size()) return g_chain.slots[slot].values[i];
    return g_chain.feel.at(i >= effectOfSlot(slot).controls.size() ? i - effectOfSlot(slot).controls.size() : 0);
}
double& valueAt(size_t i)
{
    const size_t n = effect().controls.size();
    return i < n ? g_chain.slots[g.activeSlot].values[i] : g_chain.feel.at(i - n);
}
bool appliesAtSlot(size_t slot, size_t i)
{
    if (slot >= g_chain.slots.size()) return false;
    const fx::Effect& e = effectOfSlot(slot);
    if (i >= e.controls.size()) return true;
    const auto& v = g_chain.slots[slot].values;
    const std::string_view id = e.id, control = e.controls[i].id;
    if (id == "run" && control == "rate") return v[7] == 0;
    if (id == "roll") {
        if (control == "decay" || control == "fit") return v[1] == 2;
        if (control == "end") return v[1] == 1;
        if (control == "amount") return v[2] >= 2;
    }
    if (id == "recombine" && control == "offset") return v[1] == 0;
    if (id == "slice" && control == "count") return v[0] == 1;
    return fx::applies(e, e.controls[i], g.input);
}
bool appliesAt(size_t i) { return appliesAtSlot(g.activeSlot, i); }

bool computePresetDirty()
{
    if (g_chain.presetName.empty()) return false;
    const fx::ChainPreset* p = fx::findPreset(g_presets, g_chain.presetName);
    return !p || !fx::chainsEqual(g_chain, p->chain);
}

void saveChain()
{
    std::string text = fx::serializeChain(g_chain);
    if (text == g_savedChain) return;
    H->settingSet(H, kChainKey, text.c_str());
    g_savedChain = std::move(text);
}

void savePresets()
{
    std::string text = fx::serializePresets(g_presets);
    if (text == g_savedPresets) return;
    H->settingSet(H, kPresetsKey, text.c_str());
    g_savedPresets = std::move(text);
}

void syncPresetNameAfterReplace()
{
    if (!g_chain.presetName.empty()) {
        if (const auto* p = fx::findPreset(g_presets, g_chain.presetName); p && fx::chainsEqual(g_chain, p->chain)) {
            return;
        }
    }
    for (const fx::ChainPreset& p : g_presets) {
        if (fx::chainsEqual(g_chain, p.chain)) {
            g_chain.presetName = p.name;
            return;
        }
    }
    g_chain.presetName.clear();
}

const char* pickComplementaryEffect()
{
    static constexpr const char* kOrder[] = {
        "harmony", "velocity", "arp", "chop", "bass", "rhythm", "run",
        "roll", "warp", "shape", "follow", "slice", "connect", "recombine", "seed"
    };
    for (const char* id : kOrder) {
        const bool used = std::any_of(g_chain.slots.begin(), g_chain.slots.end(),
                                      [&](const fx::SlotState& s) { return s.effectId == id; });
        if (!used && fx::findEffect(id)) return id;
    }
    return "harmony";
}

std::string defaultPresetSuggestion()
{
    if (!g_chain.presetName.empty()) return g_chain.presetName;
    std::string out;
    for (const fx::SlotState& s : g_chain.slots) {
        const fx::Effect* e = fx::findEffect(s.effectId);
        if (!e) continue;
        if (!out.empty()) out += " + ";
        out += e->name;
    }
    if (out.size() > 64) out.resize(64);
    return out;
}

// --- the box ------------------------------------------------------------------------------------------------------------

int32_t offsetAt(cb::EditCtx* ctx, double ticks)
{
    double part = 0.0;
    if (!me::transposeDisplayActive(g.viewer) || !ev::ticksToPart(ctx, ticks, part)) return 0;
    return me::transposeOffset(g.viewer, ctx, ev::partToProject(ctx, part));
}

bool overlaps(const RawNote& n, double start, double end) { return n.startTicks < end && n.startTicks + n.lengthTicks > start; }

bool boxOfRange(cb::EditCtx* ctx, const PxRect& shown, fx::Box& box)
{
    if (!ev::partToTicks(ctx, ev::projectToPart(ctx, g.range.start), box.start) || !ev::partToTicks(ctx, ev::projectToPart(ctx, g.range.end), box.end)) return false;
    box.start = std::max(0.0, box.start);
    if (box.end <= box.start) return false;
    const int32_t offset = offsetAt(ctx, box.start);
    const auto rowsFrom = [&](int32_t low, int32_t high) {
        box.low  = std::clamp(low - offset, kMinPitch, kMaxPitch);
        box.high = std::clamp(high - offset, kMinPitch, kMaxPitch);
    };
    g.everyRow = !g.range.rows.on;
    if (!g.everyRow) {
        const PitchRows& rows = g.range.rows.rows;
        if (rows.empty()) return false;
        int32_t low = 0, high = kPitchRows - 1;
        while (!rows.has(low)) ++low;
        while (!rows.has(high)) --high;
        rowsFrom(low, high);
        if (rows.count() != high - low + 1) {           // rows were taken out of it, or the folded keyboard hides some
            for (const RawNote& n : g.part.notes) if (overlaps(n, box.start, box.end) && rows.has(n.pitch + offset)) box.selected.push_back(n.id);
            box.onlySelected = !box.selected.empty();
        }
        return true;
    }
    if (g.seenHigh < g.seenLow) {
        g.seenHigh = me::yToPitch(g.viewer, shown.t + 1);
        g.seenLow  = me::yToPitch(g.viewer, shown.b - 2);
    }
    rowsFrom(std::min(g.seenLow, g.seenHigh), std::max(g.seenLow, g.seenHigh));
    for (const RawNote& n : g.part.notes) if (overlaps(n, box.start, box.end)) box.selected.push_back(n.id);
    box.onlySelected = !box.selected.empty();
    return true;
}

bool boxOfChosen(fx::Box& box)
{
    box.onlySelected = true;
    box.low  = kMaxPitch;
    box.high = kMinPitch;
    box.start = 1e300;
    for (const RawNote& n : g.part.notes) {
        if (std::find(g.chosen.begin(), g.chosen.end(), n.id) == g.chosen.end()) continue;
        box.selected.push_back(n.id);
        box.start = std::min(box.start, n.startTicks);
        box.end   = std::max(box.end, n.startTicks + n.lengthTicks);
        box.low   = std::min(box.low, n.pitch);
        box.high  = std::max(box.high, n.pitch);
    }
    return !box.selected.empty();
}

// Which pitch classes Snap Pitch Editing leaves where they are, asked once for every beat of the box.
std::vector<fx::ScaleSpan> scaleIn(cb::EditCtx* ctx, const fx::Box& box)
{
    std::vector<fx::ScaleSpan> spans;
    if (!me::scaleSnapOn(g.viewer)) return spans;
    constexpr double kMostAsked = 256.0;
    const double step = std::max(kPpq, (box.end - box.start) / kMostAsked);
    for (double at = box.start; at < box.end; at += step) {
        double part = 0.0;
        if (!ev::ticksToPart(ctx, at, part)) return {};
        const double time = scaleTime(ev::partToProject(ctx, part));
        const int32_t offset = offsetAt(ctx, at);
        uint16_t classes = 0;
        for (int32_t c = 0; c < kOctave; ++c) {
            const int32_t asked = 5 * kOctave + c + offset;
            int32_t pitch = asked;
            if (!me::scaleSnapPitch(g.viewer, pitch, time, 1)) return {};
            if (pitch == asked) classes |= static_cast<uint16_t>(1u << c);
        }
        if (spans.empty() || spans.back().pitchClasses != classes) spans.push_back({ at, classes });
    }
    return spans;
}

// --- what is shown ------------------------------------------------------------------------------------------------------

// A stretch of time and rows on the screen.
bool areaOf(cb::EditCtx* ctx, double start, double end, int32_t low, int32_t high, PxRect& out)
{
    double from = 0.0, to = 0.0;
    if (!ev::ticksToPart(ctx, start, from) || !ev::ticksToPart(ctx, end, to)) return false;
    const int32_t offset = offsetAt(ctx, start);
    std::vector<me::GhostNote> corners(2);
    corners[0].displayPitch = std::clamp(high + offset, kMinPitch, kMaxPitch);
    corners[1].displayPitch = std::clamp(low + offset, kMinPitch, kMaxPitch);
    for (me::GhostNote& c : corners) {
        c.projStart = ev::partToProject(ctx, from);
        c.projEnd   = ev::partToProject(ctx, to);
    }
    std::vector<PxRect> rects;
    if (!me::noteRects(g.viewer, corners, rects)) return false;
    out = unionRect(rects[0], rects[1]);
    return true;
}
bool boxArea(cb::EditCtx* ctx, PxRect& out)
{
    const fx::Box& b = g.input.box;
    return areaOf(ctx, b.start, b.end, g.everyRow ? kMinPitch : b.low, g.everyRow ? kMaxPitch : b.high, out);
}

void sortHidden(std::vector<Hidden>& notes)
{
    std::sort(notes.begin(), notes.end(), [](const Hidden& a, const Hidden& b) { return a.pitch != b.pitch ? a.pitch < b.pitch : a.start < b.start; });
}

PxRect around(const std::vector<PxRect>& rects)
{
    PxRect all;
    for (const PxRect& r : rects) all = all.r > all.l ? unionRect(all, r) : r;
    return all;
}

void repaint()
{
    if (g.viewer && g.area.r > g.area.l) me::invalidate(g.viewer, inflateRect(g.area, ghost::kInvalidatePad));
}

// Where they were is not known for sure any more: the editor may have been zoomed or scrolled since.
void repaintAll()
{
    CuRect shown{};
    if (g.viewer && g_services.popup->space(viewOf(g.viewer), &shown, nullptr) == CU_POPUP_OK && shown.w > 0.0f) me::invalidate(g.viewer, pxOf(shown));
}

bool addGhost(const ghost::Place& place, double start, double length, int32_t pitch, int32_t velocity, std::vector<me::GhostNote>& to)
{
    double from = 0.0, end = 0.0;
    if (!ev::ticksToPart(place.ctx, start, from) || !ev::ticksToPart(place.ctx, start + length, end) || end <= from) return true;
    me::GhostNote n;
    const ghost::Made made = ghost::make(place, from, end - from, pitch, velocity, n);
    if (made == ghost::Made::Yes) to.push_back(std::move(n));
    return made != ghost::Made::NoColour;
}

bool equal(const std::vector<me::GhostNote>& a, const std::vector<me::GhostNote>& b)
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const me::GhostNote& x, const me::GhostNote& y) {
        return x.projStart == y.projStart && x.projEnd == y.projEnd && x.displayPitch == y.displayPitch && x.name == y.name &&
               std::equal(std::begin(x.body), std::end(x.body), std::begin(y.body));
    });
}

bool locked() { return g.locked || g.part.locked; }

void tellPopup()
{
    ensureValidChain();
    fxpopup::View v;
    v.slots.reserve(g_chain.slots.size());
    bool anyDice = g_chain.feel.active();
    for (size_t si = 0; si < g_chain.slots.size(); ++si) {
        const fx::SlotState& src = g_chain.slots[si];
        const fx::Effect& e = effectOfSlot(si);
        fxpopup::SlotView s;
        s.effect = &e;
        if (fx::usesSequence(src.effectId)) {
            s.sequence = &src.sequence;
            if (src.effectId == "chop" && !src.sequence.enabled && si < g_chopDrafts.size() && g_chopDrafts[si].enabled) {
                s.draft = &g_chopDrafts[si];
            }
        }
        if (fx::usesEnvelope(src.effectId)) s.curve = &src.envelope;
        s.values = src.values;
        s.applies.reserve(e.controls.size());
        for (size_t ci = 0; ci < e.controls.size(); ++ci) s.applies.push_back(appliesAtSlot(si, ci));
        s.bypassed = src.bypassed;
        s.collapsed = src.collapsed;
        s.editorOpen = (g.editingSlot == si && fx::effectHasEditor(e));
        if (!src.bypassed) {
            if (e.chance && (std::string_view(e.id) != "recombine" || (src.values.size() > 1 && src.values[1] == 2))) anyDice = true;
            for (size_t ci = 0; ci < e.controls.size() && ci < src.values.size(); ++ci) {
                if (std::string_view(e.controls[ci].id) == "chance" && src.values[ci] < 100.0) anyDice = true;
            }
        }
        v.slots.push_back(std::move(s));
    }
    v.feel = { g_chain.feel.timing, g_chain.feel.length, g_chain.feel.velocity };
    v.activeSlot = g.activeSlot;
    v.activeControl = g.aim;
    v.presetName = g_chain.presetName;
    v.presetDirty = computePresetDirty();
    v.presets.reserve(g_presets.size());
    for (const fx::ChainPreset& p : g_presets) {
        v.presets.push_back({ p.name, p.chain.slots.size(), p.name == g_chain.presetName });
    }
    v.dice = anyDice;
    v.original = g.original;
    v.loop = fxlisten::looping();
    v.mayLoop = v.loop || !(fxlisten::recording() || locked());
    v.replaced = g.result.gone.size() + static_cast<size_t>(std::count_if(g.result.pieces.begin(), g.result.pieces.end(), [](const fx::Piece& p) { return !p.copy; }));
    v.made = g.result.notes.size();
    v.limited = v.made && g.result.end + 0.5 < g.input.box.end;
    fxpopup::show(v);
}

// The notes the effect chain makes now. False: Cubase gives no colours, nothing can be shown.
bool compute(cb::EditCtx* ctx)
{
    ensureValidChain();
    g.input.seed = g_seed;
    g.input.sequence = nullptr;
    g.input.envelope = nullptr;
    fx::Result result;
    if (!g.outside && !g.original) result = fx::applyChain(g_chain, g.input);
    if (!(result == g.result)) ++g.version;
    g.result = std::move(result);
    if (!appliesAt(g.aim)) {
        g.aim = 0;
        while (g.aim < effect().controls.size() && !appliesAt(g.aim)) ++g.aim;
    }

    const ghost::Place place = ghost::placeIn(g.viewer, ctx);
    std::vector<me::GhostNote> ghosts, pieces;
    for (const RawNote& n : g.result.notes) if (!addGhost(place, n.startTicks, n.lengthTicks, n.pitch, n.velocity, ghosts)) return false;
    std::vector<Hidden> hidden;
    const auto old = [&](uint64_t id) { return std::find_if(g.part.notes.begin(), g.part.notes.end(), [&](const RawNote& n) { return n.id == id; }); };
    const auto hide = [&](uint64_t id) { if (const auto n = old(id); n != g.part.notes.end()) hidden.push_back({ n->pitch, n->startTicks, n->lengthTicks }); };
    for (const uint64_t id : g.result.gone) hide(id);
    for (const fx::Piece& p : g.result.pieces) {
        if (!p.copy) hide(p.id);
        if (const auto n = old(p.id); n != g.part.notes.end() && !addGhost(place, p.start, p.length, n->pitch, n->velocity, pieces)) return false;
    }
    sortHidden(hidden);

    PxRect area;
    boxArea(ctx, area);
    std::vector<PxRect> rects;
    for (const std::vector<me::GhostNote>* notes : { &ghosts, &pieces }) if (!notes->empty() && me::noteRects(g.viewer, *notes, rects)) area = unionRect(area, around(rects));
    for (const Hidden& h : hidden) if (PxRect r; areaOf(ctx, h.start, h.start + h.length, h.pitch, h.pitch, r)) area = unionRect(area, r);
    const bool changed = !equal(ghosts, g.ghosts) || !equal(pieces, g.pieces) || hidden != g.hidden || !(area == g.area);
    if (changed) repaint();                             // where it was
    g.ghosts = std::move(ghosts);
    g.pieces = std::move(pieces);
    g.hidden = std::move(hidden);
    g.area   = area;
    if (changed) repaint();
    tellPopup();
    return true;
}

// Reads the project anew. False: there is nothing left the popup could be for.
bool gather(const PxRect& shown, bool notes)
{
    cb::EditCtx* ctx = ev::activeContext(g.viewer);
    if (!ctx) return false;
    if (notes && !fxnotes::read(g_services, viewOf(g.viewer), g.part)) return false;
    fx::Box box;
    if (!(g.bySelection ? boxOfChosen(box) : boxOfRange(ctx, shown, box))) return false;
    g.outside = box.start >= g.part.end || box.end <= g.part.start;
    if (!g.outside) {                                   // a note beside the part would not be heard
        box.start = std::max(box.start, g.part.start);
        box.end   = std::min(box.end, g.part.end);
    }
    g.input.box   = std::move(box);
    g.input.first = std::max(0.0, g.part.start);
    g.input.scale = scaleIn(ctx, g.input.box);
    fxnotes::fill(g_services, g.part, g.input);
    if (notes) {
        g.stale  = false;
        g.locked = false;
    }
    return compute(ctx);
}

void refresh(bool original = false)                                          // a value was changed
{
    g.original = original;
    cb::EditCtx* ctx = g.viewer ? ev::activeContext(g.viewer) : nullptr;
    if (ctx && !compute(ctx)) fxpopup::close();
}

// A note whose replacement is shown, or a new one that stands as a ghost already. Only while the popup is open.
bool noteHidden(cb::Viewer* v, cb::Note* n)
{
    if (v != g.viewer) return false;
    const int32_t pitch = ev::notePitch(n);
    bool asked = false;
    double start = 0.0, length = 0.0;
    for (const std::vector<Hidden>* notes : { &g.hidden, &g.heard }) {
        auto it = std::lower_bound(notes->begin(), notes->end(), pitch, [](const Hidden& h, int32_t p) { return h.pitch < p; });
        if (it == notes->end() || it->pitch != pitch) continue;
        if (!asked) {
            cb::EditCtx* ctx = ev::noteContext(v, n);
            if (ctx != ev::activeContext(v) || !ev::partSpanToTicks(ctx, ev::noteStart(n), ev::noteLength(n), start, length)) return false;
            asked = true;
        }
        for (; it != notes->end() && it->pitch == pitch; ++it) if (std::fabs(it->start - start) < kSame && std::fabs(it->length - length) < kSame) return true;
    }
    return false;
}

// --- its place ------------------------------------------------------------------------------------------------------------

void placePopup(const PxRect& shown, const PxRect& window)
{
    cb::EditCtx* ctx = ev::activeContext(g.viewer);
    fx::Surroundings s;
    if (!ctx || !boxArea(ctx, s.box)) return;
    s.shown  = shown;
    s.window = window;
    const int32_t h = static_cast<int32_t>(fxpopup::height());
    const bool still = GetTickCount64() < g.stillUntil || mouseHeld();
    if (still && g.spot.side != fx::Side::None && h == g.spotH) {
        // It goes along with the box and keeps its place to it, but not out of the window (a new box is being drawn far away).
        const auto within = [](int32_t at, int32_t from, int32_t to) { return std::max(from, std::min(at, to)); };
        g.spot.x = within(g.spot.x + s.box.l - g.spotBox.l, window.l, window.r - static_cast<int32_t>(fx::kPopupWidth));
        g.spot.y = within(g.spot.y + s.box.t - g.spotBox.t, std::max(window.t, shown.t), window.b - h);
    } else {
        const bool reshaped = s.box.r - s.box.l != g.spotBox.r - g.spotBox.l || s.box.b - s.box.t != g.spotBox.b - g.spotBox.t || h != g.spotH;
        g.spot.x += s.box.l - g.spotBox.l;              // along with the box
        g.spot.y += s.box.t - g.spotBox.t;
        std::vector<PxRect> rects;
        if (!g.ghosts.empty() && me::noteRects(g.viewer, g.ghosts, rects)) s.ghost = around(rects);
        std::vector<me::GhostNote> notes;
        for (const RawNote& n : g.input.notes) {
            double from = 0.0, to = 0.0;
            if (notes.size() >= kMostNotesLooked || !ev::ticksToPart(ctx, n.startTicks, from) || !ev::ticksToPart(ctx, n.startTicks + n.lengthTicks, to)) break;
            me::GhostNote x;
            x.projStart    = ev::partToProject(ctx, from);
            x.projEnd      = ev::partToProject(ctx, to);
            x.displayPitch = n.pitch;
            notes.push_back(std::move(x));
        }
        if (!notes.empty()) me::noteRects(g.viewer, notes, s.notes);
        g.spot = fx::spotFor(s, static_cast<int32_t>(fx::kPopupWidth), h, g.spot, reshaped);
    }
    g.spotBox = s.box;
    g.spotH = h;
    if (!fxpopup::place(viewOf(g.viewer), g.spot.x, g.spot.y)) fxpopup::close();
}

void placeNow()
{
    if (!g.viewer) return;
    CuRect shownRect{}, windowRect{};
    if (g_services.popup->space(viewOf(g.viewer), &shownRect, &windowRect) == CU_POPUP_OK && shownRect.w > 0.0f && shownRect.h > 0.0f) {
        placePopup(pxOf(shownRect), pxOf(windowRect));
    }
}

// --- writing --------------------------------------------------------------------------------------------------------------

void giveUp(Refused why)
{
    g.writeSince = 0;
    H->log(H, CU_LOG_WARN, "note effects: not written: %s", fxnotes::refusal(H, g_services).c_str());
    const int32_t at[2] = { g.spotBox.l, g.spotBox.b };
    if (g_config.refused) g_config.refused(g.viewer, at, why);
}

std::string title()
{
    std::vector<const fx::Effect*> active;
    for (const fx::SlotState& s : g_chain.slots) {
        if (s.bypassed) continue;
        if (const fx::Effect* e = fx::findEffect(s.effectId)) active.push_back(e);
    }
    if (active.empty()) return "Note Effect";
    if (active.size() == 1) return std::string("Note Effect: ") + active[0]->name;
    if (active.size() == 2) return std::string("Note Effect: ") + active[0]->name + " + " + active[1]->name;
    return "Note Effect: " + std::to_string(active.size()) + " effects";
}

void written(uint64_t row)
{
    const std::string label = title();
    H->log(H, CU_LOG_INFO, "note effects: %s, %zu new note(s), %zu gone, %zu piece(s) of old ones, row %llu", label.c_str(), g.result.notes.size(),
           g.result.gone.size(), g.result.pieces.size(), static_cast<unsigned long long>(row));
    ++g_seed;                                           // the next one is another throw
    g_wrote = { g.viewer, g.spotBox, GetTickCount64() + GetDoubleClickTime() };
    fxpopup::close();
}

// The notes into the part while it plays, and out of it. False: the popup is closed, the user has edited something else.
bool listen(bool atOnce = false)
{
    const uint32_t version = g.version;
    const bool can = !g.result.empty() && !locked() && (fxlisten::inPart() || !g.stale);
    const fxlisten::Step step = fxlisten::follow(g.part, g.result, title().c_str(), can, version, atOnce);
    if (step == fxlisten::Step::Same) return true;
    if (step == fxlisten::Step::Left) {
        H->log(H, CU_LOG_INFO, "note effects: something else was edited, the notes heard last stay");
        const int32_t at[2] = { g.spotBox.l, g.spotBox.b };
        if (g_config.refused) g_config.refused(g.viewer, at, Refused::Kept);
        fxpopup::close();
        return false;
    }
    if (step == fxlisten::Step::Locked) {
        g.locked = true;
        tellPopup();
    }
    g.heard.clear();
    if (fxlisten::upToDate(version)) {
        for (const RawNote& n : g.result.notes) g.heard.push_back({ n.pitch, n.startTicks, n.lengthTicks });
        for (const fx::Piece& p : g.result.pieces) {
            const auto old = std::find_if(g.part.notes.begin(), g.part.notes.end(), [&](const RawNote& n) { return n.id == p.id; });
            if (old != g.part.notes.end()) g.heard.push_back({ old->pitch, p.start, p.length });
        }
        sortHidden(g.heard);
    }
    return true;
}

void tryWrite()
{
    if (!g.viewer || !g.writeSince) return;
    if (fxlisten::inPart()) {                           // they are there: at most the last value is missing
        if (!fxlisten::upToDate(g.version) && !listen(true)) return;
        if (fxlisten::upToDate(g.version)) written(fxlisten::keep());
        else if (GetTickCount64() - g.writeSince > kWriteForMs) giveUp(Refused::Other);
        return;
    }
    if (mouseHeld() || g.stale) return;                 // the next tick
    uint64_t row = 0;
    switch (fxnotes::write(H, g_services, g.part, g.result, title().c_str(), row)) {
    case fxnotes::Wrote::Done:
        break;
    case fxnotes::Wrote::Busy:
        if (GetTickCount64() - g.writeSince > kWriteForMs) giveUp(Refused::Other);
        return;
    case fxnotes::Wrote::Recording: return giveUp(Refused::Recording);
    case fxnotes::Wrote::Locked:    return giveUp(Refused::Locked);
    case fxnotes::Wrote::Refused:   return giveUp(Refused::Other);
    }
    written(row);
}
void __cdecl writeLater(void*) { tryWrite(); }

void make()
{
    if (g.result.empty() || g.writeSince) return;
    g.writeSince = GetTickCount64();
    H->postToUi(H, &writeLater, nullptr);               // the mouse may still hold the view
}

// --- what the user does in the popup ----------------------------------------------------------------------------------------

void compare(bool original)
{
    if (!g.writeSince && g.original != original) refresh(original);
}

void selectSlot(size_t slot)
{
    if (slot >= g_chain.slots.size() || g.writeSince) return;
    if (g.activeSlot == slot) return;
    g.activeSlot = slot;
    const size_t maxAim = effect().controls.size() + 3;
    if (g.aim >= maxAim || !appliesAt(g.aim)) g.aim = effect().main;
    tellPopup();
}

void slotChoose(size_t slot, size_t i)
{
    if (slot >= g_chain.slots.size() || i >= fx::effects().size() || g.writeSince) return;
    const fx::Effect& e = *fx::effects()[i];
    const bool bypassed = g_chain.slots[slot].bypassed;
    const bool collapsed = g_chain.slots[slot].collapsed;
    fx::SlotState next = fx::makeSlotState(e.id);
    next.bypassed = bypassed;
    next.collapsed = collapsed;
    g_chain.slots[slot] = std::move(next);
    if (slot < g_chopDrafts.size()) g_chopDrafts[slot] = {};
    if (g.editingSlot == slot) g.editingSlot = SIZE_MAX;
    g.activeSlot = slot;
    g.aim = e.main;
    refresh();
    placeNow();
}

void choose(size_t i)
{
    slotChoose(g.activeSlot, i);
}

void slotBypass(size_t slot)
{
    if (slot >= g_chain.slots.size() || g.writeSince) return;
    g_chain.slots[slot].bypassed = !g_chain.slots[slot].bypassed;
    refresh();
}

void slotMove(size_t slot, int delta)
{
    if (slot >= g_chain.slots.size() || g.writeSince) return;
    const int target = static_cast<int>(slot) + delta;
    if (target < 0 || target >= static_cast<int>(g_chain.slots.size())) return;
    const size_t dst = static_cast<size_t>(target);
    std::swap(g_chain.slots[slot], g_chain.slots[dst]);
    if (slot < g_chopDrafts.size() && dst < g_chopDrafts.size()) std::swap(g_chopDrafts[slot], g_chopDrafts[dst]);
    if (g.activeSlot == slot) g.activeSlot = dst;
    else if (g.activeSlot == dst) g.activeSlot = slot;
    if (g.editingSlot == slot) g.editingSlot = dst;
    else if (g.editingSlot == dst) g.editingSlot = slot;
    refresh();
    placeNow();
}

void slotCollapse(size_t slot)
{
    if (slot >= g_chain.slots.size() || g.writeSince) return;
    g_chain.slots[slot].collapsed = !g_chain.slots[slot].collapsed;
    if (g_chain.slots[slot].collapsed && g.editingSlot == slot) g.editingSlot = SIZE_MAX;
    tellPopup();
    placeNow();
}

void slotRemove(size_t slot)
{
    if (g_chain.slots.size() <= 1 || slot >= g_chain.slots.size() || g.writeSince) return;
    g_chain.slots.erase(g_chain.slots.begin() + static_cast<ptrdiff_t>(slot));
    if (slot < g_chopDrafts.size()) g_chopDrafts.erase(g_chopDrafts.begin() + static_cast<ptrdiff_t>(slot));
    if (g.activeSlot >= g_chain.slots.size()) g.activeSlot = g_chain.slots.size() - 1;
    if (g.editingSlot == slot) g.editingSlot = SIZE_MAX;
    else if (g.editingSlot != SIZE_MAX && g.editingSlot > slot) --g.editingSlot;
    const size_t maxAim = effect().controls.size() + 3;
    if (g.aim >= maxAim || !appliesAt(g.aim)) g.aim = effect().main;
    refresh();
    placeNow();
}

void slotEditor(size_t slot, bool open)
{
    if (slot >= g_chain.slots.size()) return;
    if (open) {
        if (!fx::effectHasEditor(effectOfSlot(slot))) return;
        g.editingSlot = slot;
        g.activeSlot = slot;
        g_chain.slots[slot].collapsed = false;
    } else if (g.editingSlot == slot) {
        g.editingSlot = SIZE_MAX;
    }
    tellPopup();
    placeNow();
}

void addSlot()
{
    if (g_chain.slots.size() >= fx::kMaxChainSlots || g.writeSince) return;
    const char* id = pickComplementaryEffect();
    g_chain.slots.push_back(fx::makeSlotState(id));
    g_chopDrafts.emplace_back();
    g.activeSlot = g_chain.slots.size() - 1;
    g_chain.slots[g.activeSlot].collapsed = false;
    g.aim = effect().main;
    refresh();
    placeNow();
}

void setFeel(size_t index, double value)
{
    if (index >= 3 || g.writeSince) return;
    const double clamped = fx::validValue(fx::kFeel[index], value);
    g.aim = effect().controls.size() + index;
    g.stillUntil = GetTickCount64() + kStillMs;
    if (g_chain.feel.at(index) == clamped) return tellPopup();
    g_chain.feel.at(index) = clamped;
    refresh();
}

void turnFeel(size_t index, int32_t notches)
{
    if (index >= 3) return;
    setFeel(index, fx::turned(fx::kFeel[index], g_chain.feel.at(index), notches));
}

void aim(size_t i)
{
    if (i >= effect().controls.size() + 3 || !appliesAt(i)) return;
    g.aim = i;
    tellPopup();
}

void set(size_t i, double value)
{
    const size_t n = effect().controls.size();
    if (i >= n + 3 || g.writeSince) return;
    if (i >= n) return setFeel(i - n, value);
    if (!appliesAt(i)) return;
    g.aim = i;
    g.stillUntil = GetTickCount64() + kStillMs;
    fx::SlotState& cur = g_chain.slots[g.activeSlot];
    if (cur.effectId == "chop" && i == 0) {
        if (!cur.sequence.enabled && valueAt(i) == value) return tellPopup();
        if (cur.sequence.enabled && g.activeSlot < g_chopDrafts.size()) g_chopDrafts[g.activeSlot] = cur.sequence;
        cur.sequence = fx::Sequence::make(false, value);
    } else if (auto* curve = envelopeOfSlot(g.activeSlot); i == 0 && curve && curve->drawn) {
        *curve = {};
    } else if (valueAt(i) == value) return tellPopup();
    valueAt(i) = value;
    if (cur.effectId == "rhythm" && i < 2) valueAt(0) = (std::min)(valueAt(0), valueAt(1));
    refresh();
}

void turn(size_t i, int32_t notches)
{
    const size_t n = effect().controls.size();
    if (i >= n + 3) return;
    if (i >= n) return turnFeel(i - n, notches);
    set(i, fx::turned(controlAt(i), valueAt(i), notches));
}

void presetPick(size_t index)
{
    if (index >= g_presets.size() || g.writeSince) return;
    g_chain = g_presets[index].chain;
    g_chain.presetName = g_presets[index].name;
    ensureValidChain();
    g_chopDrafts.assign(g_chain.slots.size(), {});
    g.activeSlot = 0;
    g.editingSlot = SIZE_MAX;
    g.aim = effect().main;
    refresh();
    placeNow();
}

void __cdecl runPresetActionLater(void* raw)
{
    const int action = static_cast<int>(reinterpret_cast<intptr_t>(raw));
    if (g.writeSince) return;
    const bool zh = isZh();

    if (action == 0) { // Save as...
        std::string name;
        const wchar_t* ttl = zh ? L"\u53E6\u5B58\u4E3A\u9884\u8BBE" : L"Save Preset As";
        const wchar_t* msg = zh ? L"\u9884\u8BBE\u540D\u79F0\uFF1A" : L"Preset name:";
        if (!promptPresetName(ttl, msg, defaultPresetSuggestion(), name)) return;
        if (fx::findPreset(g_presets, name) != nullptr) {
            const std::wstring wname = utf8ToWide(name);
            const std::wstring body = zh ? (L"\u9884\u8BBE\u201C" + wname + L"\u201D\u5DF2\u5B58\u5728\uFF0C\u662F\u5426\u8986\u76D6\uFF1F")
                                         : (L"Overwrite existing preset \"" + wname + L"\"?");
            const wchar_t* cttl = zh ? L"\u8986\u76D6\u9884\u8BBE" : L"Overwrite Preset";
            if (MessageBoxW(ownerHwnd(), body.c_str(), cttl, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
        }
        if (fx::upsertPreset(g_presets, name, g_chain)) {
            g_chain.presetName = name;
            savePresets();
            if (g.viewer) tellPopup();
        }
        return;
    }

    if (action == 1) { // Update
        if (g_chain.presetName.empty()) return;
        if (fx::upsertPreset(g_presets, g_chain.presetName, g_chain)) {
            savePresets();
            if (g.viewer) tellPopup();
        }
        return;
    }

    if (action == 2) { // Rename...
        if (g_chain.presetName.empty()) return;
        std::string nextName;
        const wchar_t* ttl = zh ? L"\u91CD\u547D\u540D\u9884\u8BBE" : L"Rename Preset";
        const wchar_t* msg = zh ? L"\u65B0\u540D\u79F0\uFF1A" : L"New name:";
        if (!promptPresetName(ttl, msg, g_chain.presetName, nextName)) return;
        if (nextName == g_chain.presetName) return;
        if (!fx::renamePreset(g_presets, g_chain.presetName, nextName)) {
            const std::wstring wname = utf8ToWide(nextName);
            const std::wstring body = zh ? (L"\u540D\u79F0\u201C" + wname + L"\u201D\u5DF2\u88AB\u5360\u7528\u3002")
                                         : (L"A preset named \"" + wname + L"\" already exists.");
            MessageBoxW(ownerHwnd(), body.c_str(), ttl, MB_OK | MB_ICONWARNING);
            return;
        }
        g_chain.presetName = nextName;
        savePresets();
        if (g.viewer) tellPopup();
        return;
    }

    if (action == 3) { // Delete
        if (g_chain.presetName.empty()) return;
        const std::wstring wname = utf8ToWide(g_chain.presetName);
        const std::wstring body = zh ? (L"\u5220\u9664\u9884\u8BBE\u201C" + wname + L"\u201D\uFF1F\u5F53\u524D\u6548\u679C\u94FE\u4F1A\u4FDD\u7559\u3002")
                                     : (L"Delete preset \"" + wname + L"\"? The active chain will remain loaded.");
        const wchar_t* cttl = zh ? L"\u5220\u9664\u9884\u8BBE" : L"Delete Preset";
        if (MessageBoxW(ownerHwnd(), body.c_str(), cttl, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
        if (fx::deletePreset(g_presets, g_chain.presetName)) {
            g_chain.presetName.clear();
            savePresets();
            if (g.viewer) tellPopup();
        }
    }
}

void presetAction(int action)
{
    if (g.writeSince) return;
    H->postToUi(H, &runPresetActionLater, reinterpret_cast<void*>(static_cast<intptr_t>(action)));
}

void copyChain()
{
    setClipboardText(fx::serializeChain(g_chain));
}

void pasteChain()
{
    if (g.writeSince) return;
    const std::string text = getClipboardText();
    if (text.empty()) return;
    fx::ChainState parsed;
    if (fx::parseChain(text, parsed)) {
        g_chain = std::move(parsed);
        ensureValidChain();
        syncPresetNameAfterReplace();
        g_chopDrafts.assign(g_chain.slots.size(), {});
        g.activeSlot = 0;
        g.editingSlot = SIZE_MAX;
        g.aim = effect().main;
        refresh();
        placeNow();
        return;
    }
    fx::SlotState slot;
    if (fx::parseSlot(text, slot) && g_chain.slots.size() < fx::kMaxChainSlots) {
        g_chain.slots.push_back(std::move(slot));
        g_chopDrafts.emplace_back();
        g.activeSlot = g_chain.slots.size() - 1;
        g.aim = effect().main;
        refresh();
        placeNow();
    }
}

void copySlot(size_t slot)
{
    if (slot >= g_chain.slots.size()) return;
    setClipboardText(fx::serializeSlot(g_chain.slots[slot]));
}

void pasteSlot(size_t slot)
{
    if (slot >= g_chain.slots.size() || g.writeSince) return;
    fx::SlotState parsed;
    if (!fx::parseSlot(getClipboardText(), parsed)) return;
    const bool wasCollapsed = g_chain.slots[slot].collapsed;
    const bool effectChanged = g_chain.slots[slot].effectId != parsed.effectId;
    parsed.collapsed = wasCollapsed;
    g_chain.slots[slot] = std::move(parsed);
    if (slot < g_chopDrafts.size()) g_chopDrafts[slot] = {};
    if (effectChanged && g.editingSlot == slot) g.editingSlot = SIZE_MAX;
    g.activeSlot = slot;
    const size_t maxAim = effect().controls.size() + 3;
    if (g.aim >= maxAim || !appliesAt(g.aim)) g.aim = effect().main;
    refresh();
    placeNow();
}

void copySteps(size_t slot, int32_t pageStart)
{
    if (slot >= g_chain.slots.size()) return;
    if (!fx::usesSequence(g_chain.slots[slot].effectId)) return;
    setClipboardText(fx::serializeStepsPage(g_chain.slots[slot].sequence, pageStart));
}

void pasteSteps(size_t slot, int32_t pageStart)
{
    if (slot >= g_chain.slots.size() || g.writeSince) return;
    if (!fx::usesSequence(g_chain.slots[slot].effectId)) return;
    fx::StepsPage page;
    if (!fx::parseStepsPage(getClipboardText(), page)) return;
    if (fx::applyStepsPage(g_chain.slots[slot].sequence, pageStart, page) > 0) {
        g_chain.slots[slot].sequence.enabled = true;
        g.stillUntil = GetTickCount64() + kStillMs;
        refresh();
    }
}

void dice()
{
    if (g.writeSince) return;
    ++g_seed;
    refresh();
}

// The box in quarter notes, from a whole beat on when an ornament stands before it.
void loopSpan(double& left, double& right)
{
    left  = g.input.box.start / kPpq;
    right = g.input.box.end / kPpq;
    if (!g.result.notes.empty() && g.result.notes.front().startTicks < g.input.box.start) left = std::floor(g.result.notes.front().startTicks / kPpq);
}

bool cursorInSight()
{
    cb::EditCtx* ctx = ev::activeContext(g.viewer);
    CuRect shown{};
    PxRect r;
    const double at = fxlisten::position() * kPpq;
    return ctx && g_services.popup->space(viewOf(g.viewer), &shown, nullptr) == CU_POPUP_OK && areaOf(ctx, at, at + 1.0, 0, 0, r) &&
           r.l >= pxOf(shown).l && r.l < pxOf(shown).r;
}

void __cdecl loopLater(void*)                           // the mouse may still hold the popup
{
    if (!g.viewer || g.writeSince || fxlisten::pending()) return;
    if (fxlisten::looping()) {
        fxlisten::loopEnds();
    } else if (fxlisten::look() && !fxlisten::recording() && !locked()) {
        loopSpan(g.loopLeft, g.loopRight);
        fxlisten::loop(g.loopLeft, g.loopRight, cursorInSight());
    }
    tellPopup();
}
void loop() { H->postToUi(H, &loopLater, nullptr); }

void key(uint32_t vk)
{
    if (vk >= '1' && vk <= '4') {
        const auto& list = fx::effects();
        const size_t start = size_t(std::find(list.begin(), list.end(), &effect()) - list.begin()) / 4 * 4;
        return choose(start + vk - '1');
    }
    const size_t n = effect().controls.size() + 3;
    switch (vk) {
    case VK_RETURN: return make();
    case VK_ESCAPE: return fxpopup::close();
    case VK_UP:     return turn(g.aim, 1);
    case VK_DOWN:   return turn(g.aim, -1);
    case VK_LEFT:
    case VK_RIGHT:
        const auto order = fx::displayOrder(effect());
        const auto start = size_t(std::find(order.begin(), order.end(), g.aim) - order.begin());
        for (size_t i = 1; i <= n; ++i) {
            const size_t to = order[(start + (vk == VK_RIGHT ? i : n - i)) % n];
            if (appliesAt(to)) return aim(to);
        }
    }
}

void tick()
{
    if (!g.viewer) return;
    CuRect shownRect{}, windowRect{};
    if (g_services.popup->space(viewOf(g.viewer), &shownRect, &windowRect) != CU_POPUP_OK) return fxpopup::close();
    if (shownRect.w <= 0.0f || shownRect.h <= 0.0f) {   // behind another tab: what is heard goes on, and ends when he stops
        fxpopup::hide();
        fxlisten::look();
        if (fxlisten::inPart() && !listen()) return;
        fxlisten::loopFollows(g.loopLeft, g.loopRight);
        return;
    }
    const PxRect shown = pxOf(shownRect), window = pxOf(windowRect);

    rt::ShownRange range;
    const bool there = rt::rangeShown(g.viewer, range);
    bool moved = false;
    if (there && !(range == g.range)) {                 // a new box, or an edge of it was moved
        g.range = range;
        g.bySelection = g.everyRow = false;
        g.seenHigh = g.seenLow - 1;
        moved = true;
    }
    if (const bool inRange = there && !g.bySelection; inRange != g.inRange) {
        g.inRange = inRange;
        repaint();                                      // the frame around the box comes or goes
    }
    const bool slow = ++g.ticks % kSlowTicks == 0;      // the scale and the colours change without telling
    if ((slow || moved) && fxnotes::activePart(g_services, viewOf(g.viewer)) != g.part.part) g.stale = true;
    const bool mightLoop = !fxlisten::recording() && !locked();
    fxlisten::look();
    if (fxlisten::inPart() && !listen()) return;        // before the part is read: he may have taken the notes back
    const bool anew = g.stale && !fxlisten::inPart();   // while they are in it, the part as it was before counts
    if ((anew || moved || slow) && !gather(shown, anew)) return fxpopup::close();
    if (g.writeSince) tryWrite();
    if (g.viewer && !g.writeSince && !listen()) return;
    if (g.viewer && fxlisten::looping()) {
        if (!mouseHeld()) loopSpan(g.loopLeft, g.loopRight);
        if (!fxlisten::loopFollows(g.loopLeft, g.loopRight)) tellPopup();
    }
    if (g.viewer && mightLoop != (!fxlisten::recording() && !locked())) tellPopup();
    if (g.viewer) placePopup(shown, window);
}

void closed()                                           // the popup is gone, whoever closed it
{
    rt::setNoteHidden(nullptr);
    fxlisten::over();
    repaintAll();
    g = {};
    saveChain();
}

// Cancel audition through the same path as Escape. No call to the part writer.
void capture()
{
    if (g.writeSince || g.result.empty() || !g_config.capture) return;
    if (g_config.capture(g.result.notes)) fxpopup::close();
}

void changeSequence(const fx::Sequence& seq)
{
    const size_t slot = g.editingSlot < g_chain.slots.size() ? g.editingSlot : g.activeSlot;
    auto* target = sequenceOfSlot(slot);
    if (!target || g.writeSince || *target == seq) return;
    *target = seq;
    g.stillUntil = GetTickCount64() + kStillMs;
    refresh();
}
void changeCurve(const fx::Envelope& shape)
{
    const size_t slot = g.editingSlot < g_chain.slots.size() ? g.editingSlot : g.activeSlot;
    auto* target = envelopeOfSlot(slot);
    if (!target || g.writeSince || *target == shape) return;
    *target = shape;
    g.stillUntil = GetTickCount64() + kStillMs;
    refresh();
}

fxpopup::Actions makeActions()
{
    fxpopup::Actions a{};
    a.choose       = choose;
    a.aim          = aim;
    a.turn         = turn;
    a.set          = set;
    a.dice         = dice;
    a.loop         = loop;
    a.make         = make;
    a.capture      = capture;
    a.sequence     = changeSequence;
    a.curve        = changeCurve;
    a.key          = key;
    a.tick         = tick;
    a.closed       = closed;
    a.compare      = compare;
    a.selectSlot   = selectSlot;
    a.slotChoose   = slotChoose;
    a.slotBypass   = slotBypass;
    a.slotMove     = slotMove;
    a.slotCollapse = slotCollapse;
    a.slotRemove   = slotRemove;
    a.slotEditor   = slotEditor;
    a.addSlot      = addSlot;
    a.setFeel      = setFeel;
    a.turnFeel     = turnFeel;
    a.presetPick   = presetPick;
    a.presetAction = presetAction;
    a.copyChain    = copyChain;
    a.pasteChain   = pasteChain;
    a.copySlot     = copySlot;
    a.pasteSlot    = pasteSlot;
    a.copySteps    = copySteps;
    a.pasteSteps   = pasteSteps;
    return a;
}

void paintImpl(cb::PortDevice* port, const int32_t* dirty)
{
    pa::Pass pass;
    if (!pa::begin(port, pass) || !me::drawsRectangularNotes(g.viewer)) return;
    const PxRect dirtyR{ dirty[0], dirty[1], dirty[2], dirty[3] };
    std::vector<PxRect> rects;
    if (!g.pieces.empty() && me::noteRects(g.viewer, g.pieces, rects)) ghost::paint(pass, g.viewer, g.pieces, rects, dirtyR, ghost::kSolidLook);
    if (!g.ghosts.empty() && me::noteRects(g.viewer, g.ghosts, rects)) ghost::paint(pass, g.viewer, g.ghosts, rects, dirtyR);
    cb::EditCtx* ctx = g.inRange ? nullptr : ev::activeContext(g.viewer);
    PxRect box;
    if (ctx && boxArea(ctx, box)) {                     // Cubase shows none: the box of selected notes, or of a range that is gone
        constexpr uint16_t kFrame16[4] = { 0xFFFF, 0xFFFF, 0xFFFF, 0xB000 };
        const int32_t rect[4] = { box.l, box.t, box.r, box.b };
        pa::frameRectClipped(pass, rect, rect, kFrame16, 1);
    }
}

bool paintSeh(cb::PortDevice* port, const int32_t* dirty)
{
    __try {
        paintImpl(port, dirty);
        return true;
    } __except (cb::recordFault(GetExceptionCode()), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The popup is closed, but the notes that were heard could not be taken out again.
void notesStay()
{
    CuRect shown{};
    if (!g_used || !g_config.refused || g_services.popup->space(viewOf(g_used), &shown, nullptr) != CU_POPUP_OK || shown.w <= 0.0f) return;
    const PxRect r = pxOf(shown);
    const int32_t at[2] = { (r.l + r.r) / 2, (r.t + r.b) / 2 };
    g_config.refused(g_used, at, Refused::Kept);
}

void __cdecl closeLater(void*) { fxpopup::close(); }

} // namespace

bool start(const CuHost* host, const Config& c)
{
    H = host;
    g_config = c;
    const char* missing = nullptr;
    if (!fxnotes::find(host, g_services, missing)) {
        H->log(H, CU_LOG_WARN, "note effects: not available, this core or Cubase build has no %s", missing);
        return false;
    }

    g_presets.clear();
    if (const std::string presetText = readSetting(H, kPresetsKey); !presetText.empty()) {
        fx::parsePresets(presetText, g_presets);
    }
    g_savedPresets = fx::serializePresets(g_presets);

    g_chain = {};
    bool loadedChain = false;
    if (const std::string chainText = readSetting(H, kChainKey); !chainText.empty()) {
        loadedChain = fx::parseChain(chainText, g_chain);
    }
    if (!loadedChain) {
        g_chain = fx::migrateLegacy(
            readSetting(H, kMemoryKey),
            readSetting(H, kChopGrid),
            readSetting(H, kArpGrid),
            readSetting(H, kShapeCurve),
            readSetting(H, kVelocityCurve),
            readSetting(H, kWarpCurve));
    }
    ensureValidChain();
    if (!g_chain.presetName.empty() && !fx::findPreset(g_presets, g_chain.presetName)) {
        g_chain.presetName.clear();
    }
    g_chopDrafts.assign(g_chain.slots.size(), {});
    g_savedChain = fx::serializeChain(g_chain);

    fxlisten::start(host, g_services, &notesStay);
    g_ready = true;
    H->log(H, CU_LOG_INFO, "note effects: ready, %zu effects, %zu presets", fx::effects().size(), g_presets.size());
    return true;
}

void stop()
{
    fxpopup::close();
    fxlisten::stop();
    g_ready = false;
    g_used  = nullptr;
    g_wrote = {};
}

Toggled toggle(cb::Viewer* pointed)
{
    if (!g_ready || fxlisten::pending()) return Toggled::NotHere;
    if (g.viewer) {
        fxpopup::close();
        return Toggled::Closed;
    }
    cb::Viewer* v = pointed ? pointed : g_used;
    CuRect shown{};
    if (!v || !me::isKeyEditor(v) || g_services.popup->space(viewOf(v), &shown, nullptr) != CU_POPUP_OK || shown.w <= 0.0f || !me::ensureScratchNote()) return Toggled::NotHere;

    Session s;
    s.viewer = v;
    if (!fxnotes::read(g_services, viewOf(v), s.part)) return Toggled::NotHere;
    s.inRange = rt::rangeShown(v, s.range);
    if (!s.inRange) {
        s.bySelection = true;
        s.chosen = s.part.selected;
        if (s.chosen.empty()) return Toggled::NothingChosen;
    }
    s.stale = false;
    s.activeSlot = 0;
    s.editingSlot = SIZE_MAX;
    ensureValidChain();
    s.aim = effectOfSlot(0).main;
    g = std::move(s);
    if (!fxpopup::open(H, g_services.popup, viewOf(v), makeActions())) {
        g = {};
        H->log(H, CU_LOG_WARN, "note effects: the popup could not be opened");
        return Toggled::NotHere;
    }
    rt::setNoteHidden(&noteHidden);
    if (!gather(pxOf(shown), false)) {
        fxpopup::close();
        return Toggled::NothingChosen;
    }
    tick();                                             // to its place at once
    return Toggled::Opened;
}

void editorUsed(cb::Viewer* v) { if (g_ready) g_used = v; }

bool mouseDown(cb::Viewer* v, const int32_t* ptXY)
{
    if (!g_ready || !v || !ptXY || !down(VK_LBUTTON) || down(VK_SHIFT) || down(VK_CONTROL) || down(VK_MENU)) return false;
    const auto in = [&](const PxRect& r) { return ptXY[0] >= r.l && ptXY[0] < r.r && ptXY[1] >= r.t && ptXY[1] < r.b; };
    if (v == g_wrote.viewer && GetTickCount64() < g_wrote.until && in(g_wrote.box)) return true;
    if (v != g.viewer) return false;
    cb::EditCtx* ctx = ev::activeContext(v);
    PxRect box;
    if (!ctx || !boxArea(ctx, box) || !in(box)) return false;
    if (g.inRange && (ptXY[0] - box.l <= kRangeEdge || box.r - ptXY[0] <= kRangeEdge)) return false;   // Cubase moves its start or end
    make();
    return true;
}

void paintOver(cb::Viewer* v, cb::PortDevice* port, const int32_t* dirty)
{
    if (!g_ready) return;
    if (!g_used && me::isKeyEditor(v)) g_used = v;
    if (v != g.viewer || !port || !dirty || paintSeh(port, dirty)) return;
    H->log(H, CU_LOG_ERROR, "note effects: off for this session: exception 0x%08lX in the painting", static_cast<unsigned long>(cb::lastFault()));
    g_ready = false;
    H->postToUi(H, &closeLater, nullptr);
}

void viewerGone(cb::Viewer* v)
{
    if (!v) return;
    if (v == g_used) g_used = nullptr;
    if (v == g_wrote.viewer) g_wrote = {};
    if (v != g.viewer) return;
    g.viewer = nullptr;                                 // nothing is repainted in it any more
    fxpopup::close();
}

void projectChanged()
{
    if (g.viewer) fxpopup::close();
    fxlisten::projectChanged();
}
void editStep()       { g.stale = true; }
bool openIn(cb::Viewer* v) { return v && v == g.viewer; }

} // namespace cuantify::fxui
