# MyDAW for Windows

**Version 6.2** · [日本語版 README](README_jp.md)

The Windows edition of [MyDAW](https://github.com/ToshiSoftware/MyDAW), a multitrack audio recording, editing and mixing DAW. It has the same features as the Mac version, and the two read and write the same project files (`.mydaw` and its `Recordings/` folder).

- C++20 + [JUCE](https://juce.com/) 8, CMake, Visual Studio (MSVC x64)
- Audio: ASIO® and WASAPI
- Plug-ins: VST3 (effects and instruments)

<img src="ThirdParty/ASIOSDK/Steinberg%20ASIO%20Logo%20Artwork/ASIO-compatible-logo-Steinberg-TM-BW.png" alt="ASIO Compatible" height="80">

ASIO is a registered trademark of Steinberg Media Technologies GmbH.

## Download

The installer (`MyDAW-<version>-Setup.exe`) is on the [Releases](../../releases) page, together with the complete source (`MyDAW-<version>-source.zip`, including JUCE, the ASIO SDK files and LAME).

The installer is not code-signed, so Windows SmartScreen may warn when you run it: choose "More info" → "Run anyway". It can install for all users (Program Files) or for the current user only, adds a Start-menu entry and (optionally) opens `.mydaw` files with MyDAW. Uninstalling leaves your settings (`%APPDATA%\MyDAW`) and projects untouched.

Requirements: 64-bit Windows 10 or 11. No Visual C++ runtime is needed.

### Sample projects

Sample song projects are on the Releases page of the Mac version: https://github.com/ToshiSoftware/MyDAW/releases (the `.zip` files other than `MyDAW.zip`). The project format is shared, so they open in MyDAW for Windows as they are. Unzip one anywhere and open the `.mydaw` file inside with File > Open Project… (or double-click it). Keep the `Recordings` folder next to the `.mydaw` file.

## Features

- Recording to 24-bit WAV with latency compensation, punch in/out, rollback recording, metronome and input monitoring
- Arranger: clip move, trim, gain, fades, split, duplicate, normalize, reverse, silence trimming, range editing, undo/redo
- ARA support: opens a clip in Melodyne (VST3 version, sold separately) to correct the pitch note by note; the edits are saved with the project and recordings are not rewritten
- Takes: record several versions on one audio track and copy the best parts to the track
- Group folders: record, comp and edit tracks recorded with several microphones (such as drums) together
- Autosave and recovery: the project file is saved at a set interval in the `autosave` folder, never during playback or recording; if MyDAW did not quit normally, the next launch offers to restore the last autosave
- Tracks and folders, track colours, drag-and-drop import of WAV/AIFF
- Mixer with track, FX and master strips, sends, inserts, meters and volume automation (with curves; dots can be selected, moved and copied together)
- VST3 effects and instruments with latency compensation; plug-in state is saved in the project
- Built-in effects: MyReverb, MyDelay, MyChorusPan, MyChannelStrip, MyDeEsser, MyExpander, MyOverDrive, MyAmbient, MyMaximizer with its CLASSIC and MODERN modes (same editors and settings as the Mac version)
- MIDI: instrument tracks, recording from a MIDI keyboard, SMF import and export (one file per track), piano roll with lanes for velocity, pitch bend, aftertouch and CCs, applying the sustain pedal to notes, MIDI monitor, drum map, buses and multi-output instruments
- Tuner (chromatic/guitar, strobe display, calibration)
- Chord track under the ruler; beat numbers on the ruler
- AI control: a built-in chat with Claude (through the user's own Claude Code) and external control for AI and other programs on this PC (named pipe, `mydaw-mcp.exe` MCP relay), off by default
- Master export to WAV (16/24-bit) and MP3, recording-file optimization, moving unused recordings
- English and Japanese user interface

## Manual

The operation manual for the Windows version is in [docs/manual](docs/manual): [English PDF](docs/manual/OperationManual_en.pdf), [Japanese PDF](docs/manual/OperationManual_jp.pdf). The installer installs it too; in MyDAW, choose Help → MyDAW Help (F1).

## Building

You need Visual Studio 2019/2022 with "Desktop development with C++", a Windows 10/11 SDK and CMake 3.22 or later.

```powershell
./scripts/build.ps1               # Release build (downloads JUCE on the first run)
./scripts/build.ps1 -Run          # build and launch
./scripts/build.ps1 -Test         # build and run the tests
./scripts/make-manual.ps1         # manual PDFs from docs/manual/*.html (uses Microsoft Edge)
./scripts/make-installer.ps1      # installer and source zip (needs Inno Setup 6)
```

The build folder is `%LOCALAPPDATA%\MyDAW-Windows\build`. `scripts/build-lame.ps1` downloads the official LAME 3.100 source (SHA-256 checked) and builds `libmp3lame.dll` for MP3 export. Details are in [README_jp.md](README_jp.md) and [docs/PORTING_PLAN_jp.md](docs/PORTING_PLAN_jp.md) (Japanese).

## License

MyDAW for Windows is licensed under the **GNU Affero General Public License v3** ([LICENSE](LICENSE)). Copyright (C) 2026 ToshiSoftware.
Because it uses JUCE under the AGPLv3, its license differs from the MIT-licensed Mac version.

Third-party components (JUCE: AGPLv3, VST3 SDK: MIT, ASIO SDK: GPLv3, LAME: LGPL) are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
