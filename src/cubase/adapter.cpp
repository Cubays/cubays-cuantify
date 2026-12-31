// Start-up checks and hook installation of Cuantify's adapter, driven by the touchpoint table (touchpoints.cpp).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "adapter.h"

#include <cstring>
#include <string>
#include <cubays/service_internals.h>
#include "internal.h"
#include "midi_insert.h"
#include "../cuantify_logic.h"

namespace cuantify::cubase::detail {

const CuHost* g_host      = nullptr;
DWORD         g_lastFault = 0;
bool          g_scaleSlotsOk = false;
Resolved      g_sym{};

bool isExecutablePtr(const void* p)
{
    if (!p) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(p, &mbi, sizeof mbi)) return false;
    if (mbi.State != MEM_COMMIT) return false;
    constexpr DWORD kExec = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return (mbi.Protect & kExec) != 0 && (mbi.Protect & PAGE_GUARD) == 0;
}

bool checkVtableSlot(const void* vt, size_t slot, const char* what)
{
    if (!vt) {
        g_host->log(g_host, CU_LOG_ERROR, "vtable missing for %s", what);
        return false;
    }
    const void* fn = reinterpret_cast<const void* const*>(vt)[slot];
    if (!isExecutablePtr(fn)) {
        g_host->log(g_host, CU_LOG_ERROR, "vtable %s slot %zu (%p) is not executable", what, slot, fn);
        return false;
    }
    return true;
}

namespace {

// vtable(rtti, sub) once per distinct pair per init(): the core's lookup scans the image on every call, and the table
// names the same vtable in many rows (22 distinct pairs). A miss (null) is kept too, so every row sees the same answer.
struct VtableEntry { const char* rtti; uint32_t sub; const void* vt; };
constexpr size_t kVtableCacheMax = 32;
VtableEntry      g_vtableCache[kVtableCacheMax]{};
size_t           g_vtableCacheCount = 0;

// The vtable at the address its row names, when the RTTI data in front of it says it is that class and sub-object; else null.
const void* vtableAtKnownAddress(const char* rtti, uint32_t sub)
{
    using cubays::native::safeCopy;
    using cubays::native::safeRead;
    struct Locator { uint32_t signature, offset, cdOffset, type, hierarchy, self; };   // MSVC x64, signature 1: image offsets
    constexpr size_t kTypeName = 0x10;                                                  // TypeDescriptor -> decorated name
    const char* base = reinterpret_cast<const char*>(GetModuleHandleW(nullptr));
    for (size_t i = 0; i < tp::kTouchpointCount; ++i) {
        const tp::Touchpoint& t = tp::kTouchpoints[i];
        if (t.kind != tp::Kind::Rtti || !t.rva || t.sub != sub || std::strcmp(t.rtti, rtti) != 0) continue;
        const char* at = nullptr;
        Locator     l{};
        char        name[128];
        const size_t size = std::strlen(rtti) + 1;
        if (size > sizeof name || !safeRead(base + t.rva, -8, at) || !safeRead(at, 0, l)) return nullptr;
        if (l.signature != 1 || l.offset != sub || base + l.self != at) return nullptr;
        if (!safeCopy(base + l.type + kTypeName, name, size) || std::memcmp(name, rtti, size) != 0) return nullptr;
        return base + t.rva;
    }
    return nullptr;
}

} // namespace

const void* vtableOnce(const char* rtti, uint32_t sub)
{
    for (size_t i = 0; i < g_vtableCacheCount; ++i) {
        const VtableEntry& e = g_vtableCache[i];
        if (e.sub == sub && std::strcmp(e.rtti, rtti) == 0) return e.vt;
    }
    const void* vt = vtableAtKnownAddress(rtti, sub);
    if (!vt) vt = g_host->vtable(rtti, sub);
    if (g_vtableCacheCount < kVtableCacheMax) g_vtableCache[g_vtableCacheCount++] = { rtti, sub, vt };
    return vt;
}

} // namespace cuantify::cubase::detail

namespace cuantify::cubase {

using namespace detail;
using namespace tp;

namespace {

constexpr const char* kRttiViewerAdapter = ".?AVMidiViewerAdapter@Steinberg@@";

// The resolved symbols the units call, by map name.
struct SymSlot { const char* name; void** slot; };
const SymSlot kCalledSyms[] = {
    { "gMidiSetup",                                &g_sym.midiSetup },
    { "MidiNoteInsertionManipulator::insertNote",  &g_sym.insertNote },
    { "FString::assign",                           &g_sym.fstringAssign },
    { "MEditContext::getActive",                   &g_sym.getActiveCtx },
    { "MEditContext::partToProject",               &g_sym.partToProject },
    { "MEditContext::projectToPart",               &g_sym.projectToPart },
    { "MSelection::listeners",                     &g_sym.selListeners },
    { "ListenerList::add",                         &g_sym.listenerAdd },
    { "ListenerList::remove",                      &g_sym.listenerRemove },
    { "MTimeScale::pixelToTime",                   &g_sym.pixelToTime },
    { "MTimeScale::timeToPixel",                   &g_sym.timeToPixel },
    { "MTimePos::ctor",                            &g_sym.timePosCtor },
    { "MTimePos::dtor",                            &g_sym.timePosDtor },
    { "PMidiViewer::getEventColor",                &g_sym.getEventColor },
    { "MMidiNote::ctor",                           &g_sym.noteCtor },
    { "GTK::Brush::ctor",                          &g_sym.brushCtor },
    { "GTK::Pen::ctor",                            &g_sym.penCtor },
    { "GTK::PortDevice::fillRect",                 &g_sym.fillRect },
    { "GTK::PortDevice::frameRect",                &g_sym.frameRect },
    { "GTK::PortDevice::getClip",                  &g_sym.getClip },
    { "GTK::PortDevice::setClip",                  &g_sym.setClip },
    { "gTransposeDisplayFlag",                     &g_sym.transposeFlag },
    { "KeyAndDrumViewerEventImage::noteLabel",     &g_sym.noteLabel },
    { "FString::dtor",                             &g_sym.stringDtor },
    { "gFontManager",                              &g_sym.fontManager },
    { "UFont::ctor",                               &g_sym.ufontCtor },
    { "DrawDevice::destroyFont",                   &g_sym.destroyFont },
    { "UColorObj::dtor",                           &g_sym.ucolorObjDtor },
    { "DrawDevice::setFont",                       &g_sym.setFont },
    { "DrawDevice::drawText",                      &g_sym.drawText },
    { "DrawDevice::measureText",                   &g_sym.measureText },
};

// The symbols init() resolves and installHooks() hooks (the range tool part looks after its own rows: rt::start).
bool isHook(const Touchpoint& t) { return t.kind == Kind::Hook && t.check != Check::PatternFeature; }
bool isSymbol(const Touchpoint& t) { return t.check != Check::PatternFeature && (t.kind == Kind::Hook || t.kind == Kind::Call || t.kind == Kind::Global); }

// 1. Every symbol row resolves, by map name or by its pattern (the missing ones are listed in table order).
bool resolveSymbols()
{
    size_t total = 0, resolvedCount = 0;
    std::string missing;
    for (size_t i = 0; i < kTouchpointCount; ++i) {
        const Touchpoint& t = kTouchpoints[i];
        if (!isSymbol(t)) continue;
        ++total;
        void* address = t.check == Check::Pattern ? g_host->findPattern(t.sig) : g_host->resolve(t.name);
        for (const SymSlot& s : kCalledSyms) {
            if (std::strcmp(s.name, t.name) == 0) *s.slot = address;
        }
        if (address) {
            ++resolvedCount;
        } else {
            if (!missing.empty()) missing += ", ";
            missing += t.name;
        }
    }
    if (!missing.empty()) {
        g_host->log(g_host, CU_LOG_ERROR, "inactive: %zu/%zu symbols resolved; missing: %s",
                    resolvedCount, total, missing.c_str());
        return false;
    }
    g_host->log(g_host, CU_LOG_INFO, "symbols resolved: %zu/%zu", resolvedCount, total);
    return true;
}

// 2. Every SlotExec row: its vtable exists and the slot is executable (stops at the first miss).
bool checkSlots()
{
    for (size_t i = 0; i < kTouchpointCount; ++i) {
        const Touchpoint& t = kTouchpoints[i];
        if (t.kind != Kind::VSlot || t.check != Check::SlotExec) continue;
        const void* vt = vtableOnce(t.rtti, t.sub);
        if (!checkVtableSlot(vt, static_cast<size_t>(t.value), t.label)) {
            g_host->log(g_host, CU_LOG_ERROR, "inactive: vtable layout check failed");
            return false;
        }
    }
    return true;
}

// 2b. Every SlotSym row holds resolve(symbol); every SlotRva row holds module base + rva. Module base = the resolved
//     anchor symbol minus its RVA (the build is pinned before this runs). The viewer rows are all checked and logged,
//     in table order, then the adapter row.
bool checkSlotRvas()
{
    uintptr_t moduleBase = reinterpret_cast<uintptr_t>(g_host->resolve("PMidiViewer::getInsertLength")) -
                           kRvaBaseAnchorGetInsertLength;
    bool viewerOk = true;
    const Touchpoint* adapterRow = nullptr;
    for (size_t i = 0; i < kTouchpointCount; ++i) {
        const Touchpoint& t = kTouchpoints[i];
        if (t.kind == Kind::SlotSym) {
            const void* vt = vtableOnce(t.rtti, t.sub);
            const void* expected = g_host->resolve(t.symbol);
            size_t slot = static_cast<size_t>(t.value);
            if (!vt || !expected) {
                if (!expected) {
                    g_host->log(g_host, CU_LOG_ERROR, "PKeyEditViewer slot %zu (%s): symbol %s does not resolve", slot,
                                t.label, t.symbol);
                } else {
                    g_host->log(g_host, CU_LOG_ERROR, "vtable missing for %s", t.label);
                }
                viewerOk = false;
                continue;
            }
            const void* fn = reinterpret_cast<const void* const*>(vt)[slot];
            if (fn != expected) {
                g_host->log(g_host, CU_LOG_ERROR, "PKeyEditViewer slot %zu (%s) is %p, expected %s at %p", slot,
                            t.label, fn, t.symbol, expected);
                viewerOk = false;
            }
            continue;
        }
        if (t.kind != Kind::SlotRva || t.check == Check::SlotRvaFeature) continue;
        if (std::strcmp(t.rtti, kRttiViewerAdapter) == 0) { adapterRow = &t; continue; }
        const void* vt = vtableOnce(t.rtti, t.sub);
        if (!vt || !moduleBase) { viewerOk = false; continue; }
        size_t slot = static_cast<size_t>(t.value);
        uintptr_t fn = reinterpret_cast<uintptr_t>(reinterpret_cast<const void* const*>(vt)[slot]);
        if (fn != moduleBase + t.rva) {
            g_host->log(g_host, CU_LOG_ERROR, "PKeyEditViewer slot %zu (%s) is %p, expected RVA 0x%X", slot, t.label,
                        reinterpret_cast<void*>(fn), t.rva);
            viewerOk = false;
        }
    }
    if (!viewerOk) {
        g_host->log(g_host, CU_LOG_ERROR, "inactive: viewer slot layout check failed");
        return false;
    }
    bool adapterOk = false;
    if (adapterRow) {
        const void* vt = vtableOnce(adapterRow->rtti, adapterRow->sub);
        if (vt && moduleBase) {
            size_t slot = static_cast<size_t>(adapterRow->value);
            uintptr_t fn = reinterpret_cast<uintptr_t>(reinterpret_cast<const void* const*>(vt)[slot]);
            if (fn != moduleBase + adapterRow->rva) {
                g_host->log(g_host, CU_LOG_ERROR, "MidiViewerAdapter slot %zu (editFeedback) is %p, expected RVA 0x21666C0",
                            slot, reinterpret_cast<void*>(fn));
            } else {
                adapterOk = true;
            }
        }
    }
    if (!adapterOk) {
        g_host->log(g_host, CU_LOG_ERROR, "inactive: adapter slot layout check failed");
        return false;
    }
    g_host->log(g_host, CU_LOG_INFO,
                "chord audition slots verified: PKeyEditViewer slot %zu = audition (RVA 0x21DA4D0), MidiViewerAdapter slot %zu = Acoustic Feedback (RVA 0x21666C0)",
                kVslotViewerAudition, kVslotAdapterFeedbackOn);
    return true;
}

// 2c. Every SlotRvaFeature row, for a feature the rest of the mod can do without: a miss is one line and leaves init() going.
//     Runs after checkSlotRvas.
void checkScaleSlots()
{
    uintptr_t moduleBase = reinterpret_cast<uintptr_t>(g_host->resolve("PMidiViewer::getInsertLength")) -
                           kRvaBaseAnchorGetInsertLength;
    g_scaleSlotsOk = true;
    for (size_t i = 0; i < kTouchpointCount && g_scaleSlotsOk; ++i) {
        const Touchpoint& t = kTouchpoints[i];
        if (t.kind != Kind::SlotRva || t.check != Check::SlotRvaFeature) continue;
        const void* vt = vtableOnce(t.rtti, t.sub);
        const uintptr_t fn = vt ? reinterpret_cast<uintptr_t>(reinterpret_cast<const void* const*>(vt)[t.value]) : 0;
        if (fn != moduleBase + t.rva) {
            g_scaleSlotsOk = false;
            g_host->log(g_host, CU_LOG_WARN, "group stamps do not follow Snap Pitch Editing: PKeyEditViewer slot %lld (%s) is %p, expected RVA 0x%X",
                        static_cast<long long>(t.value), t.label, reinterpret_cast<void*>(fn), t.rva);
        }
    }
}

// 3. PMidiSetup and its global PLengthSnapValue exist (guaranteed after FInit(99)) with a stock (or this mod's) max.
bool checkGlobalSnap()
{
    void* lengthSnap = raw(mi::globalSnap());
    if (!lengthSnap || !isTypeOf(lengthSnap, "PLengthSnapValue")) {
        g_host->log(g_host, CU_LOG_ERROR, "inactive: global PMidiSetup->lengthSnap unavailable (%p)", lengthSnap);
        return false;
    }
    int32_t curMax = field<int32_t>(lengthSnap, kOffSnapValMax);
    if (curMax != kStockMaxSnapIndex && curMax != kCuantifySnapIndex) {
        g_host->log(g_host, CU_LOG_ERROR, "inactive: unexpected PLengthSnapValue max=%d (expected 24)", curMax);
        return false;
    }
    return true;
}

const HookBinding* findBinding(const char* symbol)
{
    struct Group { const HookBinding* list; size_t count; };
    const Group groups[] = {
        { kEventsHooks,      kEventsHookCount },
        { kMidiEditorHooks,  kMidiEditorHookCount },
        { kMidiInsertHooks,  kMidiInsertHookCount },
        { kEventResizeHooks, kEventResizeHookCount },
    };
    for (const Group& g : groups) {
        for (size_t i = 0; i < g.count; ++i) {
            if (std::strcmp(g.list[i].symbol, symbol) == 0) return &g.list[i];
        }
    }
    return nullptr;
}

} // namespace

bool init(const CuHost* host)
{
    g_host = host;
    g_vtableCacheCount = 0;

    // Refuse to patch any Cubase build whose struct offsets/vslots have not been verified.
    if (!host->hostVersion || std::strcmp(host->hostVersion, kVerifiedBuild) != 0) {
        host->log(host, CU_LOG_WARN,
                  "inactive: Cubase %s is not verified for cuantify (expected %s)",
                  host->hostVersion ? host->hostVersion : "(unknown)", kVerifiedBuild);
        return false;
    }
    if (!host->resolve || !host->vtable || !host->findPattern || !host->hookSymbol) {
        host->log(host, CU_LOG_ERROR, "inactive: layer-3 internals API unavailable");
        return false;
    }
    // The core's symbol map must be verified for this build (MODS.md "All or nothing"); a core without the service
    // leaves the check to the build pin above.
    const CuInternalsApi* in = cuGetInternalsApi(host);
    if (CU_SVC_HAS_FN(CuInternalsApi, in, symbolsTrusted) && !in->symbolsTrusted()) {
        const char* why = CU_SVC_HAS_FN(CuInternalsApi, in, trustNote) ? in->trustNote() : nullptr;
        host->log(host, CU_LOG_WARN, "inactive: symbol map not trusted for this Cubase build: %s",
                  why && *why ? why : "(no reason given)");
        return false;
    }
    if (!resolveSymbols() || !checkSlots() || !checkSlotRvas() || !checkGlobalSnap()) return false;
    checkScaleSlots();
    return true;
}

bool installHooks()
{
    if (!eventsHandlersSet() || !midiEditorHandlersSet() || !midiInsertHandlersSet() || !eventResizeHandlersSet()) {
        g_host->log(g_host, CU_LOG_ERROR, "inactive: adapter handlers incomplete");
        return false;
    }
    // Every Hook row has its binding before the first hook goes in (one miss installs nothing).
    for (size_t i = 0; i < kTouchpointCount; ++i) {
        const Touchpoint& t = kTouchpoints[i];
        if (!isHook(t)) continue;
        if (!findBinding(t.name)) {
            g_host->log(g_host, CU_LOG_ERROR, "inactive: no adapter binding for hook %s", t.name);
            return false;
        }
    }
    size_t installed = 0;
    for (size_t i = 0; i < kTouchpointCount; ++i) {
        const Touchpoint& t = kTouchpoints[i];
        if (!isHook(t)) continue;
        const HookBinding* b = findBinding(t.name);
        if (!b || g_host->hookSymbol(g_host, t.name, b->detour, b->original) != 0) {
            g_host->log(g_host, CU_LOG_ERROR, "inactive: failed to hook %s", t.name);
            return false;
        }
        ++installed;
    }
    g_host->log(g_host, CU_LOG_INFO, "hooks installed: %zu/%zu", installed, installed);
    return true;
}

DWORD lastFault() { return g_lastFault; }
void  recordFault(DWORD code) { g_lastFault = code; }

} // namespace cuantify::cubase
