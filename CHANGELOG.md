English | [简体中文](CHANGELOG.zh-CN.md) | [繁體中文](CHANGELOG.zh-TW.md) | [日本語](CHANGELOG.ja.md)

# Changelog

## 1.2.3 - 2026-12-31

### Changed
- Require Cubays 1.3.0 or later
- Stack up to four Note Effects vertically as expandable, collapsible cards with per-card bypass, reorder, remove, and inline step or curve editing
- Move `Feel` (`Timing`, `Length var`, `Velocity var`) and the random dice to a shared footer applied once at the end of the chain, and show the chain note count in the toolbar
- Unify duplicate and colliding parameter names across English and Chinese, and align `Time Warp` naming between the menu and Undo history
- Restyle the popup and step grid pads to match Cubase 16 with alternating beat groups, downbeat ticks, proportional fills, and clearer value placement
- Hide `Ornament` and `Sparkle` from the effect picker to form a 3x5 grid (existing engine support and saved settings remain compatible)

### Added
- Replace `Focus` with a `Preset` menu for named chain presets (save, update, rename, delete) with embedded custom step grids and drawn curves, plus automatic saving of the last chain migrated from legacy keys
- Add Copy and Paste buttons for whole chains (toolbar and `Preset` menu), single cards, and 16-step grid pages using tagged clipboard text

## 1.2.3-pre.4 - 2026-12-28

### Changed
- Show the selected effect’s parameters together, with step patterns first and timing, note length and velocity variation in a common row

## 1.2.3-pre.1 - 2026-12-25

### Added
- Add **Note Effects** to the Key Editor: draw a range or select notes, press the key of the new Key Command **Cuantify - Note Effects** (it has no default key), and a small popup offers Chop, Arp, Run, Roll, Ornament and Sparkle with their values. The new notes stand in the editor as ghosts while you turn the values, are heard while Cubase plays, and a button plays the box in a loop. Enter makes the notes in one undo step, Esc leaves everything as it was

### Changed
- Require Cubays 1.3.0-pre.12 or later

## 1.2.2-pre.7 - 2026-12-23

### Changed
- Make a range shorter with **Shift** as well: with **Only the Pitches in the Box**, a Shift press before the start or after the end now moves that edge with the pointer, outwards and inwards, as in Cubase (before, the edges only moved outwards)

## 1.2.2-pre.6 - 2026-12-23

### Changed
- Shorten the messages at the pointer, and take the explanations off the settings page (the README has them)

## 1.2.2-pre.5 - 2026-12-23

### Changed
- Correct a Key Editor range with **Shift**: with **Only the Pitches in the Box**, Shift+click or Shift+drag on a row that is not in the range, or before its start or after its end, adds the rows and now also moves start and end outwards to cover the new box; on a row that is in the range it takes the rows out, and start and end stay (before, Shift only added rows)
- Take pitches out of a range with **All Pitches** too: Shift+click or Shift+drag inside the range takes rows out, and on a row that is out brings it back; so a phrase can be repeated without one of its pitches. Outside the range Shift works as in Cubase

### Fixed
- After an internal error in the range tool, the range is painted again as soon as the mouse button is up, so it no longer shows pitches that do not count any more
- A new range drawn in a controller lane always has every pitch; it kept the pitches of the range before when it started or ended at the same time
- Shift that adds or takes out pitches leaves the controller lanes of the range as they are; it could bring lanes back into the range that you had taken out

## 1.2.2-pre.4 - 2026-12-23

### Added
- Limit the MIDI functions to the pitches of the range as well: with **Only the Pitches in the Box**, Quantize, Transpose, velocity, length, overlap, Reverse and Mirror functions, Delete Notes, Map to Chord Track, O-Note Conversion and the Logical Editor presets change only the notes shown as selected, and after a transpose the range follows its notes, also through undo and redo (Delete Doubles, Pedals to Note Length, Note Expression and controller functions, and functions for a whole part stay as in Cubase)

### Fixed
- After an internal error in the range tool, dragging the range that is still shown no longer moves the notes on other pitches

## 1.2.2-pre.3 - 2026-12-23

### Added
- Limit the Key Editor's **Range Selection** tool to the pitches in the box: click its active button again and pick **Only the Pitches in the Box**; Shift+drag or Shift+click adds pitches while start and end stay, and copy, cut, delete, duplicate, move, crop and the time commands then leave the notes on other pitches alone (Quantize and Transpose still change every note in the time span)

## 1.2.2-pre.2 - 2026-12-23

### Added
- Bring back a note group you selected before with the new key command **Cuantify - Previous group** (no default key; bind one in Settings > Key Commands, Cubays category): each press goes one group further back through the last 8, which are forgotten when the project closes or another one becomes active

## 1.2.2-pre.1 - 2026-12-23

### Added
- Follow Cubase's scale with a stamped group: while **Snap Pitch Editing** is on in the Scale Assistant, the group and its hover ghost move inside the scale as with Cubase's Up / Down arrow keys (in C major, C-E-G clicked on D gives D-F-A); with the option off, or the pitch lock on, every note keeps its interval as before

## 1.2.1 - 2026-12-22

### Changed
- Insert a plain Cubase note when you double-click with the Select tool, also with Cuantify selected; for the old behavior turn on **Double-click inserts follow Cuantify** in Settings > Mods > Cuantify (a value you already set there is kept)
- Keep the log short: no more line each time the hover ghost appears or disappears

### Added
- Show the note name on ghost notes, as Cubase writes it on real notes: where a real note is too small for its name, the ghost has none either
- Show a small padlock beside the ghost while the pitch lock is on
- Say why at the pointer when the pitch lock cannot be switched on

### Fixed
- Show the hover ghost in the first grid cell of the project too

## 1.2.0 - 2026-12-19

### Changed
- Require Cubays 1.2.0 or later

### Added
- Support Cubase 16.0.10 (16.0.10.208), the one Cubase build this version runs on; on any other build Cuantify stays inactive

### Removed
- **Breaking:** Drop support for Cubase 16.0.5: update Cubase to 16.0.10, or keep Cuantify 1.0 while you stay on Cubase 16.0.5

## 1.0.0 - 2026-12-18

_First stable release._

### Changed
- Require Cubays 1.0.0 or later
