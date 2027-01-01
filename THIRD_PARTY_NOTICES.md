# Third-party notices

MyDAW for Windows is licensed under the GNU Affero General Public License,
version 3 (see LICENSE). It uses the following third-party components.

The complete corresponding source of every released build, including the
third-party source code listed below, is published with that release on
GitHub (the release tag, and a full source archive attached to the release).

## JUCE

- Source: https://github.com/juce-framework/JUCE (the release named by
  `MYDAW_JUCE_VERSION` in `CMakeLists.txt`, downloaded by CMake at build time;
  included in the full source archive of each release)
- License: GNU Affero General Public License v3 (one of JUCE's dual licenses;
  the other is the commercial JUCE licence, which MyDAW for Windows does not use).
  Copyright (c) Raw Material Software Limited.
- Used for: application framework, user interface, audio and MIDI I/O, audio
  file formats, plug-in hosting (linked into MyDAW.exe)

## VST 3 SDK

- Source: bundled with JUCE (`modules/.../VST3_SDK`); upstream
  https://github.com/steinbergmedia/vst3sdk. The build stops if the bundled SDK
  is older than 3.8, the first MIT licensed version.
- License: MIT License, Copyright (c) Steinberg Media Technologies GmbH
- Used for: hosting VST3 plug-ins (linked into MyDAW.exe)
- VST is a registered trademark of Steinberg Media Technologies GmbH.

## ASIO® SDK 2.3.5

- Source: `ThirdParty/ASIOSDK` in this repository (obtained from
  https://www.steinberg.net/developers/). Only the files MyDAW uses are
  included: `common/asio.h`, `common/asiosys.h`, `common/iasiodrv.h`, with the
  SDK's `LICENSE.txt`, and the ASIO Compatible logo.
- License: GNU General Public License v3 (one of the ASIO SDK's dual licenses;
  the other is Steinberg's proprietary licence, which MyDAW for Windows does
  not use). (c) 2026 Steinberg Media Technologies GmbH. The license text is in
  `licenses/GPL-3.0.txt`.
- Used for: talking to ASIO audio drivers (linked into MyDAW.exe)
- ASIO is a registered trademark of Steinberg Media Technologies GmbH.
  MyDAW for Windows follows the Steinberg ASIO Usage Guidelines.

## LAME

- Source: https://lame.sourceforge.io/ — LAME 3.100, unmodified. The released
  `libmp3lame.dll` is built from the official source archive
  (`lame-3.100.tar.gz`, SHA-256
  `ddfe36cab873794038ae2c1210557ad34857a4b6bdc515785d1da9e175b1da1e`) by
  `scripts/build-lame.ps1` with `scripts/lame/CMakeLists.txt`; that archive is
  included in the full source archive of each release (`ThirdParty/LAME`).
- License: GNU Lesser General Public License (LGPL) version 2 or later
- Used for: MP3 export. It ships as a separate, replaceable dynamic library
  (`libmp3lame.dll`, next to MyDAW.exe), loaded at run time; its license text
  ships as `LAME-COPYING.txt`. You may replace the library with your own build
  of LAME (a 64-bit DLL exporting LAME's usual API).

## Signalsmith Stretch and Signalsmith Linear

- Source: https://github.com/Signalsmith-Audio/signalsmith-stretch
  (commit 88061fd) and https://github.com/Signalsmith-Audio/linear
  (commit 7bb1c8f); the headers used are in `ThirdParty/signalsmith/`
- License: MIT License, Copyright (c) Geraint Luff / Signalsmith Audio Ltd.
  (the license texts are next to the headers)
- Used for: stretching audio clips that follow the tempo (linked into
  MyDAW.exe)

## ARA SDK 2.3.0

- Source: https://github.com/Celemony/ARA_SDK (tag releases/2.3.0); the two
  headers used are in `ThirdParty/ara/`
- License: Apache License 2.0 (the license text is next to the headers),
  Copyright (c) 2012-2025 Celemony Software GmbH
- Used for: editing audio clips in ARA plug-ins (part of MyDAW.exe)
- Melodyne is a trademark of Celemony Software GmbH and is not included.

## MyPlugIn (built-in effects)

- Source: https://github.com/ToshiSoftware/MyPlugIn
- License: MIT License, Copyright (c) 2026 ToshiSoftware
- Used for: the built-in effects (MyReverb, MyDelay, MyChorusPan,
  MyChannelStrip, MyDeEsser, MyMaximizer, MyTuner), ported to C++ in
  `Source/BuiltIn`. Code there that does not depend on JUCE remains available
  under the MIT License as well.

## Trademarks

Windows is a trademark of Microsoft Corporation. VST is a registered trademark
of Steinberg Media Technologies GmbH. ASIO is a registered trademark of
Steinberg Media Technologies GmbH. Other product names that appear in source
comments are trademarks of their respective owners and are mentioned only to
describe compatibility.
