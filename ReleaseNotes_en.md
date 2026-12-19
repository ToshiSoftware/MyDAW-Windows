# MyDAW for Windows Release Notes

[日本語](ReleaseNotes_jp.md)

Download: [Releases](https://github.com/ToshiSoftware/MyDAW-Windows/releases) (`MyDAW-<version>-Setup.exe`) · Mac version: [MyDAW](https://github.com/ToshiSoftware/MyDAW)

## Changes in 4.1 (Latest)

Released: 2026-12-18

- A startup window appears as soon as MyDAW is launched. Opening the audio device can take several seconds with some ASIO drivers, and nothing was shown until then.
- The version is shown with the build date and time (e.g. 4.1.20261218.2156) on the start screen and in About, as in the Mac version. Release tags and file names carry the same version.
- Waveforms zoomed in to the maximum are drawn from the audio samples themselves instead of stretched peaks, as in the Mac version.
- MIDI clips can be made without recording: double-click an empty part of an instrument track to make an empty one-bar clip at that bar and open it in the piano roll. In the piano roll, double-clicking outside the clip (the shaded part) opens the clip there, or makes a new one.
- Help > Check for Updates… looks for a newer version on GitHub. MyDAW also checks once a day at launch and speaks up only when a new version is out. The notice opens these release notes and the download page. At launch it appears at the top of the main window and does not block MyDAW: you can keep working or quit while it is shown.

## Changes in 4.0.1 and 4.0.2

Released: 2026-12-15

- An operation manual for the Windows version (PDF, English and Japanese). The installer puts it next to MyDAW; Help > MyDAW Help (F1) opens it.
- Track and folder names and the mixer labels are one step larger.
- MyMaximizer has the Mac version's two modes. MODERN (new inserts) is louder at the same settings and distorts low notes less; CHAR sets the speed of its limiter. CLASSIC is the previous sound, and projects saved before open in it.

## Changes in 4.0

Released: 2026-12-14

- The first release of the Windows version: the features of MyDAW 4.0 for Mac, on Windows.
- Recording and playback with ASIO® and WASAPI audio devices.
- Arranger editing, the mixer and volume automation, VST3 effects and instruments, MyDAW's built-in effects, MIDI recording and the piano roll.
- Projects (the `.mydaw` file and its `Recordings` folder) are shared with the Mac version: either version opens them.
- The installer can install for all users or only for you, and can associate `.mydaw` files with MyDAW.

ASIO is a registered trademark of Steinberg Media Technologies GmbH.
