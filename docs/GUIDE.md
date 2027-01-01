# VST Connector · User guide

[Overview](../README.md) · [Русский](GUIDE.ru.md)

Extract the ZIP and run `VST Connector.exe`. For SFX, run it as administrator. Start with **Plugins → Built-in** or scan your own trusted 64-bit plugins. The screenshots show example devices and effects.

## Built-in effects

Click **+** beside an effect, then **Open** in the chain. Each editor follows the signal at that point in the chain.

- **Compressor** evens out voices. Start with the amount and auto make-up gain. **Advanced** exposes threshold, ratio, attack, release, make-up gain and a low cut for the detector.
- **Equalizer** adjusts bass, midrange and treble. Expand the frequency controls to move each band or cut lows and highs independently.
- **Limiter** caps sample peaks. Its gain reduction graph stays at zero while the input stays below the ceiling.

Use the disk icon to save, rename or delete your presets. Choose **Custom** to return to the last manual settings in this instance. To free resources, bypass an effect and click **Unload**. Re-enabling it loads it again.

## Process one application without a cable

With [**Cable-free SFX**](#cable-free-sfx), you can add a compressor to voice chat and leave music playing through the same headphones unchanged.

1. Open **Cable-free → + Add application**. Apps with audio appear first, marked **Playing**. The list also includes saved apps, Windows playback sessions and common running browsers, players and voice clients. Use **Browse for EXE…** for anything missing.
2. On a compatible output, VST Connector offers to connect SFX if needed. Confirm to connect, or cancel to leave the output unchanged. Choose a profile with active effects beside the EXE to start processing. Click the **sliders icon** between + and × to connect later or change modes.
3. Keep VST Connector open or in the tray. Selecting a saved app focuses its row and preserves its settings.

Use the **power button in the row** to turn processing on or off. Hover over it or expand the row to check the output and processing status. The meter shows the level after effects. Drag apps and devices by the handle on the left. The order persists across restarts.

![Three built-in effects for Discord and a separate microphone chain](screenshots/0.7.2/application-profile-en.png)

To group apps, click the app name in a row and select the EXEs. A green square means selected, a grey square means unselected. The status on the right shows which apps are **Playing**, can play audio or are closed. Click a selected app again to remove it. Each row keeps at least one app. You can select up to 16 EXEs across all rows, with each EXE in just one row. The apps in a row share the profile, output and mode. Each app has its own audio processing chain.

![Adding and removing apps from a group](screenshots/0.7.2/application-group-en.png)

**Shared profiles.** Rows using the same profile share the effects, their order, individual bypass switches and plugin settings. Each row keeps its own output, power and whole-chain bypass. Chain edits save automatically. Close the plugin editor to pass parameter changes to the other instances. Choose **Profiles… → Save as…** for an independent copy. Use **+** beside the profile for an empty profile.

**Output.** New rows use SFX and **Windows default**. Select the default output in the player too so it follows Windows. Connect SFX separately on each output you use. A player pinned to specific headphones will keep playing through them. Saved rows keep their mode, output and power setting.

### Cable-free SFX

If you skipped setup, click the **sliders icon** beside the EXE. Choose **Cable-free SFX**, an output and a profile. Click **Connect SFX**, confirm and click **Apply**. Connecting turns off Protected Audio DG if it is on; the prompt warns about DRM audio. If Windows system effects are off, the prompt offers to turn them on too, including driver effects. This briefly interrupts **all audio on that output**.

The source app must play through the selected output. For example, switch Discord from **VST Connector - Discord** to your headphones if you previously used that route. Effects also apply to notifications from the same EXE. SFX requires a compatible output and shared, non-RAW 48 kHz stereo audio. [What changes in Windows](#cable-free-apo)

**Automatic setup.** If the driver has no stream effect list and the slot is free, VST Connector checks available connections without playing a sound. Audio on the output may pause several times during setup. The Windows enhancements checkbox does not need to be visible. If no method works, setup attempts to undo the changes and offers SAR.

**Check output.** If you hear no effect, run VST Connector as administrator and click this button. The check tests playback and communications separately. If the channel opens, restart the app and watch Pre-VST and Post-VST during playback. In Discord, check another participant’s voice.

If the check fails, you can **Copy report**. Review it before sharing: it includes the EXE filename, output name and Windows diagnostics. It contains no audio or full file paths.

The power button turns off processing for one row. **Disconnect SFX** removes the component for every app on the output. If VST Connector enabled system effects, it turns them back off when both SFX and the output APO are disconnected on that device. Protected Audio DG is restored when the last VST Connector effect is gone.

## Cable-free APO

**Cable-free microphone.** Set up effects on the **Cable-free** tab, then select your usual microphone in Discord or OBS. Every app receiving the microphone signal through APO hears your processed voice. You can create a separate chain for headphones or speakers.

**What changes in Windows.** Installing APO on a device or connecting SFX automatically disables system-wide Protected Audio DG (`DisableProtectedAudioDG=1`) so Windows can load the component without a Microsoft signature. This may affect DRM-protected audio. Removing the last APO or SFX restores the previous value, unless another program has changed it meanwhile.

1. Select a microphone or playback device. Add plugins with **+**, drag them into order or copy a profile.
2. Click **Install APO** and approve the administrator prompt. Windows may briefly disconnect the device.
   On a USB headset this can interrupt both capture and playback.
   If prompted, click **Restart device**. The selected input or output briefly turns off and back on.
   If Windows cannot re-enable it, check the device in Windows sound settings. Adding plugins later requires no restart.
3. Use the device and check for **Running** in the header. The latency estimate includes plugins and one Windows packet.
   Load shows the share of packet time spent processing, not total CPU usage.

![Microphone level, per-device power switch and a collapsed application row](screenshots/0.7.2/direct-en.png)

<details>
<summary>Device settings, monitoring and troubleshooting</summary>

- Device APO effects keep running after **Exit**. A separate instance of `VST Connector.exe` starts at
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
- If **Fix APO** appears in the **Output** row, click it and confirm. The app turns on Windows enhancements
  if needed, keeps the driver effects and checks that Windows loaded the APO. Audio briefly stops. If the
  check fails, the app tries to undo the changes. **Uninstall APO** restores the enhancements switch if the
  app changed it. If VST Connector SFX still uses that output, the switch is restored when SFX disconnects.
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

The cable, APO and ASIO tabs share the **Profiles…** menu. On **Cable-free**, select a device group before saving.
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
The meter follows the signal after effects, guitar mixing and mute. A peak above 0 dBFS turns the reading red. The warning clears two seconds after the last overload, or immediately if you click the reading.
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

</details>

## Choosing a mode and understanding latency

| Goal | Mode | Trade-off |
|---|---|---|
| Listen to an app with effects on headphones | Cable-free SFX | The app plays directly to a compatible output. Notifications from the same EXE also get processed. |
| Isolate Discord voice or use an output without SFX | Automatic (SAR) | Requires the SAR driver and an app that can play to the dedicated output. |
| Send audio to OBS or voice chat as a microphone | SAR virtual cable | Provides a recording input. Hearing it yourself requires monitoring, which adds latency. |

**Playback on Sony headphones.** On one Windows 10 PC at 48 kHz stereo, we timed nine markers per mode from submission by the app to delivery of the WASAPI loopback packet containing the marker on the Sony output. SFX and SAR used the same VST2 and VST3 chain with zero plug-in latency. These times exclude latency inside the headphones.

| Path | Median | Min–max |
|---|---:|---:|
| Direct, no VST | 30.00 ms | 29.96–30.05 ms |
| Cable-free SFX with VST | 40.00 ms | 39.96–40.03 ms |
| Automatic (SAR) with VST | 90.91 ms | 90.73–91.17 ms |

On this PC, packets arrived about **51 ms earlier** with SFX than with Automatic (SAR). Compared with direct playback, the SFX packet arrived 10 ms later and the marker started 1 ms further into the packet. The signal itself shifted by **11 ms** (528 frames). Results may vary on other systems.

**Time to the cable's recording input.** This test ended when the recording input delivered the packet. It excludes monitoring through the Sony output, so the numbers cannot be compared directly with the playback table. Each entry is the median of nine markers on Windows 10 at 48 kHz stereo. Discord and Browser are cable names.

| Cable | No VST | VST, Auto (10 ms) | VST, 5 ms |
|---|---:|---:|---:|
| VAC Full | 24.41 ms | — | — |
| SAR · Discord | 23.83 ms | 35.36 ms | 27.82 ms |
| SAR · Browser | 24.56 ms | 34.56 ms | 24.01 ms |

The cables performed similarly without effects. Switching from 10 to 5 ms saved about 5 ms after accounting for the marker's position within the packet. Sustained operation under load at 5 ms still needs testing.

**Plug-in latency.** In a separate SFX test on EarPods, a VST2 and VST3 chain shifted the signal by **11 ms** relative to direct playback. Adding 5 ms of latency in the VST3 plug-in brought the shift to **16 ms**. The second, untreated stream stayed in sync with its baseline.

## Voice speed

Choose a source on **Voice speed**:

**Virtual cable:** select your microphone and the playback end of the cable, then click **Start**.
Select the recording end in Discord or OBS. This route has its own device choices and runs without the
first tab or its VST profile. A microphone with APO already includes its Windows effects.

![Independent microphone and cable selection on the Voice speed tab](screenshots/0.7.2/voice-cable-en.png)

**APO:** select a microphone with APO installed and click **Enable effect**. All apps using that input receive
the result. Speed changes after the VST chain and before the ASIO guitar is mixed in.

![Voice speed, sensitivity and delay limit for an APO microphone](screenshots/0.7.2/voice-en.png)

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

## Automatic (SAR)

To process Discord voice separately, click the **sliders icon** in the app row and select **Automatic (SAR)**. If SFX is unavailable, click **Use SAR**. If the driver is missing, click **Install SAR** here and finish the Windows setup wizard. The app checks for the driver automatically. Choose a profile and your headphones, then click **Apply**.

Leave the app and Windows mixer outputs on Default. VST Connector assigns the app to a dedicated playback device and sends processed audio to your headphones. With **Windows default**, audio follows device changes with a possible brief pause.

Some apps need a restart. VST Connector clears its own mixer assignment on normal shutdown while the source app is running. If the app has already closed or a crash occurs, check the mixer the next time it starts.

**Discord.** Automatic routing switches only the communications output. Sounds on the main output bypass VST. If voice chat bypasses VST, open Voice & Video in Discord and select **VST Connector - Discord** as the output. Effects apply to everything on that output, including streams or notifications if Discord sends them there too. Keep this output reserved for Discord.

**Screen sharing.** During a call, **Communications** means the processed audio is marked as voice so capture apps can exclude it. If that mode fails, VST Connector switches to **Standard output** on the same device. Capturing the entire device can still include the call. If listeners hear themselves, try sharing just the game window.

If the headphones or dedicated output disconnect, VST Connector retries after 2 seconds, then 5 seconds, then every 30 seconds. Stop retries with the power button in the app's row.

### Manual · spare output

Send the original audio to a spare device and mute that device in Windows. This silences every app on it. Keep the application itself unmuted.

Manual mode requires WASAPI process loopback and a single active output. Switching can briefly interrupt playback. Select a new EXE path after an update that moves the app. This processes playback only; it does not create a microphone.

## Via cable

1. Open **Via cable**. Using an existing cable requires no administrator rights. If you need a cable, [create one](#virtual-cable).
2. Set **Input** to your microphone and **Output** to the **playback** end of the cable.
   Set both devices to the same sample rate in Windows, for example 48 kHz.
3. Click **+** beside a built-in effect or use **Scan** to find a VST plugin by name or maker.
4. Press **Start** and speak. Check both meters. To hear yourself, select headphones under
   **Monitoring** and press **Listen**. Using speakers can cause feedback.
5. In Discord, open **Settings → Voice & Video** and choose the **recording** end of the cable
   as your input. In OBS, select that same device as an audio input source.

Find **Virtual cable** on the left below the tabs, with **Start**, **Mute** and **Windows sound settings…** on the right.
**Mute** silences the effects chain here. In **Virtual cable**, it silences the selected cable’s output.
Press **← Back to effects** or `Esc` to return.

If you hear a doubled voice, check whether another host is sending the microphone to the same cable.
If your effects already handle noise suppression, echo cancellation or automatic gain, turn off
the corresponding options in Discord.

![USB microphone routed to a virtual cable, with a voice effects chain and plugins grouped by maker](screenshots/0.7.2/main-en.png)

## Virtual cable

Open **Via cable → Virtual cable → + Add cable**, give the cable a name and choose a monitoring output. During initial setup, VST Connector offers to install the SAR driver and service if needed.

Windows shows two devices with the same name. Send the app's audio to the playback device and choose the matching recording device in OBS or voice chat. [Set up cables, monitoring and effects](CABLES.md#english)

## Guitar through ASIO

Use the **ASIO** tab to apply your own VST effects to your guitar and hear the result in your headphones
without opening FL Studio or another DAW. Guitar has its own effect chain and profiles.

Plug your guitar and headphones into the same interface. Turn off direct monitoring, select the
interface's 64-bit ASIO driver, instrument input and headphone pair. Try 48 kHz and 128 samples
if available. Add your amp and cabinet plugins, then press **Start**. For headphones only, leave
**Send to microphone** off. You won't need APO or a virtual cable.

![ASIO driver, mono input, headphone pair, meters and effects](screenshots/0.7.2/asio-en.png)

### Share guitar and voice in Discord or OBS

1. Enable your voice microphone under **Cable-free**. A separate USB microphone works too.
2. Stop ASIO, select that input under **Send to microphone**, then press **Start** again.
3. Select the same microphone in Discord or OBS. Adjust **Guitar level** to balance it against your voice.

![Sending guitar to Studio USB Microphone at −6 dB](screenshots/0.7.2/asio-mix-en.png)

The guitar goes through its VST chain to your headphones. The background APO engine receives
a copy, matches the microphone's sample rate and mixes it in **after the voice effects**.
This keeps your voice gate from cutting off guitar notes. The slider changes only that copy.

**Every app using this microphone through APO receives the mix.** Mute ASIO to keep speaking
without sharing the guitar. Muting the microphone silences both signals for those apps.
See the [ASIO guide](ASIO.md#guitar-through-asio) for levels, latency and diagnostics.

## Working with effects

- **Chain:** mix VST2 and VST3, drag rows to reorder them and open each plugin's editor with
  **Edit**. Use the switch beside an effect or **Bypass all** to compare the sound.
- **Unload.** Bypass a plugin and click **Unload** to free memory. Its settings and chain position
  survive a restart. **Load** brings it back in bypass. Checking the box loads and enables it.
- **Profiles:** to set up a separate chain for streaming, choose **Profiles… → Save as…** and name the copy. Your voice chat profile keeps its original settings.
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

![Light Host import preview with plugin versions and saved settings](screenshots/0.7.2/import-en.png)

![Plugin folders and scan report](screenshots/0.7.2/folders-en.png)

![Startup options, audio channels, language and updates](screenshots/0.7.2/settings-en.png)

</details>

## Running in the background

Close the window to keep the host in the tray. Right-click its icon to mute, listen, change
profiles, edit effects, including those of cable-free devices, or **Exit**. The C is lime while processing or
ready, grey when stopped, amber when muted or waiting for a device, and red on error. Hover for the exact status
of active modes. The **ASIO** submenu lets you mute or stop the guitar independently.

All three exit commands close the interface and stop application processing, **Via cable** and ASIO. From top to bottom:

- **Exit and turn off APO and cables** also stops the effects host and disconnects the virtual pairs. Reopening VST Connector restores the enabled pairs. Their settings and startup configuration are preserved.
- **Exit and turn off APO** keeps the virtual pairs available. They pass the original sound or silence according to each cable's mute settings.
- **Exit** keeps the background effects and virtual cables running.

**Settings → Startup** controls the interface and cable mode. All three options are off by default.
Monitoring stays off on launch.

After a Windows restart, enabled APO devices load their plugins automatically at sign-in.
If the app closes while loading a plugin or opening its editor, reopening it during the same
Windows session lets you skip that plugin.

Drag panels by their titles. Each tab remembers its own layout. Right-click a title to restore
that tab's default layout. On **Cable-free**, drag the dotted handle to the left of a device
to move it together with its effects. Press **Esc** to cancel a drag.
Switch between English and Russian in the status bar. Settings, profiles and logs are stored
locally in `%APPDATA%\VST Connector`.

**Compatibility:** 64-bit audio effects only. The host supports WASAPI shared mode and ASIO. Active effects
run inside the host, so a faulty plugin can close it. See [known limitations](TESTING.md#known-limitations).

## Updates

Open **Settings → Check for updates**. If an update is available, choose **Update and restart**
and leave Settings open until the app restarts. VST Connector checks stable GitHub releases only
on request. It downloads the ZIP, verifies it against GitHub's SHA-256 digest, saves your profile
and restarts from the same folder. Audio processing pauses during the restart and resumes
according to your startup settings.

Automatic installation needs a writable folder and updates only the EXE. After a normal startup,
VST Connector removes verified `.previous` copies of its executable from that folder. It retries locked files on a later launch.

**If the in-app update fails**, select **Download ZIP**. Save your profile and choose
**Exit and turn off APO and cables** in the tray (**Stop all processing and exit** in 0.5.0).
Back up `%APPDATA%\VST Connector`, extract the contents of the folder inside the ZIP into
your existing program folder and start `VST Connector.exe`.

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

- [Structure and threads](ARCHITECTURE.md)
- [Tests, measurements and known limitations](TESTING.md)
- [Third-party components and licences](THIRD_PARTY.md)

## Licence

[AGPL-3.0-only](../LICENSE). VST is a trademark of Steinberg Media Technologies GmbH. This project is
independent and not affiliated with or endorsed by Steinberg, Discord or any plugin maker.
