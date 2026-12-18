# MyDAW for Windows

Windows port of the Mac DAW in `../MyDAW` (Swift/SwiftUI/AVAudioEngine, v4.0). Goal: the same features and behaviour on Windows.

- Stack: C++20, JUCE 8, CMake, MSVC x64. Audio: ASIO (on when `ThirdParty/ASIOSDK` is present) and WASAPI. Plug-ins: VST3 only.
- ASIO trademark: wherever "ASIO" appears in UI, docs or web pages, follow the Steinberg ASIO Usage Guidelines (official logo, ® on first use, "ASIO is a registered trademark of Steinberg Media Technologies GmbH."). Details in `docs/PORTING_PLAN_jp.md` §4.
- **The Mac version is the specification.** Before implementing a feature, read the matching Swift source in `../MyDAW/Sources` and the docs in `../MyDAW/docs` (SOURCE_SPECIFICATION, PROJECT_ANALYSIS), and reproduce its behaviour. Do not edit `../MyDAW` unless asked.
- `.mydaw` files (JSON, version 7) and `Recordings/` must stay compatible with the Mac version in both directions. Match key names, defaults and version handling of `../MyDAW/Sources/Models/ProjectDocument.swift`. Clip paths are relative with `/` separators.
- Shortcuts: ⌘ → Ctrl, ⌥ → Alt.
- License: AGPLv3 (because of JUCE). Every new source file starts with `// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware` and `// SPDX-License-Identifier: AGPL-3.0-only`. The ASIO SDK (GPLv3) is committed in `ThirdParty/ASIOSDK`. Adding or upgrading a third-party component means updating `THIRD_PARTY_NOTICES.md` and checking its license. Release rules: `docs/PORTING_PLAN_jp.md` §4.
- Audio: one callback (`Source/Audio/AudioEngine`) renders the whole mix; disk reads run on `TrackStreamer`. On the audio thread: no locks, allocation or file I/O — hand data over with `RealtimeSwap`, atomics or FIFOs. Model changes reach the engine through `ProjectState::syncEngine()` / `syncMixer()`.
- Icons: Segoe MDL2 Assets code points in `Source/Views/Theme.h`; check a new glyph by rendering it before use (many look alike).
- Plan and phase status: `docs/PORTING_PLAN_jp.md`. Update it when a phase or decision changes.
- Build: `./scripts/build.ps1 [-Config Debug] [-Run] [-Test]` (`-Test` runs the .mydaw round-trip test in `tests/`; add fixtures to `tests/fixtures`). The build directory is outside Google Drive (`%LOCALAPPDATA%\MyDAW-Windows\build`).
- Release: `./scripts/make-installer.ps1` (build + test, `check-public.ps1`, `check-strings.ps1`, Inno Setup installer from `installer/MyDAW.iss`, full source zip) into `%LOCALAPPDATA%\MyDAW-Windows\release`; `./scripts/make-release.ps1` runs it on the committed, pushed state and publishes both files (plus the manual PDFs) as GitHub Release `v<version>.<build time>` (e.g. `v4.0.2.20261218.2110`, the version MyDAW shows; `scripts/get-build-version.ps1`) of `ToshiSoftware/MyDAW-Windows` with `gh` (git dir: `C:\Users\<user>\GitRepos\MyDAW-Windows.git`, outside Google Drive). `libmp3lame.dll` is built from the official LAME source by `scripts/build-lame.ps1` (called by `build.ps1`). The C runtime is linked statically. The private word list for `check-public.ps1` is never named or copied in this repository.
- Source files are UTF-8; PowerShell scripts need a UTF-8 BOM (Windows PowerShell 5.1). Never pass a non-ASCII literal to `juce::String` directly: use `tr("…")` (UTF-8 overload) or `juce::String::fromUTF8`.
- GUI strings: English keys through `tr()` / `trFormat()`; Japanese from the Mac `Localizable.strings` (copy with `scripts/sync-mac-strings.ps1`, do not edit) plus `Resources/ja.lproj/Windows.strings` for Windows-only strings.
- The user writes in Japanese; docs are Japanese first.
