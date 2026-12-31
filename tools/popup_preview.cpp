// Offline dev renderer for cuantify's note-effects stacked-card popup (no Cubase needed).
// Usage:
//   cuantify-popup-preview.exe [--cubase-dir <dir>] [--lang <zh|en>] [--out <dir>] [--scale 1.0]

#include <windows.h>
#include <objbase.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "childview.h"
#include "effects/effects.h"
#include "effects/grid_editor.h"
#include "effects/popup_layout.h"
#include "effects_popup.h"
#include "host.h"
#include "log.h"
#include "runtime.h"
#include "style.h"
#include "tooltip.h"

namespace {

constexpr wchar_t kOwnerWindowClass[] = L"CuantifyPopupPreviewOwner";
constexpr float kViewportW = 1280.f;
constexpr float kViewportH = 800.f;
constexpr int32_t kPopupX = 40;
constexpr int32_t kPopupY = 40;

struct MonitorPick {
    UINT targetDpi = 96;
    bool found = false;
    RECT workArea{};
};

using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int /*MONITOR_DPI_TYPE*/, UINT*, UINT*);

GetDpiForMonitorFn resolveGetDpiForMonitor()
{
    static GetDpiForMonitorFn fn = []() -> GetDpiForMonitorFn {
        HMODULE shcore = LoadLibraryW(L"shcore.dll");
        return shcore ? reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(shcore, "GetDpiForMonitor")) : nullptr;
    }();
    return fn;
}

BOOL CALLBACK enumMonitorProc(HMONITOR hMon, HDC, LPRECT, LPARAM lp)
{
    auto* pick = reinterpret_cast<MonitorPick*>(lp);
    auto getDpi = resolveGetDpiForMonitor();
    if (!getDpi) return FALSE;
    UINT dx = 0, dy = 0;
    if (SUCCEEDED(getDpi(hMon, 0 /*MDT_EFFECTIVE_DPI*/, &dx, &dy)) && dx == pick->targetDpi) {
        MONITORINFO mi{ sizeof mi };
        if (GetMonitorInfoW(hMon, &mi)) {
            pick->found = true;
            pick->workArea = mi.rcWork;
            return FALSE;
        }
    }
    return TRUE;
}

void computeWindowBounds(UINT targetDpi, float dipW, float dipH, DWORD style, DWORD exStyle,
                         int& x, int& y, int& winW, int& winH, UINT& actualDpi)
{
    MonitorPick pick{ targetDpi };
    EnumDisplayMonitors(nullptr, nullptr, enumMonitorProc, reinterpret_cast<LPARAM>(&pick));
    if (pick.found) {
        x = pick.workArea.left + 40;
        y = pick.workArea.top + 40;
        actualDpi = targetDpi;
    } else {
        x = CW_USEDEFAULT;
        y = CW_USEDEFAULT;
        actualDpi = GetDpiForSystem();
    }
    float scale = actualDpi ? actualDpi / 96.f : 1.f;
    int physW = std::max(1, (int)std::lround(dipW * scale));
    int physH = std::max(1, (int)std::lround(dipH * scale));
    RECT wr{ 0, 0, physW, physH };
    AdjustWindowRectExForDpi(&wr, style, FALSE, exStyle, actualDpi ? actualDpi : 96);
    winW = wr.right - wr.left;
    winH = wr.bottom - wr.top;
}

void resizeWindowClient(HWND hwnd, float dipW, float dipH)
{
    UINT dpi = GetDpiForWindow(hwnd);
    float scale = dpi ? dpi / 96.f : 1.f;
    int physW = std::max(1, (int)std::lround(dipW * scale));
    int physH = std::max(1, (int)std::lround(dipH * scale));
    RECT wr{ 0, 0, physW, physH };
    AdjustWindowRectExForDpi(&wr, (DWORD)GetWindowLongW(hwnd, GWL_STYLE), FALSE,
                             (DWORD)GetWindowLongW(hwnd, GWL_EXSTYLE), dpi ? dpi : 96);
    SetWindowPos(hwnd, nullptr, 0, 0, wr.right - wr.left, wr.bottom - wr.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void printUsage()
{
    fprintf(stderr,
            "Usage: cuantify-popup-preview.exe [--cubase-dir <dir>] [--lang <zh|en>] [--out <dir>] [--scale <float>]\n");
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    using namespace cuantify;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    std::wstring cubaseDir = L"C:/Program Files/Steinberg/Cubase 16";
    std::string lang = "en";
    std::wstring outDir = L"preview-out";
    float scaleReq = 1.0f;

    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--cubase-dir" && i + 1 < argc) {
            cubaseDir = argv[++i];
        } else if (a == L"--lang" && i + 1 < argc) {
            std::string l = cucu::narrow(argv[++i]);
            if (l != "zh" && l != "en") {
                fprintf(stderr, "Invalid --lang '%s' (expected zh or en)\n", l.c_str());
                return 2;
            }
            lang = l;
        } else if (a == L"--out" && i + 1 < argc) {
            outDir = argv[++i];
        } else if (a == L"--scale" && i + 1 < argc) {
            scaleReq = std::max(0.25f, (float)_wtof(argv[++i]));
        } else if (a == L"--help" || a == L"-h") {
            printUsage();
            return 0;
        } else {
            fprintf(stderr, "Unknown or incomplete option: %s\n", cucu::narrow(a).c_str());
            printUsage();
            return 2;
        }
    }

    auto t0 = std::chrono::steady_clock::now();

    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    if (ec) {
        fprintf(stderr, "Cannot create output dir %s: %s\n", cucu::narrow(outDir).c_str(), ec.message().c_str());
        if (SUCCEEDED(comHr)) CoUninitialize();
        return 1;
    }

    wchar_t tmpRoot[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmpRoot);
    std::wstring tempDataDir = std::wstring(tmpRoot) + L"cuantify-popup-preview-" + std::to_wstring(GetCurrentProcessId());
    std::filesystem::create_directories(tempDataDir, ec);

    cucu::setDataDir(tempDataDir);
    cucu::logInit();

    preview::setUiLanguageCode(lang == "zh" ? 9 : 0);
    cucu::style::setCubaseDir(cubaseDir);
    cucu::style::load();
    cucu::childview::start();

    WNDCLASSEXW wc{ sizeof wc };
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kOwnerWindowClass;
    RegisterClassExW(&wc);

    UINT targetDpi = (UINT)std::max(24l, std::lround(scaleReq * 96.0));
    int wx = 0, wy = 0, ww = 0, wh = 0;
    UINT expectedDpi = 96;
    computeWindowBounds(targetDpi, kViewportW, kViewportH, WS_OVERLAPPEDWINDOW, 0, wx, wy, ww, wh, expectedDpi);

    HWND ownerHwnd = CreateWindowExW(0, kOwnerWindowClass, L"Cuantify Popup Preview Owner", WS_OVERLAPPEDWINDOW,
                                     wx, wy, ww, wh, nullptr, nullptr, wc.hInstance, nullptr);
    if (!ownerHwnd) {
        fprintf(stderr, "CreateWindowExW failed (%lu)\n", GetLastError());
        cucu::childview::shutdown();
        cucu::logShutdown();
        std::filesystem::remove_all(tempDataDir, ec);
        if (SUCCEEDED(comHr)) CoUninitialize();
        return 1;
    }

    UINT actualDpi = GetDpiForWindow(ownerHwnd);
    float actualScale = actualDpi ? actualDpi / 96.f : 1.f;
    if (actualDpi != targetDpi) resizeWindowClient(ownerHwnd, kViewportW, kViewportH);
    printf("Monitor DPI: %u (scale %.2f, requested %.2f), lang=%s\n",
           actualDpi, actualScale, scaleReq, lang.c_str());

    preview::PreviewHost host;
    host.setVirtualInput(true);
    const CuHost* H = host.initStandalone(ownerHwnd, "cuantify", lang, kViewportW, kViewportH);
    const CuPopupApi* api = cuGetPopupApi(H);
    if (!api) {
        fprintf(stderr, "cuGetPopupApi failed\n");
        DestroyWindow(ownerHwnd);
        cucu::childview::shutdown();
        cucu::logShutdown();
        std::filesystem::remove_all(tempDataDir, ec);
        if (SUCCEEDED(comHr)) CoUninitialize();
        return 1;
    }
    CuView view = host.mockView();

    static fxpopup::View g_currentView;
    static fx::Sequence g_seqChop;
    static fx::Sequence g_seqArp;
    static fx::Envelope g_envWarp;
    static fx::Envelope g_envVel;

    fxpopup::Actions actions{};
    actions.aim = [](size_t c) {
        g_currentView.activeControl = c;
        fxpopup::show(g_currentView);
    };
    actions.selectSlot = [](size_t s) {
        if (s < g_currentView.slots.size()) {
            g_currentView.activeSlot = s;
            fxpopup::show(g_currentView);
        }
    };
    actions.slotEditor = [](size_t slot, bool open) {
        for (size_t i = 0; i < g_currentView.slots.size(); ++i) {
            g_currentView.slots[i].editorOpen = (i == slot && open);
        }
        fxpopup::show(g_currentView);
    };
    actions.sequence = [](const fx::Sequence& s) {
        g_seqChop = s;
        fxpopup::show(g_currentView);
    };
    actions.curve = [](const fx::Envelope& e) {
        g_envWarp = e;
        fxpopup::show(g_currentView);
    };
    actions.compare = [](bool orig) {
        g_currentView.original = orig;
        fxpopup::show(g_currentView);
    };

    if (!fxpopup::open(H, api, view, actions)) {
        fprintf(stderr, "fxpopup::open failed\n");
        DestroyWindow(ownerHwnd);
        cucu::childview::shutdown();
        cucu::logShutdown();
        std::filesystem::remove_all(tempDataDir, ec);
        if (SUCCEEDED(comHr)) CoUninitialize();
        return 1;
    }

    auto makeSlot = [&](const char* id, bool bypassed = false, bool collapsed = false, bool editorOpen = false) {
        fxpopup::SlotView s;
        s.effect = fx::findEffect(id);
        s.values = fx::initialValues(*s.effect);
        s.applies.assign(s.effect->controls.size(), true);
        s.bypassed = bypassed;
        s.collapsed = collapsed;
        s.editorOpen = editorOpen;
        if (std::string_view(id) == "chop") s.sequence = &g_seqChop;
        else if (std::string_view(id) == "arp") s.sequence = &g_seqArp;
        else if (std::string_view(id) == "warp") s.curve = &g_envWarp;
        else if (std::string_view(id) == "velocity") s.curve = &g_envVel;
        return s;
    };

    auto makeBaseView = [&]() {
        fxpopup::View v;
        v.feel = { 0.0, 0.0, 0.0 };
        v.activeSlot = 0;
        v.activeControl = 0;
        v.original = false;
        v.limited = false;
        v.dice = false;
        v.loop = false;
        v.mayLoop = true;
        v.replaced = 8;
        v.made = 24;
        return v;
    };

    bool ok = true;
    auto saveShot = [&](const std::string& name) {
        fxpopup::show(g_currentView);
        fxpopup::place(view, kPopupX, kPopupY);
        std::wstring p = (std::filesystem::path(outDir) / cucu::widen(name + ".png")).wstring();
        UINT w = 0, h = 0;
        if (!host.renderPopupsComposited(p, 0, &w, &h)) {
            fprintf(stderr, "Failed to render %s\n", name.c_str());
            ok = false;
            return;
        }
        printf("Saved %s.png (%ux%u)\n", name.c_str(), w, h);
    };

    g_seqChop = fx::Sequence::make(false, fx::patternBits("1001001001001010"));
    g_seqChop.enabled = true;
    g_seqChop.hits[3].level = 75;
    g_seqChop.hits[6].level = 125;
    g_seqChop.hits[6].gate = 80;
    g_seqChop.hits[9].gate = 45;
    g_seqChop.hits[12].accent = 1;
    g_seqChop.hits[12].level = 135;
    g_seqArp = fx::Sequence::make(true, 0.0);
    g_envWarp = {};
    g_envVel = {};

    const std::vector<fxpopup::PresetItem> samplePresets = {
        { "Gentle Harmony", 1, false },
        { "Chop + Vel",     3, true  },
        { "Bouncy Arp",     2, false },
        { "Full Groove",    4, false },
    };

    // 1. 01-single-harmony.png — 1 slot (Harmony), quiet 4-param view
    g_seqChop.enabled = false;
    g_currentView = makeBaseView();
    g_currentView.slots = { makeSlot("harmony") };
    g_currentView.activeControl = g_currentView.slots[0].effect->main;
    g_currentView.replaced = 0;
    g_currentView.made = 8;
    saveShot("01-single-harmony");

    // 2. 02-single-chop.png — 1 slot (Chop), 8 params
    g_currentView = makeBaseView();
    g_currentView.slots = { makeSlot("chop") };
    g_currentView.activeControl = g_currentView.slots[0].effect->main;
    g_currentView.replaced = 8;
    g_currentView.made = 32;
    saveShot("02-single-chop");

    // 3. 03-single-chop-grid.png — 1 slot (Chop) with inline Pattern Editor grid open
    g_seqChop.enabled = true;
    g_currentView = makeBaseView();
    g_currentView.slots = { makeSlot("chop", false, false, true) };
    g_currentView.activeControl = 0;
    g_currentView.replaced = 8;
    g_currentView.made = 36;
    saveShot("03-single-chop-grid");

    // 4. 04-chain-3-bypass.png — 3 slots (Chop active + Harmony bypassed + Velocity active, presetName="Chop + Vel", dirty)
    g_seqChop.enabled = false;
    g_currentView = makeBaseView();
    g_currentView.slots = {
        makeSlot("chop", false, false, false),
        makeSlot("harmony", true, false, false),
        makeSlot("velocity", false, false, false),
    };
    g_currentView.presetName = "Chop + Vel";
    g_currentView.presetDirty = true;
    g_currentView.presets = samplePresets;
    g_currentView.feel = { 10.0, 15.0, 20.0 };
    g_currentView.dice = true;
    g_currentView.replaced = 8;
    g_currentView.made = 48;
    saveShot("04-chain-3-bypass");

    // 5. 05-chain-3-grid-open.png — 3 slots with Chop inline grid open
    g_seqChop.enabled = true;
    g_currentView = makeBaseView();
    g_currentView.slots = {
        makeSlot("chop", false, false, true),
        makeSlot("harmony", true, false, false),
        makeSlot("velocity", false, false, false),
    };
    g_currentView.presetName = "Chop + Vel";
    g_currentView.presetDirty = false;
    g_currentView.presets = samplePresets;
    g_currentView.dice = true;
    g_currentView.replaced = 8;
    g_currentView.made = 48;
    saveShot("05-chain-3-grid-open");

    // 6. 06-chain-4-heavy.png — 4 heavy slots (Chop + Arp + Run + Roll, all expanded, add disabled showing Max 4)
    g_seqChop.enabled = false;
    g_currentView = makeBaseView();
    g_currentView.slots = {
        makeSlot("chop"),
        makeSlot("arp"),
        makeSlot("run"),
        makeSlot("roll"),
    };
    g_currentView.slots[0].values[5] = 85.0; // chance < 100
    g_currentView.dice = true;
    g_currentView.replaced = 8;
    g_currentView.made = 256;
    g_currentView.limited = true;
    saveShot("06-chain-4-heavy");

    // 7. 07-chain-4-compact.png — 4 slots (Chop expanded + Arp, Velocity, Bass collapsed with summary strips)
    g_currentView = makeBaseView();
    g_currentView.slots = {
        makeSlot("chop", false, false, false),
        makeSlot("arp", false, true, false),
        makeSlot("velocity", true, true, false),
        makeSlot("bass", false, true, false),
    };
    g_currentView.presetName = "Full Groove";
    g_currentView.presets = samplePresets;
    g_currentView.feel = { 5.0, 0.0, 15.0 };
    g_currentView.dice = true;
    g_currentView.replaced = 8;
    g_currentView.made = 40;
    saveShot("07-chain-4-compact");

    // 8. 08-chain-4-light.png — 4 light slots (Harmony + Rhythm + Velocity + Bass, all expanded)
    g_currentView = makeBaseView();
    g_currentView.slots = {
        makeSlot("harmony"),
        makeSlot("rhythm"),
        makeSlot("velocity"),
        makeSlot("bass"),
    };
    g_currentView.feel = { 0.0, 10.0, 25.0 };
    g_currentView.dice = true;
    g_currentView.replaced = 8;
    g_currentView.made = 36;
    saveShot("08-chain-4-light");

    // 9. 09-picker-3x5.png — 15-effect 3x5 picker open from a card header
    g_currentView = makeBaseView();
    g_currentView.slots = {
        makeSlot("chop"),
        makeSlot("harmony"),
    };
    g_currentView.replaced = 8;
    g_currentView.made = 32;
    fxpopup::show(g_currentView);
    fxpopup::place(view, kPopupX, kPopupY);
    fxpopup::openSlotPicker(0);
    {
        std::wstring p = (std::filesystem::path(outDir) / L"09-picker-3x5.png").wstring();
        UINT w = 0, h = 0;
        if (!host.renderPopupsComposited(p, 0, &w, &h)) {
            fprintf(stderr, "Failed to render 09-picker-3x5\n");
            ok = false;
        } else {
            printf("Saved 09-picker-3x5.png (%ux%u)\n", w, h);
        }
    }
    fxpopup::closeList();

    // 10. 10-preset-menu.png — Preset dropdown menu open
    g_currentView = makeBaseView();
    g_currentView.slots = {
        makeSlot("chop"),
        makeSlot("harmony"),
        makeSlot("velocity"),
    };
    g_currentView.presetName = "Chop + Vel";
    g_currentView.presetDirty = true;
    g_currentView.presets = samplePresets;
    g_currentView.replaced = 8;
    g_currentView.made = 48;
    fxpopup::show(g_currentView);
    fxpopup::place(view, kPopupX, kPopupY);
    fxpopup::openPresetMenu();
    {
        std::wstring p = (std::filesystem::path(outDir) / L"10-preset-menu.png").wstring();
        UINT w = 0, h = 0;
        if (!host.renderPopupsComposited(p, 0, &w, &h)) {
            fprintf(stderr, "Failed to render 10-preset-menu\n");
            ok = false;
        } else {
            printf("Saved 10-preset-menu.png (%ux%u)\n", w, h);
        }
    }
    fxpopup::closeList();

    // 11. 11-rename-check.png — 4-slot chain (Roll + Seed + Time Warp + Follow) verifying renamed labels
    g_currentView = makeBaseView();
    g_currentView.slots = {
        makeSlot("roll"),
        makeSlot("seed"),
        makeSlot("warp"),
        makeSlot("follow"),
    };
    g_currentView.feel = { 15.0, 25.0, 40.0 };
    g_currentView.activeSlot = 0;
    g_currentView.activeControl = 0;
    g_currentView.dice = true;
    g_currentView.presetName = "Rename Check";
    g_currentView.replaced = 8;
    g_currentView.made = 64;
    saveShot("11-rename-check");

    fxpopup::close();
    host.closeAllPopups();
    cucu::tooltip::shutdown();
    cucu::childview::shutdown();
    if (IsWindow(ownerHwnd)) DestroyWindow(ownerHwnd);
    cucu::logShutdown();
    std::filesystem::remove_all(tempDataDir, ec);
    if (SUCCEEDED(comHr)) CoUninitialize();

    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    printf("Elapsed: %lld ms\n", (long long)ms);
    return ok ? 0 : 1;
}
