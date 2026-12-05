# Cuantify

Adds a **Cuantify** option (item 26) to Cubase 16's **Length Quantize** dropdown so newly inserted MIDI notes copy the length, velocity, or multi-note group of the last touched note(s).

## What it does

- **Length Quantize menu**: Adds `Quantize Link (Cuantify)` (`量化链接 (Cuantify)` in Chinese UI) after `1/128 .` in the global Length Quantize dropdown shared by the Key Editor, In-Place Editor, and List Editor (native check mark and mouse-wheel stepping). The Drum Editor's separate *Insert Length* menu is untouched.
- **Labels**: Outside a click-insert Cuantify behaves as Quantize Link (drag length, no template yet, curves, key commands, saving), hence the menu name. The closed toolbar box is plain `Cuantify` in both languages (it is too narrow for a suffix).
- **Single-note copy**: Selecting, inserting, resizing (right-edge, left-edge, Trim, Info Line, or List Editor), or editing the velocity (Info Line, Ctrl+Shift drag, Velocity Lane, or List Editor) of a note in the Key, In-Place, or List Editor stores its length and velocity as the template (including linear-timebase and multi-part MIDI editors). Inserting notes with Draw, Select+Alt, double-click, Paint, Line/Curve tools, or the Chord tool reuses that length (and the velocity chosen by `velocitySource`). Undo/Redo, MIDI menu functions, Drum Editor edits, Chord tool inserts, Note Expression, and non-length/non-velocity edits (mute, transpose, pitch, channel, move) never replace the template. Before any note has been touched, Cuantify behaves as **Quantize Link**.
- **Group stamp**: When `groupTemplate` is enabled and `2..256` notes are selected, the whole selection becomes a group template anchored on the earliest note (lowest pitch if tied). Selections exceeding 256 notes leave the existing template unchanged so accidental `Ctrl+A` cannot stall the UI. Clicking with Draw, Select+Alt, or double-click stamps the entire group at exact relative time and pitch offsets in one native undo step (notes outside MIDI pitch `0..127` are dropped, all stamped notes end selected, and the group template is preserved across synced views such as the Velocity Lane). Paint, Line/Curve, and Chord tools use the group's anchor length and velocity.
- **Drag threshold & group drag-resize**: Horizontal jitter up to `dragThresholdPx` (default `4` px) keeps the template length. Dragging horizontally past the threshold overrides the length on the Quantize Link grid; on a group stamp, all stamped notes keep their start times and change length by the same delta (minimum `1/128` = 15 ticks). Alt-pitch and vertical-velocity drags preserve the group's relative intervals and velocities.
- **Stock-safe persistence & consumers**: Index 25 is never written to `.cpr` projects, `Defaults.xml`, or binary archives (saved as **Quantize Link**, so unmodded Cubase opens projects cleanly). Cubase's own consumers (`MIDI -> Functions -> Fixed Lengths`, `Quantize Lengths`, Step Input, List Editor insert, Project Browser, Score), *"Set Insert Length ..."* key commands, and CC / Note-Expression curve tools always receive stock Quantize Link behavior.

## Hover ghost

With Cuantify selected and the **Draw** tool (or the **Object Selection** tool with **Alt** held, Cubase's insert gesture) over empty note area of a Key Editor or In-Place Editor, translucent copies of what a click would insert (one note, or the whole group) follow the mouse at the snapped start and the hovered pitch, drawn with Cubase's own note colour (every Event Color mode) and only with alpha. Notes that would fall outside MIDI pitch `0..127`, or in a folded-away row, are not shown. The ghost disappears on mouse-down, when the pointer leaves the editor or sits over a note, on another tool, on another Length Quantize value, and when the `ghost` setting is off. Pressing or releasing Alt with the Select tool shows or hides it without moving the mouse. The Line/Paint tools show no ghost.

## Chord audition

When a click stamps a group, every stamped note that starts at the same time as the anchor sounds together with it and stops together with it (Cubase's own held-chord audition, the one Ctrl+click on a note uses, so the stock end of the gesture stops them all). It follows the **Acoustic Feedback** switch. Alt pitch drag and vertical velocity drag retrigger the same-start notes with their corrected pitch / velocity.

## Pitch lock

The pitch lock is switched by a Cubase Key Command, **Cuantify - Toggle pitch lock** (`开关音高锁定` in Chinese UI), in the **Cubays** category of Cubase's Key Commands (**Settings > Key Commands**; `设置 > 快捷键` in Chinese UI). It has no default key: bind one there, and the same key switches the lock on and off, once per press. Switching it on needs Cuantify as the Length Quantize value (of the Key Editor under the pointer, else the global value) and a template present; otherwise the log says why and the lock stays off. While it is on, every click-insert (Draw tool, Select tool + Alt, a double-click when `doubleClickFollows` is on) puts the new note on the pitch of the note you last touched instead of the pitch under the pointer (for a group: its anchor, the earliest note, the lowest pitch when several start together, the same rule the stamp uses), with no key held. A pitch-only edit of those notes (move, transpose) and every click-insert, the Chord tool included (the inserted anchor's final pitch), update that pitch; a group keeps its relative pitches; time still follows the pointer. The hover ghost sits on the locked row while the lock is on, and the log has one line per toggle (`pitch lock on (pitch N)` / `pitch lock off`). The gesture is otherwise stock: a horizontal drag sets the length (Cuantify's drag threshold as usual), a vertical drag changes velocity, Shift keeps Cubase's own meaning; only Alt cannot turn the drag into a pitch drag, so nothing moves the pitch away from the lock.

The lock switches itself off when the template has no anchor pitch and is not saved across Cubase restarts. On a Cubays core without key-command support the mod logs that the command is unavailable and the lock cannot be toggled.

## Settings

Settings > Mods > Cuantify (stored in `%APPDATA%\Cubays\settings\cuantify.json`). A change takes effect within a quarter of a second, no restart needed.

| Key | Type | Default | Description |
|---|---|---|---|
| `velocitySource` | `latest` / `template` / `toolbar` | `latest` | Where a new note's velocity comes from. `latest`: the user's latest action wins (a velocity given to a note, or selecting notes, puts the template in front; changing the toolbar Insert Velocity box puts the box in front). `template`: always the template's velocity. `toolbar`: always the toolbar Insert Velocity box. An old `copyVelocity=false` reads as `toolbar`. Never alters the box itself. |
| `ghost` | bool | `true` | Hover ghost preview (see above). |
| `groupTemplate` | bool | `true` | Selecting two or more notes captures them as a stampable group template. |
| `ghostOtherValues` | bool | `true` | The hover ghost also shows when Length Quantize is any other value (Quantize Link, 1/16, triplets, dotted ...): one note with Cubase's own insert length for that value at that position, the toolbar Insert Velocity and Cubase's note colour; no template, group or pitch lock. `ghost` stays the master switch. |
| `doubleClickFollows` | bool | `true` | A double-click insert (Select tool on an empty spot, no Alt) follows Cuantify like a Draw click. Off: it is fully stock (Quantize Link length, toolbar velocity, single note, no pitch lock, no chord audition). Draw tool and Select + Alt always follow. |
| `dragThresholdPx` | int `0`..`16` | `4` | Horizontal pixel deadzone before a Draw/Chord drag overrides the template length (`0` disables the deadzone). |
| `selected` | bool | `false` | Managed by the mod, not a user setting: remembers whether Cuantify was chosen in Length Quantize and restores it on startup and project switches. |

## Compatibility & limits in 0.1.0

- Targets **Cubase Pro 16.0.5** (`16.0.5.174`). On any unverified build, or if any required symbol or vtable check fails, the mod stays inactive without installing hooks.
- Layer-3 inline hooks require a Cubase restart to enable, disable, or update (`"hotReload": false`).
- Drum Editor (*Insert Length*) is not covered.
- Group templates are capped at 256 notes; larger selections leave the current template untouched.

## Building

Not affiliated with Steinberg. A licensed Cubase is required, and so is Cubays (the mod loader); this repository
contains neither, it builds only the mod. Cubays never touches Cubase's licensing.

Needs Windows x64, Visual Studio 2022 with the C++ workload (MSVC x64) and CMake 3.21 or newer. In an "x64 Native
Tools" prompt (or any shell where `cl` and `nmake` work):

```
cmake -S . -B build -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
```

The staged mod folder (`mod.json`, `cuantify.dll`) and `cuantify-0.4.0.zip` come out in `dist\`. To install, copy
`dist\cuantify` to `%APPDATA%\Cubays\mods\cuantify`, or use Cubays' "Install .zip". The mod is built against the Cubays mod
SDK in `sdk/` (MIT); `sdk/CUBAYS_VERSION` names the Cubays version that copy came from. The guide for mod authors is `sdk/docs/MODS.md`.

The pure-logic self-test builds and runs with `cmake --build build --target cuantify-selftest` and `build\cuantify-selftest.exe`.
