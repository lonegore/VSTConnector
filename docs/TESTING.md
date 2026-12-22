# Tests, measurements and limitations

## Automatic tests

`.\build.ps1 -Preset release -Test` runs eight groups. They use synthetic signals, temporary folders,
their own VST2 and VST3 test effects and devices that do not exist. No audio device is opened, the
real startup folder is not touched. A single group: `ctest --preset release -R Signal`.

| Group | Covers |
|---|---|
| PluginFormats | Both formats: scan, create, process, editor, state, second instance, release |
| Signal | Transparency, bypass with a sine, listening does not alter the main output, clock drift, mute, editing under load, a hanging plugin, NaN, every buffer size on 10 ms packets |
| Scanner | Duplicates, crash, timeout, results while a plugin hangs, 32-bit files, cancelling, unchanged files, no leftover processes |
| Import | Light Host order and key rules, damaged and hostile files, matching, states of both formats |
| State | Profiles, backup, newer versions, failed writes, settings, interrupted runs, texts |
| App | Chain, latency, profiles and taking over plugins, missing plugins, waiting for devices, 20 start and exit cycles, release metadata and ZIP verification |
| Ui | Both languages, all dialogs, small window, 125 to 200 % scaling, keyboard, tray menu, drop-down lists, level display, moving rows and panels, clearing the selection |
| Process | The real program: eight startup combinations, second start, closing to the tray, end of session, killed process, replacement and restart of a disposable executable |

Set `VSTC_SNAPSHOTS` to a folder to keep the pictures the Ui group renders.

For an optional live GitHub check, set `VSTC_TEST_RELEASE` (version without `v`),
`VSTC_TEST_DIGEST` (lowercase SHA-256 hex) and `VSTC_TEST_BYTES` (ZIP size) before running
the App group. This verifies the public download in memory. CI runs offline by default.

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

## Not tested yet

- Audible sound through the whole path, headphones on their own clock, the measured total latency and
  hours of continuous operation
- Commercial plugins beyond the scan: processing, editors and an import of real settings
- Moving the window between monitors with different scaling
- Windows 11, and the CI workflow on GitHub

## Known limitations

- Plugins run inside the program. One that crashes ends it; the next start then offers to leave it out.
  One that hangs forever cannot be stopped; exit the program.
- Input and output must be set to the same sample rate in Windows. The headphones may differ.
- WASAPI shared mode only. No ASIO, no exclusive mode, no 32-bit plugins, no instruments.
- Effects see mono or stereo. Side-chain inputs receive silence.
- Changing the chain interrupts the sound for a few milliseconds, or for as long as a plugin needs.
- The state of a plugin is saved during pauses in speech. If the program is killed while you speak, the
  last seconds of adjustments can be missing.
- VST2 support relies on FST, an independent description of the interface. Rare functions of some
  plugins may be missing.
