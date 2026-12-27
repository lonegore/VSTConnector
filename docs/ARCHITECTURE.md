# Structure and threads

```text
Microphone ─ WasapiStream ─ AudioEngine ─ SignalPath ─ EffectChain ─┬─ OutputFeed ─ WasapiStream ─ Cable
              (its clock                                            │   (ClockBridge, mute)
               drives everything)                                   └─ OutputFeed ─ WasapiStream ─ Headphones
                                                                        (ClockBridge, mute, level)

Without a cable, one path per enabled device:

Microphone ─ Windows Audio: CaptureApo ═ shared memory, event ═ CaptureHost ─ SignalPath ─ EffectChain
every program ◄──────────── (one packet later) ◄══════════════════════════════════════════════════┘

Windows mix ─ Windows Audio: CaptureApo ═ shared memory, event ═ CaptureHost ─ SignalPath ─ EffectChain
speakers ◄───────────────── (one packet later) ◄══════════════════════════════════════════════════┘

Guitar ─ ASIO input ─ AsioStream ─ SignalPath ─ EffectChain ─┬─ ASIO headphone pair
                                                            └─ MicrophoneMix ─ ClockBridge ─ selected capture host
```

On APO microphones `VoiceSpeed` runs after `EffectChain`, before guitar mixing, monitoring and mute.
The Voice speed tab can also open its own WASAPI input and output with an `AudioEngine` and an empty
chain. It consumes the signal Windows supplies, including any installed APO. It never starts the first
tab's profile or sends to an output already running on that tab. On stop, silence replaces new input
until the queued words finish. Both channels share a fractional read position. The message thread
allocates the ring on the first non-unity speed request for a prepared stream. A disabled route
releases it when the stream is prepared again or stopped. The control channel applies changes once
and replays the source settings when the background process reloads the device list.
The detector requires three consecutive 5 ms intervals, with 20 ms of pre-roll and 70 ms of hangover. A 30 ms look-ahead
keeps the read position behind the detector. Only confirmed gaps can be shortened. Faster speech
buffers up to `10 * (1 - 1 / speed)` seconds before playback. At the live edge or slowdown limit,
playback approaches the input rate. Only the settings persist; the queue stays in the audio process.

Visible microphone meters reuse APO packet activity. When the selected microphone is idle, the UI
opens a temporary shared capture client and discards its packets. It reads the peak through the
existing status channel. The temporary client closes on mute, hide, source change or setup.

`AsioRoute` keeps its own chain and device choices in `asio.json`. Visiting the tab enumerates
drivers. Selecting a driver or refreshing the saved selection probes its channels and closes it.
Start opens one ASIO device for both directions. The callback duplicates one input to stereo and
returns the processed block to the selected outputs. The optional microphone mix crosses clocks.
Each capture host advertises a fresh local mapping name over the existing status channel.
The interface writes only processed guitar frames, with a 10 ms gain ramp on this copy alone.
For a mono microphone the host averages the two guitar channels. The host reads recent frames without waiting,
adapts the sample rate with ClockBridge and adds the result after the voice effects, before microphone mute.
The ASIO output remains independent. A stopped APO chain passes the dry microphone without guitar.
Old playback IDs are ignored and a disconnected input never falls back to another microphone.
A changed buffer size or missing callback stops the stream. ASIO never starts automatically.
The estimated headphone latency sums driver input and output delays and active plugin latency.
An unavailable driver delay leaves the estimate blank. Meter readings show sample peaks over
each display interval; a separate marker holds peaks for 400 ms.

| Directory | Contents |
|---|---|
| `src/audio` | Devices, clock correction, the signal path. Knows nothing about profiles or windows |
| `src/apo` | Capture and playback: the DLL inside Windows Audio (`CaptureApo`, `CaptureSession`, `CaptureBridge`) and the program's end (`CaptureHost`) |
| `src/plugins` | Loading, the live chain (`EffectRack`), catalogue, scanner and its child process |
| `src/state` | Settings, profiles, atomic files, detection of interrupted runs, Light Host and Equalizer APO imports |
| `src/app` | `AppController`: the one model behind window and tray. `DirectRoutes`: the cable-free chains. `CaptureSetup`: enabling and removing the DLL for a device. Texts, log, startup entry |
| `src/ui` | Window, panels, dialogs, tray icon. Panels read the model and call its commands |
| `src/resources` | Application and tray icons, Windows resource script |
| `tests` | Automated tests and their test plugins |
| `tests/bench` | Performance measurement tools, excluded from the release package |

## Threads

| Thread | Does | Must not |
|---|---|---|
| Message thread | Interface, loading modules, creating instances, states, files, starting and stopping devices | – |
| VST3 startup worker | Calls `GetPluginFactory` once for a newly opened single-library VST3 | access a chain, edit plugin state, create editors or touch JUCE's DLL cache |
| Capture | Collects a block, runs the chain, writes to the bridges | allocate, lock, wait, touch files or the interface |
| APO host, one per enabled device | Connects to Windows Audio, waits for a packet, runs the chain and replies | allocate or wait inside packet processing |
| Playback, headphones | Read their bridge, apply mute and level | the same |
| Scanner | Finds files and runs `--scan-one` for each candidate, up to six at a time | load plugins itself |

**Loading a chain.** Some VST3 factories take seconds on first use. `Vst3Factory.cpp` shares the pinned
JUCE module's private DLL cache. The message thread acquires the module and retains it across the worker
call until JUCE creates the instance. The loaders in each process share this worker and recheck the current chain on
completion, so switching profiles or removing a device cannot load a stale position. Module initialization,
instance creation, state restoration and VST2 loading still run on the message thread and may briefly stall it.
If the stream is already prepared, `EffectRack` reactivates each enabled VST3 after restoring its saved
state so it can configure processing before the first block. Otherwise stream startup handles activation.
If a direct device takes precedence at startup, viewing the cable tab leaves its chain unloaded.
Opening an editor loads just that position; starting the cable loads the rest.
An explicitly unloaded position stays bypassed and is skipped by both loading queues. Unload closes
the editor and captures the state before releasing the instance. Load restores it in bypass.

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

**Failures.** `session.json` records the plugin and Windows logon ID while loading a plugin or opening
its editor. Completing the operation removes the marker. Only a pending operation for a named plugin
from the current logon and boot offers safe start. An ordinary shutdown can interrupt the process
without blocking the next sign-in. Settings and profile files are
replaced atomically and keep one backup. A file that another program holds is tried again within a tenth of a
second, then every two seconds; the user is told once and the notice goes away when the file is written.

## Cable-free capture and playback

Windows lets a DLL, an [audio processing object](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/implementing-audio-processing-objects)
(APO), change the signal on the way to a recording application or a playback device. Plugins never run there: a crash in
`audiodg.exe` cuts off all sound of the computer. The DLL only hands each packet to the program and returns
its answer one packet later. The project uses the Windows SDK, its own host and its own file format. It has no
build or runtime dependency on Equalizer APO.

**Processes.** The interface owns cable processing and the list of cable-free chains. With any APO device
enabled, the same executable runs a second instance (`--apo-engine`) in the user's session. It has no tray
icon. It keeps processing across interface exits and starts at sign-in via `VST Connector APO.lnk`.
Disabling the last device stops it and removes this shortcut. The engine and the interface both check
`apo-session.json` using the same rules as `session.json` before starting background processing.

**Control.** `BackgroundAudio` exchanges commands and status through a session-local mapping. The engine
owns the live `EffectRack`, its plugin editors and the `CaptureHost` for each enabled `DirectRoute`.
Audio travels directly between the engine and the APO. Reopening the interface leaves the active instances
in place. Both processes serialize writes to `apo-drafts.json` with a mutex and keep an atomic backup.
The engine merges edited plugin state by effect ID into the latest chains, preserving structural edits
from the interface. Enabled devices take turns loading one plugin each, prioritizing active effects
over bypassed or stopped ones. Microphone mute applies throughout. ASIO guitar joins the mix after
the microphone chain finishes loading. The safe start after a crash covers these chains too. A chain copied from a
profile gets IDs of its own, so leaving out the suspect concerns that chain only. Mute needs no plugin: it also works while none may be loaded.
The master stop is session-wide. Each device also saves its own power switch in the draft, independently
of linked chains. Either switch can make the host pass dry audio while it keeps handling microphone mute.

**Progressive startup.** Each APO stream starts dry. The message thread reserves slots in `EffectChain`
when preparing the stream and publishes each new tail slot with a release store after restoring its state.
The host reads the count once per packet. It processes the ready prefix once, keeps its output while
the new effect fills its reported latency, then crossfades to that effect over 5 ms. No callback allocates
transition buffers or waits for the loader. Reordering or replacing live processors still requires `ScopedEdit`.

**Monitoring.** Listen opens the selected microphone in shared mode in the interface process.
`MonitorInput` forwards the signal Windows delivers after the APO to the existing headphone
`OutputFeed`. It runs no second plugin chain. Closing the interface stops listening while the
background engine continues processing.

**Connection.** `LockForProcess` creates the session, because Windows also initialises instances that it never
uses. It consists of a block of shared memory and an event in the `Global\` namespace; `audiodg.exe` runs as
LocalService in session 0. Only LocalService and the user who enabled the device can open them. The program checks
that LocalService owns the block before it uses it. A mutex admits one host. The host looks for a session every
200 ms for unused slots. Two names per device let a new stream start before the old one is released.
Both receive the microphone mute state. The standby stream gets silence until the old stream ends or
stops sending requests for 100 ms. A third overlapping capture is silent if no slot is available.
The header holds the protocol version, size, endpoint ID and format; both sides keep their own copy of what they
rely on. `APOProcess` writes a packet, sets the event and never waits.

**Delay.** Windows guarantees that a packet is not longer than the negotiated maximum, but not that its length
stays the same, while the latency of an APO must be constant. `CaptureBridge` therefore keeps a delay line of
exactly one maximum packet: 10 ms on the devices tested. This is the shortest constant delay that always works,
because an answer arrives one call later and the next packet can have the maximum length. Plugins add their own latency.

| Situation | Output |
|---|---|
| Raw mode, an unsupported format or a device that is not enabled | The input, unchanged and without delay |
| Assigned and supported, but no session can be created | Capture stays silent; playback passes through |
| Answers in time | The processed signal, one maximum packet later |
| A late or non-finite answer | Silence in place of that packet |
| A new stream | Silence until the program answers, for at most a second |
| Host connected, first chain still loading | Capture and playback pass through unless muted, then crossfade into processing over 5 ms |
| The interface exits | The engine continues processing, including mute |
| The engine stops | The unprocessed signal fades in at once unless muted |
| Microphone muted by the user | Silence, also after the engine has stopped, until it returns or a new stream begins |
| The engine crashes or hangs | Silence for a second, then the unprocessed signal unless muted |
| The engine comes back | Its first answer fades the unprocessed signal out again |

Supported are mono and stereo, 8 to 192 kHz, up to 1024 frames per packet.

**Memory.** `APOProcess` must not touch paged memory. `LockForProcess` locks the instance, the shared block and
the whole image of the DLL with `VirtualLock`, `UnlockForProcess` releases them. Windows does not count locks, so an
instance has its pages to itself and all instances share one counted lock for the image. If Windows refuses, so
does `LockForProcess`. The DLL never raises the limits of a process that is not ours.

**Enabling** (`CaptureSetup`). The program starts itself with `--capture-setup` and administrator rights for this
one step, after the user has agreed. It

1. writes the DLL, an embedded resource, to `%ProgramFiles%\VST Connector` and registers it;
2. notes in `HKLM\SOFTWARE\VST Connector Capture` who enabled the device and what will be added;
3. sets `DisableProtectedAudioDG` to 1 for Windows Audio, noting the previous value or its absence in the same key;
4. adds the DLL as the endpoint effect of the device, but only to an empty place;
5. disables and enables the device, because Windows reads its effects only when it appears.

If the driver cannot restart, the notice for a single endpoint offers **Restart device**. It keeps the original
capture or render ID even when both ends of a virtual cable share a name. A separate, non-elevated helper uses
the undocumented Windows `IPolicyConfig::SetEndpointVisibility` operation to disable and re-enable that endpoint.
It skips inactive endpoints, retries re-enabling if the driver is busy and checks the active state before reporting
success. Unsupported systems retain the manual fallback. The helper does not change APO registrations.

**Move APO** requires an up-to-date installation with device power off. The UI saves the destination
alongside the original device before elevation so that reopening after an interrupted move can follow
the committed assignment. The helper rechecks both endpoints, installs on a free endpoint of the same
direction and removes the old assignment in one Windows registry transaction. Both changes roll back
on failure. A restart is attempted on each device only after commit.

An effect of the old kind in place 1 would be ignored as soon as a new place is in use. It is therefore entered as the
stream effect too, where it goes on working. Removal deletes exactly the values that were added and still
unchanged, a key that did not exist before, the registration and the DLL. When the last effect is removed, the previous
value of `DisableProtectedAudioDG` is restored as well, unless another program has changed it meanwhile. Windows Audio
may keep the file open; then it is deleted at the next restart.

Windows Audio also keeps a class that it has loaded, whatever file is registered later. So six bytes of the class ID come
from the contents of the DLL. Reproducible linking avoids a new class on every relink. VST Connector 0.4.0
recognizes compatible 0.3.0 through 0.3.3 installations by full SHA-256. A changed binary can still get a new
class. During upgrades, a locked old DLL keeps its COM and APO registrations until a later setup can remove it.

The UI checks shared-mode initialization after launch, successful setup and stream loss. The probe runs
off the UI thread, releases the client without `Start` and never accesses samples. The same check is available
in **Audio details**. Only repeated `0x887C003A` errors offer service recovery. After confirmation and UAC,
the helper verifies that the APO is still installed and the error persists before restarting `Audiosrv`.
The UI then checks the devices again. Other failures never trigger a service restart.

**Recovery.** The notes say what the user wants, place 7 says what Windows does. If only the notes are left, Windows or a
driver has reset the device: the program reports it once and offers to enable all such devices again with one
request for rights. If only our effect is left, it can still be removed. Notes go last, so a refused removal can be
repeated. A device that is enabled for this user but has no saved chain gets an empty one, so that it never works
unseen. **Settings → Uninstall APO from all devices** also covers absent devices and other users. One device that fails does
not stop the others.

The second instance may wait for the user's answer without limit. The waiting thread therefore owns copies only and is
detached: the program can end meanwhile, and the second instance finishes its work alone.

The page identifies conflicting effects by registered name, DLL or class ID. An explicit `replace-equalizer`
request can detach the legacy Equalizer APO Pre-Mix/Post-Mix pair on one endpoint only. Both classes must
point to the same EqualizerAPO.dll. The elevated process rechecks the slots, saves the original IDs before
removing either and restores them on rollback or uninstall if Equalizer APO is still installed and
no other effects have taken their place.
Ordinary installation and repair never replace conflicting effects. Disabled enhancements block installation.

**Signature.** By default Windows Audio is a protected process and loads only APOs with a Microsoft signature.
Ours has none. Enabling the effect therefore sets `DisableProtectedAudioDG` to 1 for the whole system, as Equalizer
APO does, and restores the previous value when the last effect is removed. This affects protected DRM playback but
does not change driver signature checks, Secure Boot, HVCI or other protections. A restart of Windows may be needed
for the change to take effect.

**Outputs.** The same DLL serves render endpoints. Each endpoint has a separate worker, clock and rack.
A shared group copies plugin settings and order to the other racks, with independent effect IDs. Muting
microphones leaves playback alone. `AppController` checks for cable conflicts before starting or switching.
The load indicator smooths processing time as a percentage of the last packet duration. Latency excludes
hardware, driver buffers and plugins that do not report their delay.

**Import.** `EqualizerImport` reads device GUIDs and VST2 entries without executing configuration commands.
Only unambiguous scanned modules can load. Missing plugins stay suspended. Single-program chunks use an
FXP envelope. Named parameters are matched after loading; a mismatch bypasses the plugin. Import writes
drafts only and refuses an already enabled endpoint. Import leaves all device effects alone.
Registration cleanup requires a complete scan of both endpoint trees.

An optional cable installer would require redistribution permission, explicit consent and rollback.
A custom virtual device would be a separate signed driver project; Microsoft's
[SysVAD sample](https://github.com/microsoft/Windows-driver-samples/tree/main/audio/sysvad)
is a starting point for evaluating that option.

## Decisions

- **Own WASAPI layer** instead of the JUCE one: that one does not correct drift, keeps the whole
  Windows buffer filled, reopens devices by itself and can replace a missing side silently.
- **JUCE** for plugin formats, editors and the interface. **FST** headers for VST2, because the
  original SDK can no longer be licensed.
- **Plugins share a process per mode.** A crashing plugin can stop all chains in that process;
  the other mode can continue.
- **Tray icon written for Win32.** Every JUCE window keeps a thread that wakes up with each monitor
  frame. Hiding to the tray removes the native window from the desktop and keeps the view in memory.
