# VST Connector

[![Release](https://img.shields.io/github/v/release/lonegore/VSTConnector?color=30363d&labelColor=21262d)](https://github.com/lonegore/VSTConnector/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/lonegore/VSTConnector/total?color=30363d&labelColor=21262d)](https://github.com/lonegore/VSTConnector/releases)
[![License](https://img.shields.io/github/license/lonegore/VSTConnector?color=30363d&labelColor=21262d)](LICENSE)

**Windows 10/11 x64** · **VST2 + VST3** · **WASAPI Shared** · [Русский](README.ru.md)

Process your microphone in real time with VST plugins. Send the result to Discord, OBS or any
app that accepts a microphone through a virtual audio cable. Listen to the same mix in your
headphones with a separate volume control.

![VST Connector showing a USB microphone, a chain of eight effects and a plugin browser grouped by maker](docs/screenshots/main-en.png)

*Example devices and effects. Install your own 64-bit plugins and virtual audio cable separately.*

## Quick start

1. In [Releases](https://github.com/lonegore/VSTConnector/releases/latest), download the ZIP ending in `-x64.zip`. Extract it and run `VST Connector.exe`.
   The host needs no installer or administrator rights.
2. Set **Input** to your microphone and **Output** to the **playback** end of the cable.
   Set both devices to the same sample rate in Windows, for example 48 kHz.
3. Press **Scan**. Find an effect by name or maker and click **+** to add it.
4. Press **Start** and speak. Check both meters. To hear yourself, select headphones under
   **Monitoring** and press **Listen**. Using speakers can cause feedback.
5. In Discord, open **Settings → Voice & Video** and choose the **recording** end of the cable
   as your input. In OBS, select that same device as an audio input source.

If you hear a doubled voice, check whether another host is sending the microphone to the same cable.
If your effects already handle noise suppression, echo cancellation or automatic gain, turn off
the corresponding options in Discord.

## Working with effects

- **Chain:** mix VST2 and VST3, drag rows to reorder them and open each plugin's editor with
  **Edit**. Use the switch beside an effect or **Bypass all** to compare the sound.
- **Profiles:** save a different chain for each use. Changes are saved during pauses in speech.
  Press `Ctrl+S` to save immediately.
- **Folders:** standard VST locations are preselected when present. Add custom folders and check
  the scan report for skipped files. Scanning runs plugin code in a separate process. Only scan
  trusted folders.
- **Audio:** choose a buffer size and watch the dropout counter. At 48 kHz, 480 samples represent
  10 ms of audio. Devices and plugins add their own latency. The host compensates for clock drift
  between devices.

### Moving from Light Host

Scan your plugin folders first. Open **Profiles → Import from Light Host** and select
`%APPDATA%\Light Host\Light Host.settings`. Review the order, bypass switches, saved settings
and matching versions. Confirm any substitutions before creating a new profile.
The original file stays untouched. Importing does not start audio.

<details>
<summary>View the import preview, plugin folders and startup settings</summary>

![Light Host import preview with plugin versions and saved settings](docs/screenshots/import-en.png)

![Plugin folders and scan report](docs/screenshots/folders-en.png)

![Startup options, audio channels, language and updates](docs/screenshots/settings-en.png)

</details>

## Running in the background

Close the window to keep the host in the tray. Right-click its icon to mute, listen, change
profiles, edit effects or **Exit**. The C is lime while processing, grey when stopped,
amber when muted or waiting for a device, and red on error. Hover for the exact status.

Under **Settings → Startup**, you can start with Windows, open in the tray and start processing
automatically. Each option is off by default. Monitoring stays off on launch.

Drag a panel by its title to move it. Right-click a title to restore the layout.
Switch between English and Russian in the status bar. Settings, profiles and logs are stored
locally in `%APPDATA%\VST Connector`.

**Compatibility:** 64-bit audio effects only. The host uses WASAPI shared mode. Active effects
run inside the host, so a faulty plugin can close it. See [known limitations](docs/TESTING.md#known-limitations).

## Updates

Open **Settings → Check for updates** to check the latest stable release on GitHub.
Checks run only on request. If an update is available, choose:

- **Download ZIP** to download the full package in your browser. Exit the host from the tray before replacing files.
- **Update and restart** to download and verify the ZIP against GitHub's SHA-256 digest, save the profile
  and restart from the same folder. Leave Settings open until the restart. Audio stops during the restart
  and resumes according to your startup settings.

Automatic installation needs a writable folder and updates only the EXE. The previous executable stays
beside it as a `.previous` backup.

## Building

Needs Windows 10 or 11 x64 and Visual Studio 2022 or newer with the *Desktop development with C++*
workload. CMake downloads JUCE once and verifies its hash. The
path of the project may contain spaces but only Latin letters; that is a limit of JUCE's build tool.

```powershell
.\build.ps1 -Preset release -Test      # configure, build, run all tests
.\build.ps1 -Preset release -Package   # portable zip in build\release
```

The same steps in a *x64 Native Tools* prompt:

```powershell
cmake --preset release
cmake --build --preset release
ctest --preset release --parallel 4
```

The tests need no microphone, open no audio device and use their own test plugins.

## Documentation

- [Structure and threads](docs/ARCHITECTURE.md)
- [Tests, measurements and known limitations](docs/TESTING.md)
- [Third-party components and licences](docs/THIRD_PARTY.md)

## Licence

[AGPL-3.0-only](LICENSE). VST is a trademark of Steinberg Media Technologies GmbH. This project is
independent and not affiliated with or endorsed by Steinberg, Discord or any plugin maker.
