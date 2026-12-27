<h1 align="center"><img src="docs/assets/icon.png" width="24" height="24" alt=""> VST Connector</h1>

<h2 align="center">Real-time effects for your microphone, guitar and headphones</h2>

<p align="center">VST Connector is a free <strong>VST host for Windows 10 and 11</strong>. Use VST2 and VST3 plugins to process your microphone or system audio.</p>
<p align="center">Reduce background noise with a plugin or use the built-in voice changer to adjust your speed and pitch together in <strong>Discord or OBS</strong>.</p>

<p align="center">
  <a href="https://github.com/lonegore/VSTConnector/releases/download/v0.5.0/VST-Connector-0.5.0-x64.zip"><img src="docs/assets/download-en.png" width="298" alt="Download VST Connector for Windows 10 / 11 x64 (ZIP)"></a>
</p>

<p align="center"><a href="docs/README.ru.md">Русский</a> · <a href="https://lonegore.github.io/VSTConnector/">Website &amp; voice demo</a> · <a href="https://github.com/lonegore/VSTConnector/releases">Releases</a> · <a href="LICENSE">License</a></p>

- **Virtual cable:** Send your voice through a virtual audio cable to Discord or OBS. Set the headphone monitoring volume separately.
- [**Cable-free APO**](#cable-free-apo-experimental): On compatible systems, give each microphone and playback device its own chain of effects.
- [**ASIO guitar input**](#guitar-through-asio): Play through a virtual amp and mix the guitar with your voice.
- [**Voice speed**](#voice-speed): Slow down or speed up speech from 0.75× to 1.25×. Slower speech sounds lower, and faster speech sounds higher.

![USB microphone routed to a virtual cable, with a voice effects chain and plugins grouped by maker](docs/screenshots/0.5.0/main-en.png)

*Example devices and effects. Install your own 64-bit plugins and virtual audio cable separately.*

## Virtual cable quick start

1. Extract the archive and run `VST Connector.exe`.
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

## Guitar through ASIO

Use the **ASIO** tab to play through a virtual amp and hear it in your headphones without opening
FL Studio or another DAW. Guitar has its own effect chain and profiles.

Plug your guitar and headphones into the same interface. Turn off direct monitoring, select the
interface's 64-bit ASIO driver, instrument input and headphone pair. Try 48 kHz and 128 samples
if available. Add your amp and cabinet plugins, then press **Start**. For headphones only, leave
**Send to microphone** off. You won't need APO or a virtual cable.

![ASIO driver, mono input, headphone pair, meters and effects](docs/screenshots/0.5.0/asio-en.png)

### Share guitar and voice in Discord or OBS

1. Enable your voice microphone under **Cable-free APO**. A separate USB microphone works too.
2. Stop ASIO, select that input under **Send to microphone**, then press **Start** again.
3. Select the same microphone in Discord or OBS. Adjust **Guitar level** to balance it against your voice.

![Sending guitar to Studio USB Microphone at −6 dB](docs/screenshots/0.5.0/asio-mix-en.png)

The guitar goes through its VST chain to your headphones. The background APO engine receives
a copy, matches the microphone's sample rate and mixes it in **after the voice effects**.
This keeps your voice gate from cutting off guitar notes. The slider changes only that copy.

**Every app using this microphone through APO receives the mix.** Mute ASIO to keep speaking
without sharing the guitar. Muting the microphone silences both signals for those apps.
See the [ASIO guide](docs/ASIO.md#guitar-through-asio) for levels, latency and diagnostics.

## Working with effects

- **Chain:** mix VST2 and VST3, drag rows to reorder them and open each plugin's editor with
  **Edit**. Use the switch beside an effect or **Bypass all** to compare the sound.
- **Unload.** Bypass a plugin and click **Unload** to free memory. Its settings and chain position
  survive a restart. **Load** brings it back in bypass. Checking the box loads and enables it.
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

![Light Host import preview with plugin versions and saved settings](docs/screenshots/0.5.0/import-en.png)

![Plugin folders and scan report](docs/screenshots/0.5.0/folders-en.png)

![Startup options, audio channels, language and updates](docs/screenshots/0.5.0/settings-en.png)

</details>

## Cable-free APO (experimental)

This tab processes microphones, headphones and other playback devices. Select your normal microphone
in Discord or OBS: its sound comes through your chain without a virtual cable.

**Check first whether your computer qualifies.** By default Windows loads only audio components with a
Microsoft signature, and VST Connector has none. Enabling a device therefore turns off system-wide Protected
Audio DG protection (`DisableProtectedAudioDG=1`), as Equalizer APO does. This may affect playback of protected
DRM audio. Uninstalling the APO from the last device restores the previous value. If the component does not load
right away, restart Windows.

1. Select a microphone or playback device. Add plugins with **+**, drag them into order or copy a profile.
2. Click **Install APO** and approve the administrator prompt. Windows may briefly disconnect the device.
   On a USB headset this can interrupt both capture and playback.
   If prompted, click **Restart device**. The selected input or output briefly turns off and back on.
   If Windows cannot re-enable it, check the device in Windows sound settings. Adding plugins later requires no restart.
3. Use the device and check for **Running** in the header. The latency estimate includes plugins and one Windows packet.
   Load shows the share of packet time spent processing, not total CPU usage.

- Cable-free effects keep running after **Exit**. A separate instance of `VST Connector.exe` starts at
  Windows sign-in while any device is enabled. Reopen the app to control the same plugins.
- **Mute** silences microphone routes on the cable and APO tabs. ASIO has its own mute. Playback continues. Cable-free microphones stay
  muted after **Exit**. Reopen the app to unmute them.
- One Windows packet, usually 10 ms, is added to the latency of the plugins.
- **Monitoring:** select a microphone with APO installed, choose headphones and press **Listen**
  to hear the signal Windows sends to apps. With one installed microphone you can also start
  listening from an output row. Listening stays on the same input until stopped.
- **Uninstall APO** removes the APO from this device only and keeps your plugin chain.
  Windows may need a restart to delete the component file.
- **Before you delete the app**, click **Settings → Uninstall APO from all devices**. If the app is already gone, download it
  again: it finds the devices that are still enabled.
- If Windows or a driver resets the device settings, the app says so. Click **Repair**.
- If sound stops working, open **Audio details → Check audio** on the cable-free tab. The app checks whether
  Windows can open devices with the APO without recording or playing audio. Repeated `0x887C003A` errors
  offer **Restore audio**. Finish calls and recordings first: after confirmation, restarting the Windows Audio
  service briefly interrupts audio in all apps.
- If another APO blocks installation, the row shows its name when available. For the legacy Equalizer APO
  Pre-Mix and Post-Mix pair, **Manage APO → Replace APO** switches just this device to VST Connector.
  **Uninstall APO** restores the pair if Equalizer APO is still installed and the slots are free.
  Other conflicting effects stay in place.
- Stop the cable route before enabling one of its devices here. The app blocks double processing.
- RAW streams and unsupported formats bypass processing and mute. Use a hardware mute switch or
  disconnect the microphone if you need to guarantee silence.

To share a chain, use **Add a device sharing this chain** and select another device. Install the APO on each device separately.
Each has its own plugin instances. Close the plugin editor to apply changes to the other devices.
To keep the current settings and edit them separately, click **+** on a linked device and choose
**Make this chain independent**.

The cable, APO and ASIO tabs share the **Profiles…** menu. On **Cable-free APO**, select a device group before saving.
`Ctrl+S` saves its chain to the selected profile. If the cable tab uses that profile, the app asks
for a new name to keep the cable settings intact. **Import from Light Host** adds a profile to the library.
Choose **None** in the device row or the top profile list to keep the group's plugins and settings
without a named profile. The original profile stays in the library.
Use the **power button** in a device header to pass audio through that input or output without effects.
This choice survives a restart and stays independent for each device, even with a shared chain.
To move an installed APO, switch off processing in its row, select a free device of the same kind and confirm
**Move APO**. The chain keeps its settings and stays off. Both devices may briefly disconnect.

At startup, APO inputs and outputs take turns loading one plugin at a time. Audio passes through unchanged until the first effect is ready.
Loaded effects keep processing in chain order as the next ones load. Bypassed plugins load last.
Each new effect fades in over 5 ms after its reported latency. Volume can change as effects take over.
Apps can hear your voice and background noise before noise suppression starts. **Mute** still works.

Each installed APO device shows a smoothed level in dB and a meter below its name, even with the chain collapsed. The bright marker holds the peak.
The meter follows the signal after effects, guitar mixing and mute. Click a red reading to clear the clipping warning.
When the APO or Voice speed tab shows an idle microphone, the app temporarily opens the selected input
so Windows can update the meter. With one available APO microphone, no selection is needed.
Windows may show its microphone indicator. Muting, hiding the window or leaving these tabs closes
the meter stream. No recording is saved.

**Stop** next to **Mute** pauses effects on all APO devices until **Start** or a full exit.
**Start** respects each device's switch and plugin bypass settings. Mute still works when stopped.

Click the status bar for **Audio details** across devices. Hover over a value for an explanation.
**Reset** clears the current mode's error counters without interrupting audio.

**Profiles… → Import Equalizer APO**
previews `Device` and `VSTPlugin` lines from a trusted `config.txt`. Scan the VST2
folders first. Check the missing and skipped counts: includes, conditional rules and other filters are unsupported.
Import adds disabled routes and leaves the original file alone. Check the settings before enabling a device.
An occupied effects slot can prevent activation. To undo, disable the new routes and remove them.
Chains are stored in `%APPDATA%\VST Connector\apo-drafts.json`, separate from profiles.

![Microphone level, per-device power switch and a collapsed output group](docs/screenshots/0.5.0/direct-en.png)

## Voice speed

Choose a source on **Voice speed**:

**Virtual cable:** select your microphone and the playback end of the cable, then click **Start**.
Select the recording end in Discord or OBS. This route has its own device choices and runs without the
first tab or its VST profile. A microphone with APO already includes its Windows effects.

![Independent microphone and cable selection on the Voice speed tab](docs/screenshots/0.5.0/voice-cable-en.png)

**APO:** select a microphone with APO installed and click **Enable effect**. All apps using that input receive
the result. Speed changes after the VST chain and before the ASIO guitar is mixed in.

![Voice speed, sensitivity and delay limit for an APO microphone](docs/screenshots/0.5.0/voice-en.png)

**Listen** plays the outgoing signal. Speed changes pitch, too. The delay bar shows queued speech,
excluding the roughly 30 ms used to detect pauses when changing speed.

- At **0.80×**, four seconds of speech take about five seconds. Pauses absorb the extra delay.
  At the selected limit, playback eases back to normal speed.
- At **1.25×**, the app can wait up to two seconds to build a reserve for ten seconds of continuous speech.
  A short phrase starts playing once a pause is detected. If the reserve runs out, speed approaches 1×.
- Increase **Sensitivity** for quiet words or reduce it if background noise counts as speech.
  Double-click the speed slider to return to 1×.
- **Stop** and **Disable effect** let queued speech finish. **Clear queue** discards it immediately, as does **Mute**.
  You can also stop the effect or clear a queue from the tray.

The app remembers your last source, panel layout and each source's controls. The effect starts off
in a new audio engine session. Reopening the window reconnects to an APO effect already running in the background.

## Running in the background

Close the window to keep the host in the tray. Right-click its icon to mute, listen, change
profiles, edit effects, including those of cable-free devices, or **Exit**. The C is lime while processing or
ready, grey when stopped, amber when muted or waiting for a device, and red on error. Hover for the exact status
of active modes. The **ASIO** submenu lets you mute or stop the guitar independently.

**Exit** closes the interface and stops cable and ASIO processing. **Stop all processing and exit** also stops
the APO engine until you reopen the app or sign in again. Uninstalling the APO from the last device removes its startup shortcut.

**Settings → Startup** controls the interface and cable mode. All three options are off by default.
Monitoring stays off on launch.

After a Windows restart, enabled APO devices load their plugins automatically at sign-in.
If the app closes while loading a plugin or opening its editor, reopening it during the same
Windows session lets you skip that plugin.

Drag panels by their titles. Each tab remembers its own layout. Right-click a title to restore
that tab's default layout. On **Cable-free APO**, drag the dotted handle to the left of a device
to move it together with its effects. Press **Esc** to cancel a drag.
Switch between English and Russian in the status bar. Settings, profiles and logs are stored
locally in `%APPDATA%\VST Connector`.

**Compatibility:** 64-bit audio effects only. The host supports WASAPI shared mode and ASIO. Active effects
run inside the host, so a faulty plugin can close it. See [known limitations](docs/TESTING.md#known-limitations).

## Updates

Open **Settings → Check for updates** to check the latest stable release on GitHub.
Checks run only on request. If an update is available, choose:

- **Download ZIP** to download the full package in your browser. Before replacing files, choose
  **Stop all processing and exit** in the tray, or **Exit** if no APO device is enabled.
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
.\cmake\build.ps1 -Preset release -Test      # configure, build, run all tests
.\cmake\build.ps1 -Preset release -Package   # portable zip in build\release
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
