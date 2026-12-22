English | [简体中文](CHANGELOG.zh-CN.md) | [繁體中文](CHANGELOG.zh-TW.md) | [日本語](CHANGELOG.ja.md)

# Changelog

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
