# Structure and threads

```text
Microphone ─ WasapiStream ─ AudioEngine ─ SignalPath ─ EffectChain ─┬─ OutputFeed ─ WasapiStream ─ Cable
              (its clock                                            │   (ClockBridge, mute)
               drives everything)                                   └─ OutputFeed ─ WasapiStream ─ Headphones
                                                                        (ClockBridge, mute, level)
```

| Directory | Contents |
|---|---|
| `src/audio` | Devices, clock correction, the signal path. Knows nothing about profiles or windows |
| `src/plugins` | Loading, the live chain (`EffectRack`), catalogue, scanner and its child process |
| `src/state` | Settings, profiles, atomic files, detection of interrupted runs, Light Host import |
| `src/app` | `AppController`: the one model behind window and tray. Texts, log, startup entry |
| `src/ui` | Window, panels, dialogs, tray icon. Panels read the model and call its commands |
| `src/resources` | Application and tray icons, Windows resource script |
| `tests` | Automated tests and their test plugins |
| `tests/bench` | Performance measurement tools, excluded from the release package |

## Threads

| Thread | Does | Must not |
|---|---|---|
| Message thread | Interface, loading plugins, states, files, starting and stopping devices | – |
| Capture | Collects a block, runs the chain, writes to the bridges | allocate, lock, wait, touch files or the interface |
| Playback, headphones | Read their bridge, apply mute and level | the same |
| Scanner | Finds files and runs `--scan-one` for each candidate, up to six at a time | load plugins itself |

**Editing the running chain.** The message thread creates a `SignalPath::ScopedEdit`. The audio thread
fades out, acknowledges and does not touch the chain until the edit is over; both outputs are silent
meanwhile. The unprocessed microphone therefore never leaks through a half-built chain. If a plugin
does not return within two seconds, the edit is refused and nothing changes.

**Clocks.** Two devices at "48 kHz" differ slightly. `ClockBridge` keeps the fill level between them
constant by resampling with a tiny, slowly changing ratio. With equal clocks it is bit-transparent.

**States.** Plugin listeners only set an atomic flag. The state is read during a pause in speech, when
muted or stopped, after closing an editor and before switching profiles or exiting.

**Switching profiles.** Plugins have to be created on the message thread, and some need seconds for it.
A plugin that the next profile uses too is therefore taken over and only receives its new state.
The others are destroyed one by one afterwards.

**Failures.** Loading a plugin or opening an editor is recorded in `session.json` first. If the process
dies, the next start loads no plugin until the user has chosen, and names the suspect. Files are
replaced atomically and keep one backup.

## Decisions

- **Own WASAPI layer** instead of the JUCE one: that one does not correct drift, keeps the whole
  Windows buffer filled, reopens devices by itself and can replace a missing side silently.
- **JUCE** for plugin formats, editors and the interface. **FST** headers for VST2, because the
  original SDK can no longer be licensed.
- **Plugins run in the host process.** Separate processes would add latency and complexity. The price
  is that a crashing plugin ends the program; hence the safe start.
- **Tray icon written for Win32.** Every JUCE window keeps a thread that wakes up with each monitor
  frame. In the tray the main window is therefore released completely.
