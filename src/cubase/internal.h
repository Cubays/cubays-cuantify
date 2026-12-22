// Adapter-internal helpers shared by the units in src/cubase/ (never included outside this folder).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cubays/internals.hpp>
#include "adapter.h"
#include "touchpoints.h"

namespace cuantify::cubase::detail {

extern const CuHost* g_host;     // set by init(); the adapter logs through it
extern DWORD         g_lastFault;

using cubays::native::isExactClass;
using cubays::native::isTypeOf;
using cubays::native::vcall;

// Handle <-> pointer: handles are the Cubase objects themselves, typed only for the rest of the mod.
template <class H> inline void* raw(H* h) { return reinterpret_cast<void*>(h); }
template <class H> inline H* as(void* p) { return reinterpret_cast<H*>(p); }
template <class H> inline H* as(const void* p) { return reinterpret_cast<H*>(const_cast<void*>(p)); }

// A field of a live Cubase object (the offset is a touchpoint row).
template <class T> inline T field(const void* obj, size_t off)
{
    return *reinterpret_cast<const T*>(static_cast<const char*>(obj) + off);
}
template <class T> inline T* fieldPtr(void* obj, size_t off)
{
    return reinterpret_cast<T*>(static_cast<char*>(obj) + off);
}
inline void* subobject(void* obj, size_t off) { return static_cast<char*>(obj) + off; }

bool isExecutablePtr(const void* p);
bool checkVtableSlot(const void* vt, size_t slot, const char* what);

// One hook of a category unit: the map symbol, the unit's detour and the variable that receives the original.
struct HookBinding {
    const char* symbol;
    void*       detour;
    void**      original;
};

// Each unit lists its hooks and says whether the mod gave it every handler.
extern const HookBinding kEventsHooks[];
extern const size_t      kEventsHookCount;
extern const HookBinding kMidiEditorHooks[];
extern const size_t      kMidiEditorHookCount;
extern const HookBinding kMidiInsertHooks[];
extern const size_t      kMidiInsertHookCount;
extern const HookBinding kEventResizeHooks[];
extern const size_t      kEventResizeHookCount;
bool eventsHandlersSet();
bool midiEditorHandlersSet();
bool midiInsertHandlersSet();
bool eventResizeHandlersSet();

// Resolved map symbols the units call (set by init() from the table, before any hook goes in).
struct Resolved {
    void* midiSetup;          // gMidiSetup (PMidiSetup* const*)
    void* insertNote;         // MidiNoteInsertionManipulator::insertNote
    void* fstringAssign;      // FString::assign
    void* getActiveCtx;       // MEditContext::getActive
    void* partToProject;      // MEditContext::partToProject
    void* projectToPart;      // MEditContext::projectToPart
    void* selListeners;       // MSelection::listeners
    void* listenerAdd;        // ListenerList::add
    void* listenerRemove;     // ListenerList::remove
    void* pixelToTime;        // MTimeScale::pixelToTime
    void* timeToPixel;        // MTimeScale::timeToPixel
    void* timePosCtor;        // MTimePos::ctor
    void* timePosDtor;        // MTimePos::dtor
    void* getEventColor;      // PMidiViewer::getEventColor
    void* noteCtor;           // MMidiNote::ctor
    void* brushCtor;          // GTK::Brush::ctor
    void* penCtor;            // GTK::Pen::ctor
    void* fillRect;           // GTK::PortDevice::fillRect
    void* frameRect;          // GTK::PortDevice::frameRect
    void* getClip;            // GTK::PortDevice::getClip
    void* setClip;            // GTK::PortDevice::setClip
    void* transposeFlag;      // gTransposeDisplayFlag (bit 0)
    void* noteLabel;          // KeyAndDrumViewerEventImage::noteLabel (pattern row)
    void* stringDtor;         // FString::dtor
    void* fontManager;        // gFontManager (UScheme* const*)
    void* ufontCtor;          // UFont::ctor
    void* destroyFont;        // DrawDevice::destroyFont
    void* ucolorObjDtor;      // UColorObj::dtor
    void* setFont;            // DrawDevice::setFont
    void* drawText;           // DrawDevice::drawText
    void* measureText;        // DrawDevice::measureText
};
extern Resolved g_sym;

} // namespace cuantify::cubase::detail
