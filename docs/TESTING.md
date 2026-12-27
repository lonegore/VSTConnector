# Tests, measurements and limitations

## Automatic tests

`.\cmake\build.ps1 -Preset release -Test` runs ten groups. They use synthetic signals, temporary folders,
their own VST2 and VST3 test effects and devices that do not exist. No audio device is opened, the
real startup folder is not touched. A single group: `ctest --preset release -R Signal`.

| Group | Covers |
|---|---|
| Asio | Simulated JUCE driver, mono input 2, two output pairs, 64/128/256 frames, real VST2/VST3 effects, mute, unload, busy device, latency estimates, disconnect, silence after failure and manual restart. Capture also verifies guitar plus voice with the separate APO engine at 44.1 and 48 kHz, paused and muted mix states, live guitar level changes without affecting voice or headphones, independent mute and no second monitor. |
| PluginFormats | Both formats: scan, create, process, editor, state, second instance, release. VST3: saved latency before the first block in both startup orders and after a stream format change |
| Signal | Transparency, bypass with a sine, listening does not alter the main output, clock drift, mute, editing under load, a hanging plugin, NaN, every buffer size on 10 ms packets |
| Scanner | Duplicates, crash, timeout, results while a plugin hangs, 32-bit files, cancelling, unchanged files, no leftover processes |
| Import | Light Host order and key rules, damaged and hostile files, matching, states of both formats |
| State | Profiles, backup, newer versions, failed writes, settings, interrupted runs, texts |
| App | Chain, latency, profiles and taking over plugins, independent copies for devices, repeated saving of locked files, missing plugins, waiting for devices, 20 start and exit cycles, release metadata and ZIP verification |
| Capture | Capture and playback on isolated registry keys, simultaneous streams, overlapping microphone sessions, conflict names, confirmed Equalizer APO replacement and restoration, updates, refusals, safe start, mute, status and tray menu |
| Ui | Both languages, all dialogs, small window, 125 to 200 % scaling, keyboard, tray menu, drop-down lists, level display, moving rows and panels, clearing the selection, notice overlays preserving list sizes and scroll positions |
| Process | The real program: eight startup combinations, second start, closing to the tray, end of session, killed process, replacement and restart of a disposable executable |

Set `VSTC_SNAPSHOTS` to a folder to keep the pictures the Ui group renders. The documentation
uses the `main`, `direct`, `settings`, `folders` and `import` pictures in English and Russian.
The test supplies three connected devices, a simulated APO session and distinct effect names.
It does not read the user's device names, plugin folders or profiles.

`.\cmake\build.ps1 -Preset release -Test -Package` also checks the ZIP against the list of expected
files and rejects empty, duplicate, missing or additional files. CI uploads only that archive.

For an optional live GitHub check, set `VSTC_TEST_RELEASE` (version without `v`),
`VSTC_TEST_DIGEST` (lowercase SHA-256 hex) and `VSTC_TEST_BYTES` (ZIP size) before running
the App group. This verifies the public download in memory. CI runs offline by default.

`App` pauses the test VST3 inside `GetPluginFactory` until the message loop switches to another
profile. The replacement must load and the interrupted plugin must not reappear. `Capture` opens
both tabs during direct startup, then opens a single cable editor and checks that the remaining
cable effects only load on Start.

### Cable-free devices

`Capture` holds the message thread during startup and checks dry playback, dry capture and a microphone
muted before its first packet. It checks mute changes during loading, independent starts and silence
while replacing an already running chain. A separate test blocks the third microphone VST3 during
startup and checks that the first two effects and the output device keep processing. Bypassed
plugins load last. `Signal` checks both channels sample by sample across a plugin's reported
latency and 5 ms fade, including transitions that span several packets.
The per-device meters are checked after effects and mute, including a peak and return to silence across the engine process boundary.
An injected meter client tests visibility, mute, an existing capture stream, and an idle but connected APO graph.
Voice speed tests measure the duration and pitch of synthetic stereo phrases, buffering and delay limits, queue clearing,
background engine control and the separation between saved values and the session-only switch. On cable stop,
the remaining words play out while a louder test signal at the input stays out of the output.
Tests at 44.1, 48 and 96 kHz cover a quiet onset over a varying hum, 1 ms clicks across detector
boundaries, and live changes from 0.75× to 1.25× and back. They check that a microphone at unity
needs no queue and that 70 seconds of continuous speech survive multiple buffer wraps.
`State` and `Ui` cover the last selected source, panel arrangement and tray actions.
The UI tests select an independent cable output, check the first tab's settings, reject a second
speed change on one microphone and check the layout at several window sizes. In both modes,
each slider spans the panel with its label and value above it. Only the width of
the speed controls grows. Signal and Monitoring stay aligned with the right edge at a fixed height.
`Ui` checks intermediate slider positions on click and double-click reset, immediate dragging
and a single value change per click, including when Windows animations are off.
UI tests check the gap below the device selector, the smoothed dB readout and immediate peak and clip indications.
`Ui` checks the compact header on a collapsed device at minimum window size in both languages.
It moves a powered-off test chain between two simulated devices, verifies the processed level after
powering it back on and checks rollback with an occupied destination and a write-denied source.
It also unloads a bypassed plugin in the background engine, reconnects the interface and checks
that Load preserves bypass and enabling restores the saved gain. `App` repeats the restart and
state checks for VST2 and VST3. `Ui` checks the Unload link beside Bypass, its position in narrow
rows, the Load button and the localized tooltips.
`Signal` feeds mono, stereo and silent packets into the APO monitoring path. `Ui` checks
the panel below Audio devices, enables Listen only after installation on a simulated microphone
and verifies that a failed connection stays on that tab. It also checks that device statistics
wrap between measurements at four widths in both languages.

`Ui` checks independent input and output groups in both languages, including selection, dragging,
keyboard bypass, catalogue insertion, deletion and opening a separate test VST3 editor. Switching
tabs preserves edits. The tests move device rows, cancel a drag with Escape and reload the saved
order. Device headers keep their width when expanding a chain brings up the scrollbar. The power button
works even with a collapsed chain. Moving the catalogue on one tab must preserve the layout on the other tab.
Removing the second effect leaves exactly one row. Wheel scrolling checks intermediate frames in the
chain, device list and catalogue. Only a chain that fits in full passes the wheel on to the devices.
The dragged effect and device rows must both retain the full selection stripe and cast a shadow.
Collapsed devices use the same height, separators and frame timing as effects. Drag slowly through
several rows, reverse mid-slide and hold at the viewport edge to exercise scrolling.
Choose **None** in both profile selectors on the APO tab. Check that the device chain survives
reopening, linked devices stay linked, and the cable profile remains selected on the cable tab.
Check the profile commands on both tabs, including saving a device chain while its source profile
is active on the cable tab. The cable profile must remain intact. Click the status bar on each tab
and check the audio details and hover hints in both languages.
With animations enabled, switch to Cable-free and back mid-slide: the pages should stay adjacent
and reverse from their current position. The live chain and device choices must stay unchanged. `State` covers empty
workspaces, disconnected devices, corrupt plugin data, backups and files from newer versions.

`Capture` works on a key of its own below `HKEY_CURRENT_USER` and a temporary folder, never on real devices.
After removal every key and value must be the same as before. It covers a second microphone, an effect of the
old kind, values that others have changed meanwhile, occupied places, another version, hostile device names and all
reasons to refuse. It also covers missing notes, a refused removal, settings reset by Windows, repairing and disabling all
microphones, one failure among several, and the end of the program during a change. A program without a window then processes a simulated stream, also after a restart. After a
simulated crash it loads no plugin until the user has chosen, and the microphone itself goes on working.

`Capture` holds the previous DLL open during an upgrade and verifies that both registrations survive until
the file is released. Synthetic stream probes and a fake service callback cover `0x887C003A`, an unrelated
exclusive-mode error, stale confirmation, recovery before elevation and a successful recheck. Tests never
restart Windows Audio. For release builds, relink the same APO twice and compare the SHA-256 digests.

`Capture` simulates a failed driver restart and clicks **Restart device** with identically named input and output
endpoints. Only the original endpoint may switch. Re-enabling is retried and an already disabled endpoint stays off.

`State` checks incomplete markers, legacy `running` entries, a previous Windows logon and a marker
older than the current boot. `Process` terminates a settled test instance and checks that `--autostart`
resumes waiting for the configured devices. `Capture` tests both the interface and the standalone APO
shortcut with leftover markers, and verifies that a pending plugin load in this session still offers recovery.

`Capture` also launches the real `--apo-engine` with a temporary startup shortcut, an isolated device
registry and a synthetic audio stream. It checks VST3 output across interface exit and reconnect,
live edits, mute, full exit, safe start, shortcut launch and removal of the final device.

`PluginFormats` starts `CapturePeer`, a second process that loads the DLL directly through its class factory. It
checks both initialization structures of Windows, aggregation, format rejection, latency, reset, re-lock and unload.
The host of the program connects to its streams six times. Every returned sample is checked, exactly
480 frames after it went in, with packets of 1 to 480 frames. After the host has left, the microphone must come back
at once and without its last reply. The peer also checks that every page used by the callback is locked, that a refused
lock leaves nothing behind, and that neither process gains handles or views over the cycles.

A model of the bridge without processes sends 3000 packets of random length for each of four formats, about one
reply in ten late. `Signal` stops a host while an effect is still working, refuses a second host and lets the next one
take over a running stream.

`vstc_capture_live` checks an enabled microphone on a real computer. It replaces the voice with a test tone and records
nothing. It is built with `-CMakeArgs '-DVSTC_BUILD_BENCH=ON'` and does not belong to the product.

## Measurements

Windows 10 22H2 x64, Ryzen 7 5800X3D, 48 kHz, Release, 2026-12-22.

**Host without sound** (`tests/bench/measure.ps1`; processing stopped, test effects, 8 s per line):

| State | CPU, one core | Working set | Private memory | Threads |
|---|---|---|---|---|
| Empty chain, window open | 0.2 % | 63 MB | 130 MB | 71 |
| Empty chain, started in the tray | 0.0 % | 21 MB | 64 MB | 7 |
| 10 effects, window open | 1.0 % | 66 MB | 137 MB | 78 |
| 10 effects, started in the tray | 0.0 % | 22 MB | 65 MB | 7 |

CPU with an open window varied between 0.2 and 1.1 % from run to run. Memory and threads include the
graphics driver and overlay tools that load themselves into every program on the test machine.

In this benchmark the window appeared after about
340 ms (median of five starts). After the window has been open once, the graphics driver stays
loaded: in the tray the program then uses 0 % CPU, about 64 MB working set and 146 MB private memory.

**With a USB microphone and a virtual cable** (one run of about 54 s, 48 kHz, 480 samples, muted, no
headphones, 10 test effects): no dropouts, clean exit. CPU 1.7 % of one core with the window open and
0.3 % in the tray, measured over 22 s each; 71 MB working set. The input meter moved, the output stayed
silent. The latency was not measured. Calculated for this case: about 18 ms in the bridge, including the
block, and 5 ms in the playback queue, plus whatever the devices themselves add.

**Scan** (172 plugin files of many vendors, 140 of them usable effects): 11 to 24 s; one after the other
it took 67 s. The spread comes from one plugin that sometimes takes about 21 s to answer. The others are
in the catalogue and can be used meanwhile.

**Buffer sizes.** A device with a fixed 10 ms period delivers 480 frames at 48 kHz whatever is chosen.
Smaller buffers do not shorten the path. Sizes that are no multiple of 480 lengthen it: the bridge has
to cover packet + buffer − their greatest common divisor, for example 960 frames for a buffer of 512.

**Clock correction** (simulated, blocks of 480): 22.7 ms from entering to leaving the bridge, including
the block itself. Drift of ±50 and ±300 ppm is corrected without dropouts; everything except the test
tone stays below −93 dB. With equal clocks the signal is unchanged.

**Playback queue** (`vstc_audio_bench`, 10 s of silence on one device with a 10 ms period): 480 frames
(10 ms) and no late wake-up. The JUCE layer keeps about 1050 frames (22 ms) on the same device; this
value was derived from its code and one measurement.

**Reply time of a capture session** (`vstc_capture_bench`, two ordinary processes, synthetic signal, 16 logical
cores, other programs running as usual). A real-time thread calls `CaptureBridge` at the pace of a device
and never waits. One effect that takes 20 % of a packet stands in for the plugins. Median / 99.9 % / longest
in ms, 20 s per line; the effect itself accounts for 2.0 and 0.53 ms:

| Packet | Busy cores | Host woken by an event | Host polls with a 1 ms timer |
|---|---|---|---|
| 10 ms | none | 2.01 / 2.21 / 2.25 | 3.00 / 3.75 / 3.77 |
| 10 ms | 8 of 16 | 2.01 / 2.08 / 2.15 | 3.00 / 3.53 / 3.57 |
| 2.67 ms | none | 0.54 / 0.56 / 2.07 | 1.53 / 2.05 / 3.49, 2 packets lost |
| 2.67 ms | 8 of 16 | 0.54 / 0.79 / 0.94 | 1.53 / 2.04 / 2.81, 2 packets lost |

- With the event no packet was lost in 19 000, nor in a second run of 10 s per line. Its longest replies were
  2.35 ms for 10 ms packets and 1.87 ms for 2.67 ms packets.
- Waking the host takes about 5 us. `SetEvent` costs the calling thread 1.2 us, 24 us at worst; the bridge
  itself 1 to 3 us, 16 us at worst. Without effect time the host uses 0.2 % of one core with the event and
  0.3 % with the timer.
- With an effect of 80 % of a packet the event still loses nothing at 10 ms. At 2.67 ms it lost 4 and 5 of
  1875 packets, although no reply took longer than a packet: the test client had been woken late and called
  again too soon. The timer lost four packets out of five there.
- **Every core busy** (short runs of 2 to 5 s, event): nothing lost at 10 ms, longest reply 7.2 ms. At 2.67 ms
  about 13 % of the packets were lost in the 5 s runs. Threads stopped for 2 ms at a time, even within the
  callback, whatever the priority of the load. With the ordinary priority `TIME_CRITICAL` instead of the
  Windows audio scheduler (MMCSS) these stops disappeared and about 1 % was lost; with 8 of 16 cores busy
  there were none either. That fits the 20 % of processor time that MMCSS reserves for other threads, but was
  not proven. `WasapiStream` uses MMCSS too; whether the cable route suffers in the same way was not measured.

The client is paced by a timer with a step of 0.5 ms, not by a device. The effect takes a fixed time, so
plugins that become slower under load are not covered. None of this can be transferred to `audiodg.exe`.
The timer column comes from an earlier test host; the program uses the event only.
`vstc_capture_bench` repeats the measurement; its option `full` keeps every core busy for five seconds per
case and can interrupt all sound on the computer.

**Cable-free on real devices** (`vstc_capture_live`, a USB headset adapter and a webcam, both idle before; 48 kHz,
packets of 480 frames, the host with ordinary user rights, the DLL inside `audiodg.exe`):

- Every sample a listening program received was the test tone, without a gap. Both microphones ran at the same time.
- 20 minutes without a break: 120,000 packets, none lost, no gap, while the project was being built and tested on the
  same computer.
- The program itself, started hidden in the tray with an empty chain, served the webcam with 0 % CPU and 22 MB of
  working set.
- The host connected about 0.24 s after its start. It searches five times a second.
- With the host killed in mid-stream, Windows Audio went on. The microphone came back without processing
  after about a second, and a new host took over the same stream.
- Mute: not one sample other than silence in 3 s each while muted, after the host had left and after it was back.
  Then the tone returned without a gap.
- An effect of the old kind (Equalizer APO) was kept and restored next to ours on the idle device.
- After disabling, the effect settings of both devices were identical to the registry export made before the first test.
  The webcam had had no key for effects at all; it was gone again.
- Both devices were enabled and disabled with one call each. With our effect deleted from the settings of the webcam, as a
  driver would do it, the open connection went on working; enabling again put the effect back and the tone returned
  without a gap.
- `SetEvent` inside `audiodg.exe` took 0.8 to 0.9 us on average. The longest call seen was 104 us.

**Additional local checks, Windows 10 x64**:

- **Virtual cable, eight third-party plugins, one bypassed** (48 kHz, 384 frames, 16 logical processors).
  Over 121 seconds with the window open, the process used 1.92% of total CPU and 394–395 MiB of
  working set. Over 302 seconds after closing to the tray it used 1.86% and 395–396 MiB. GPU engine
  time summed across this process averaged 0.70% with the window open and 0.00% in the tray.
  Private committed memory increased from 450.8 to 453.1 MiB across both intervals. There were no
  process writes during the measurement. The installed build used for this run predates the change
  that stops the cable meters while the APO tab is selected.
- **Repeated allocations, isolated Release build.** After 200 cycles constructing and destroying
  the hidden window, switching tabs and adding and removing a device group, the process still
  held 208 handles. Loading and unloading eight test effects 100 times, processing 1,000 seconds
  of synthetic audio, also ended at 208 handles with zero invalid blocks. One bypassed third-party
  effect held about 10,000 handles while loaded; the count after unloading was constant across
  ten repetitions. Bypass skips processing but keeps the plugin loaded. These short checks cannot
  rule out slower leaks or behaviour specific to other plugins.
- On an idle USB headset output, Windows loaded the endpoint effect without a reboot. The empty chain
  processed all 2,006 silent packets in 20 seconds (48 kHz, 480 frames, zero missed replies). After removal,
  all output effect property names, types and values matched the original export. This checks transport only.
- Two three-minute runs with a real stereo USB microphone and a private bridge loaded eight plugins (one
  bypassed). Each run saw two missed replies and one WASAPI discontinuity. Neither produced a nonzero
  packet during the final 1.5 s mute check. The estimated plugin plus bridge latency was 110.3 ms.
- On a separate USB headset microphone, Windows loaded the endpoint effect and the same chain ran for
  three minutes. The client received 18,000 packets with no WASAPI discontinuities. The bridge counted six
  missed replies. The benchmark process averaged 30.7% of one logical core. Private committed memory went
  from 360.9 to 367.4 MiB. This short run cannot establish long-term memory use. Loading the eight plugins
  took 27.2 s. The device's original effect properties were verified after removal.
- A read-only import check loaded 20 instances including bypassed and linked copies. All 18 VST2 program
  chunks matched on readback. The other two used named controls. Listening equivalence remains unverified.

## Not tested yet

- Cable-free: a real voice in Discord, computers other than the development one,
  Bluetooth and microphone arrays with more than two channels
- Audible sound through the whole path, headphones on their own clock, the measured total latency and
  hours of continuous operation
- Editor and preset compatibility across other commercial plugins
- Moving the window between monitors with different scaling
- Windows 11, and the CI workflow on GitHub

## Local device checks

With `VSTC_BUILD_BENCH=ON`, `vstc_route_bench local <endpoint> <seconds> <profile.vcprofile>` feeds a
private bridge from shared capture. It counts packets, nonzero output, misses and discontinuities, then checks
mute. It never writes samples to disk or sends audio to a playback device. This checks the host and plugins;
it cannot establish that Windows loaded the DLL. For that, use `capture <endpoint> <seconds> [profile]` or
`render <endpoint> <seconds>` on a separately enabled, idle device with no other host. Render sends silence.
Compare device properties before enabling and after removal. `preview <config.txt> <plugins.xml>` checks
import counts without changing profiles or devices. `verify-import` also loads plugins and compares returned
program chunks. Use only trusted plugins and files. Both commands accept an optional app executable followed
by extra VST2 files to scan for this run. Use absolute paths. `check-input <endpoint>` and
`check-output <endpoint>` succeed only for non-default devices with no active sessions. Check both ends of a headset.

## Known limitations

- Cable and ASIO plugins share the interface process. A crash there stops both streams.
  Cable-free plugins run in the separate APO engine. Safe start applies to interruptions while
  loading a plugin or opening its editor during the current Windows sign-in.
  One that hangs forever cannot be stopped; exit the program.
- In cable mode, input and output must be set to the same sample rate in Windows. The headphones may differ.
- Cable-free devices need a computer where Windows accepts unsigned audio components. RAW mode and
  unsupported formats bypass processing and microphone mute.
- ASIO requires one x64 driver for both the instrument input and headphone output. The automated tests
  simulate the driver; check latency and channel routing on the actual interface using [ASIO.md](ASIO.md).
- WASAPI uses shared mode. The host supports 64-bit effects only; instruments are unsupported.
- Effects see mono or stereo. Side-chain inputs receive silence.
- Changing the chain interrupts the sound for a few milliseconds, or for as long as a plugin needs.
- The state of a plugin is saved during pauses in speech. If the program is killed while you speak, the
  last seconds of adjustments can be missing.
- VST2 support relies on FST, an independent description of the interface. Rare functions of some
  plugins may be missing.
