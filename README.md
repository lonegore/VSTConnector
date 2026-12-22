<h1 align="center"><img src="docs/icon.png" width="32" height="32" alt="" align="absmiddle"> VST Connector</h1>

<h2 align="center">Real-time effects for your microphone and headphones</h2>

<p align="center">VST Connector is a free Windows app for processing audio with <strong>VST2 and VST3</strong> plugins.</p>
<p align="center">Clean up your voice for <strong>Discord or OBS</strong>, tune your headphones and save your settings as profiles.</p>

<p align="center">
  <a href="https://github.com/lonegore/VSTConnector/releases/download/v0.2.0/VST-Connector-0.2.0-x64.zip"><img src="docs/download-en.png" width="298" alt="Download VST Connector for Windows 10 / 11 x64 (ZIP)"></a>
</p>

<p align="center"><a href="README.ru.md">Русский</a> · <a href="https://github.com/lonegore/VSTConnector/releases">Releases</a> · <a href="LICENSE">License</a></p>

**Version 0.2.0** · Windows 10 / 11 x64 · [Release notes](https://github.com/lonegore/VSTConnector/releases/tag/v0.2.0)

Use **Virtual cable** to send your processed microphone to other apps and monitor it at a separate
volume. On compatible systems, [**Cable-free APO**](#cable-free-apo-experimental) applies effects
directly to individual microphones and playback devices.

![USB microphone routed to a virtual cable, with a voice effects chain and plugins grouped by maker](docs/screenshots/main-en.png)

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

## Cable-free APO (experimental)

This tab processes microphones, headphones and other playback devices. Select your normal microphone
in Discord or OBS: its sound comes through your chain without a virtual cable.

**Check first whether your computer qualifies.** By default Windows loads only audio components with a
Microsoft signature, and VST Connector has none. This mode works where that check is already turned off, for
example by an audio tool that uses the same technique. The app reads this setting and never changes it.
If Windows will not load the component, the tab says so. Use the virtual cable in that case.

1. Select a microphone or playback device. Add plugins with **+**, drag them into order or copy a profile.
2. Click **Enable** and approve the administrator prompt. Windows may briefly disconnect the device.
   On a USB headset this can interrupt both capture and playback.
   If prompted, reconnect it or restart Windows. Adding plugins later requires no restart.
3. Use the device and check for **Processing**. The latency estimate includes plugins and one Windows packet.
   Load shows the share of packet time spent processing, not total CPU usage.

- While VST Connector is closed, the microphone works without processing. To keep it processed, let the
  app start with Windows and minimised to the tray.
- **Mute** silences microphone routes in both modes. Playback continues. If you close the app while muted, the microphone stays silent until you start the
  app again or the other program reopens the microphone.
- One Windows packet, usually 10 ms, is added to the latency of the plugins.
- **Disable** brings back the previous settings of the device. The file of the component may disappear only
  after a restart.
- **Before you delete the app**, click **Settings → Disable on all devices**. If the app is already gone, download it
  again: it finds the devices that are still enabled.
- If Windows or a driver resets the device settings, the app says so. Click **Repair**.
- Other effects of the device are kept. If the required place is taken, the app changes nothing.
- Stop the cable route before enabling one of its devices here. The app blocks double processing.
- RAW streams and unsupported formats bypass processing and mute. Use a hardware mute switch or
  disconnect the microphone if you need to guarantee silence.

To share a chain, use **Add a device sharing this chain** and select another device. Enable each separately.
Each has its own plugin instances. Close the plugin editor to apply changes to the other devices.
To keep the current settings and edit them separately, click **+** on a linked device and choose
**Make this chain independent**.

Both tabs share the **Profiles…** menu. On **Cable-free APO**, select a device group before saving.
`Ctrl+S` saves its chain to the selected profile. If the cable tab uses that profile, the app asks
for a new name to keep the cable settings intact. **Import from Light Host** adds a profile to the library.
Choose **None** in the device row or the top profile list to keep the group's plugins and settings
without a named profile. The original profile stays in the library.
Click the status bar for **Audio details** across devices. Hover over a value for an explanation.

**Profiles… → Import Equalizer APO**
previews `Device` and `VSTPlugin` lines from a trusted `config.txt`. Scan the VST2
folders first. Check the missing and skipped counts: includes, conditional rules and other filters are unsupported.
Import adds disabled routes and leaves the original file alone. Check the settings before enabling a device.
An occupied effects slot can prevent activation. To undo, disable the new routes and remove them.
Chains are stored in `%APPDATA%\VST Connector\apo-drafts.json`, separate from profiles.

![Microphone chain and a collapsed output group with test devices](docs/screenshots/direct-en.png)

## Running in the background

Close the window to keep the host in the tray. Right-click its icon to mute, listen, change
profiles, edit effects, including those of cable-free devices, or **Exit**. The C is lime while processing or
ready, grey when stopped, amber when muted or waiting for a device, and red on error. Hover for the exact status
of both modes.

Under **Settings → Startup**, you can start with Windows, open in the tray and start processing
automatically. Each option is off by default. Monitoring stays off on launch.

Drag panels by their titles. Each tab remembers its own layout. Right-click a title to restore
that tab's default layout. On **Cable-free APO**, drag the dotted handle to the left of a device
to move it together with its effects. Press **Esc** to cancel a drag.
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
