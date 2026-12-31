// Cuantify's Cubase adapter: the only part of the mod that touches Cubase internals (MODS.md "Rules for a mod's own
// internals"). The rest of the mod sees the opaque handles below and calls the functions of the category headers
// (events.h, midi_editor.h, midi_insert.h, paint.h, event_resize.h); every symbol, RTTI name, vtable slot, field offset
// and hook those functions use is one row of the touchpoint table (touchpoints.cpp).
//
// Threads: every adapter function runs on Cubase's UI thread (the thread CubaysModMain runs on), inside a hook handler
// or a UI callback, unless its comment says otherwise. Handles: borrowed Cubase objects, never owned by the mod, never
// dereferenced outside src/cubase/. A handle a hook hands to its handler is valid until the handler returns; a handle a
// getter returns is valid until control goes back to Cubase's message loop. Three kinds are kept longer and passed
// back after a pump: a Viewer, until the viewerDtor handler has seen it (the mod clears its stored copies there; see
// midi_editor.h); the Note a direct-size gesture last edited, across the phases of that gesture (see events.h); and the
// toolbar Insert Velocity box (an IntValue of PMidiSetup, which lives as long as Cubase's MIDI setup), for the session
// (see midi_insert.h).
#pragma once

#include <cstdint>
#include <windows.h>
#include <cubays/cubays.h>

namespace cuantify::cubase {

struct Object;        // any Cubase FObject the mod only classifies or forwards (a view, a sender, a tool's owner)
struct Viewer;        // PMidiViewer: Key / In-Place / List / Drum Editor viewer
struct Note;          // MEvent, in practice an MMidiNote (isMidiNote tells)
struct EditCtx;       // MEditContext: one part shown in a viewer
struct Part;          // MMidiPart
struct Selection;     // MMidiEventSelection of a viewer
struct Gesture;       // MidiNoteInsertionManipulator state: one click-insert gesture
struct InsertRun;     // MidiNoteInsertionManipulator::Adapter: runs one click-insert gesture
struct ViewerAdapter; // MidiViewerAdapter of an insert gesture
struct CommandList;   // the command list of the gesture's macro command (CmDLinkedList)
struct Command;       // MCommand: MInsertCommand, MLengthCommand, MMidiCVerticalCommand
struct Manip;         // GManipulator family: size / direct-size / velocity / chord / scale-curve manipulators, trim tool
struct Tool;          // GTool
struct TimeScale;     // MTimeScale of a viewer
struct PortDevice;    // GTK::PortDevice of a paint pass
struct SnapValue;     // PLengthSnapValue: the global Length Quantize value
struct LengthSnap;    // PMidiLengthSnap: a viewer's Length Quantize object
struct IntValue;      // Binding::IntValue
struct Text;          // Steinberg::FString (output of toString)
struct EditStep;      // EditStep (one Undo / Redo step)

// Opaque identity of a handle (selection ids, viewer keys): never turned back into a handle.
inline uint64_t idOf(const void* handle) { return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(handle)); }

// Start-up checks, all or nothing (CubaysModMain, UI thread). In this order: the running build is the verified one, the
// host has the layer-3 functions, the core trusts its symbol map for this build (cubays.internals symbolsTrusted, when
// the core has it), every symbol of the table resolves, every RTTI vtable the table names exists and every vtable slot
// the adapter calls is executable, the PKeyEditViewer / MidiViewerAdapter slots hold the functions they held on
// 16.0.10.208 (the map symbol where the map has one, else the RVA), and the global Length Quantize value exists with a
// stock maximum. Each distinct (RTTI class, sub-object) vtable is looked up once per call. Each miss is logged (one line
// naming the entry, then the "inactive: ..." line); false = nothing was installed or changed, the mod stays inactive.
// The one exception: the two Snap Pitch Editing slots. A miss there is one warning and me::scaleSnapOn answers false.
bool init(const CuHost* host);

// Installs every hook of the table, in table order, on the handlers the category units were given (setHandlers of
// events, midi_editor, midi_insert, event_resize; all must be set, and every Hook row must have its binding before the
// first hook goes in). Logs "hooks installed: N/N". False after the first failure (logged): hooks installed before it
// stay in and pass through while the mod is inactive. UI thread, once.
bool installHooks();

// Last structured-exception code an adapter fault guard caught (0 = none yet); recordFault stores one caught by the mod.
DWORD lastFault();
void  recordFault(DWORD code);

} // namespace cuantify::cubase
