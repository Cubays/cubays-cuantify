# Cuantify

English | [简体中文](README.zh-CN.md) | [繁體中文](README.zh-TW.md) | [日本語](README.ja.md)

Intro page with short demos: <https://cubays.github.io/cubays-cuantify/>

Adds a Cuantify option to Length Quantize so new MIDI notes copy the length, velocity, or multi-note group of the last touched note(s).

## What it does

Pick **Quantize Link (Cuantify)** in the Length Quantize dropdown, select or resize a note in the Key Editor, then click with the Draw tool on empty space: a new note appears with the same length and velocity. Select two or more notes first, and one click stamps the whole group at its relative times and pitches in a single undo step. While you hover, a translucent ghost shows what a click would insert.

- **Length Quantize menu**: adds `Quantize Link (Cuantify)` (`量化链接 (Cuantify)` in a Chinese UI) after `1/128 .` in the global Length Quantize dropdown shared by the Key Editor, In-Place Editor, and List Editor (native check mark and mouse-wheel stepping). The Drum Editor's separate *Insert Length* menu is untouched. The closed toolbar box reads plain `Cuantify` in both languages.
- **Single-note copy**: selecting, inserting, resizing (right edge, left edge, Trim, Info Line, or List Editor), or editing the velocity (Info Line, Ctrl+Shift drag, Velocity Lane, or List Editor) of a note in the Key, In-Place, or List Editor stores its length and velocity as the template (linear-timebase and multi-part MIDI editors included). Inserting with Draw, Select+Alt, Paint, Line/Curve, or the Chord tool (and with a double-click when `doubleClickFollows` is on) reuses that length (and the velocity chosen by `velocitySource`). Undo/Redo, MIDI menu functions, Drum Editor edits, Chord tool inserts, Note Expression, and edits that change neither length nor velocity (mute, transpose, pitch, channel, move) never replace the template.
- **Group stamp**: with `groupTemplate` on and `2..256` notes selected, the selection becomes a group template anchored on the earliest note (lowest pitch if tied). A selection of more than 256 notes leaves the existing template unchanged, so an accidental `Ctrl+A` cannot stall the UI. Clicking with Draw or Select+Alt (or a double-click when `doubleClickFollows` is on) stamps the group in one native undo step; notes that would fall outside MIDI pitch `0..127` are dropped, all stamped notes end selected, and the group template is kept across synced views such as the Velocity Lane. Paint, Line/Curve, and Chord tools use the group's anchor length and velocity.
- **Drag threshold and group drag-resize**: horizontal jitter up to `dragThresholdPx` (default 4 px) keeps the template length. Dragging past it overrides the length on the Quantize Link grid; on a group stamp all stamped notes keep their start times and change length by the same delta (minimum `1/128` = 15 ticks). Alt-pitch and vertical-velocity drags keep the group's relative intervals and velocities.
- **Stock-safe saving**: Cuantify is never written to projects or defaults (it is saved as **Quantize Link**, so unmodded Cubase opens your projects cleanly). Cubase's own length consumers (*MIDI > Functions > Fixed Lengths*, *Quantize Lengths*, Step Input, List Editor insert, Project Browser, Score), the *Set Insert Length ...* key commands, and the CC / Note Expression curve tools always get stock Quantize Link behavior.
- **Before any note is touched**, and outside a click-insert (drag length, curves, key commands, saving), Cuantify behaves as Quantize Link, hence the menu name.

## Install

Requirements: **Cubase Pro 16.0.10** (build `16.0.10.208`; licensed copy, Cuantify is not affiliated with Steinberg) and Cubays 1.2.0 or later.

1. Open Cubase **Settings > Mods** (or the Lower Zone **Mods** tab) and click **Install .zip**, then pick the Cuantify zip.
2. Or unpack the `cuantify` folder into `%APPDATA%\Cubays\mods\cuantify\`.
3. Restart Cubase: Cuantify uses inline hooks (`"hotReload": false`), so enabling, disabling, or updating it needs a restart.

On any other Cubase build, or if a required check fails, the mod stays inactive and installs no hooks.

## Usage

**Hover ghost.** With Cuantify selected and the **Draw** tool (or the **Object Selection** tool with **Alt** held, Cubase's insert gesture) over empty note area of a Key Editor or In-Place Editor, translucent copies of what a click would insert (one note, or the whole group) follow the mouse at the snapped start and hovered pitch, in Cubase's own note colour (every Event Color mode). Each copy carries the note name Cubase would write on that note (`C4`), in the same place and font and under the same size rule: where a real note is too small for its name, the ghost has none either. Notes that would fall outside MIDI pitch `0..127`, or in a folded-away row, are not shown. The ghost disappears on mouse-down, when the pointer leaves the editor or sits over a note, on another tool, and when `ghost` is off. On another Length Quantize value it shows the one plain note a click inserts there, or disappears when `ghostOtherValues` is off. Pressing or releasing Alt with the Select tool shows or hides it without moving the mouse. The Line and Paint tools show no ghost.

**Chord audition.** When a click stamps a group, every stamped note that starts with the anchor sounds together with it and stops together with it (Cubase's own held-chord audition, the one Ctrl+click on a note uses). It follows the **Acoustic Feedback** switch. Alt pitch drag and vertical velocity drag retrigger those notes with their corrected pitch / velocity.

**Pitch lock.** Bind a key to the Cubase Key Command **Cuantify - Toggle pitch lock** (`开关音高锁定` in a Chinese UI) in the **Cubays** category (**Settings > Key Commands**; `设置 > 快捷键` in a Chinese UI). It has no default key; the same key switches the lock on and off, once per press. Switching it on needs Cuantify as the Length Quantize value (of the Key Editor under the pointer, else the global value) and a template; otherwise the lock stays off, and a short line at the pointer says why for three seconds (over a Key Editor or In-Place Editor; the log has the reason in every case). While it is on, every click-insert (Draw tool, Select tool + Alt, a double-click when `doubleClickFollows` is on) puts the new note on the pitch of the note you last touched instead of the pitch under the pointer (for a group: its anchor, the earliest note, the lowest pitch when several start together, as the stamp uses), with no key held. A pitch-only edit of those notes (move, transpose) and every click-insert, the Chord tool included (the inserted anchor's final pitch), update that pitch; a group keeps its relative pitches; time still follows the pointer. The hover ghost sits on the locked row with a small padlock beside it, and the log has one line per toggle (`pitch lock on (pitch N)` / `pitch lock off`). The gesture is otherwise stock: a horizontal drag sets the length (with the drag threshold), a vertical drag changes velocity, Shift keeps Cubase's own meaning; only Alt cannot turn the drag into a pitch drag, so nothing moves the pitch away from the lock. The lock switches itself off when the template has no anchor pitch and is not saved across Cubase restarts.

## Settings

Settings > Mods > Cuantify (stored in `%APPDATA%\Cubays\settings\cuantify.json`). A change takes effect within a quarter of a second, no restart needed.

| Setting | Key | Default | Effect |
|---|---|---|---|
| Velocity source | `velocitySource` | `latest` | Where a new note's velocity comes from. `latest`: the latest action wins (giving a note a velocity, or selecting notes, puts the template in front; changing the toolbar Insert Velocity box puts the box in front). `template`: always the template's velocity. `toolbar`: always the toolbar Insert Velocity box. An old `copyVelocity=false` reads as `toolbar`. Never alters the box itself. |
| Hover ghost preview | `ghost` | on | Hover ghost (see above). |
| Multi-select sets template | `groupTemplate` | on | Selecting two or more notes captures them as a stampable group template. |
| Ghost for other Length Quantize values | `ghostOtherValues` | on | The hover ghost also shows when Length Quantize is any other value (Quantize Link, 1/16, triplets, dotted ...): one note with Cubase's own insert length for that value at that position, the toolbar Insert Velocity and Cubase's note colour; no template, group, or pitch lock. `ghost` stays the master switch. |
| Double-click inserts follow Cuantify | `doubleClickFollows` | off | Off: a double-click insert (Select tool on an empty spot, no Alt) is fully stock (Quantize Link length, toolbar velocity, single note, no pitch lock, no chord audition), and the new note becomes the template like any inserted note. On: it follows Cuantify like a Draw click. Draw tool and Select + Alt always follow. |
| Draw drag threshold (px) | `dragThresholdPx` | `4` | Horizontal pixel deadzone (`0`..`16`) before a Draw/Chord drag overrides the template length; `0` disables it. |

The mod also keeps a `selected` entry in the same file (not a user setting): it remembers whether Cuantify was chosen in Length Quantize and restores it on startup and project switches.

## Limits

- Only Cubase Pro 16.0.10 (`16.0.10.208`) is supported.
- Enabling, disabling, or updating the mod needs a Cubase restart.
- The Drum Editor (*Insert Length*) is not covered.
- Group templates are capped at 256 notes; larger selections leave the current template untouched.
- Without key-command support in the Cubays core, the pitch lock cannot be toggled.

## Changelog

See [CHANGELOG.md](CHANGELOG.md).

## Building

Not affiliated with Steinberg. A licensed Cubase is required, and so is Cubays (the mod loader); this repository
contains neither, it builds only the mod. Cubays never touches Cubase's licensing.

Needs Windows x64, Visual Studio 2022 with the C++ workload (MSVC x64) and CMake 3.21 or newer. In an "x64 Native
Tools" prompt (or any shell where `cl` and `nmake` work):

```
cmake -S . -B build -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
```

The staged mod folder (`mod.json`, `cuantify.dll`, `CHANGELOG.md`, `CHANGELOG.zh-CN.md`) and `cuantify-1.2.1.zip` come out in `dist\`. To install, copy
`dist\cuantify` to `%APPDATA%\Cubays\mods\cuantify`, or use Cubays' "Install .zip". The mod is built against the Cubays mod
SDK in `sdk/` (MIT); `sdk/CUBAYS_VERSION` names the Cubays version that copy came from. The guide for mod authors is `sdk/docs/MODS.md` (task index: `sdk/docs/API-INDEX.md`).

The pure-logic self-test builds and runs with `cmake --build build --target cuantify-selftest` and `build\cuantify-selftest.exe`.
