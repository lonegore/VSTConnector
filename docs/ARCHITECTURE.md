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

Application output ─ SAR playback ─ CableEngine (background process) ─ SAR recording ─ Application input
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

Open **Virtual cable** inside **Via cable** or from the tray. **← Back to effects** returns to the routing controls.
Drag the headings to rearrange the cable list, settings and engine panels.
`virtualCableArrangement` is independent of the other pages. Each page reports its own status;
the tray summarizes the running routes. A cable row has a drag handle, an arrow that expands
its format controls, a power button and a level meter. The format controls are part of the row.
Dragging the grip lifts the whole row, including the expanded editor, with the same shadow and
motion as on the Cable-free tab. The order is saved on drop. Escape cancels the move.
Turning off a cable closes its control
handle and removes both active Windows endpoints. Windows can retain inactive device records.
Turning it back on reuses the saved UUID and format. The tab saves names, UUIDs, enabled states,
format bounds and an optional Windows Listen preference in `cables.json`,
separate from effect profiles. The list grows with the window and scrolls when full.
The file reader limits the list to 64 to bound device creation on startup.
This is a safety limit, not a tested simultaneous streaming capacity.
`CableStore` validates the list before replacing it and keeps a
backup. Loading the backup requires confirmation before any device opens. Each UUID produces
distinct playback and recording IDs, independent of the label (up to 63 UTF-16 units) and list
order. Windows caches the original display name for each ID. Changing a name in the UI therefore
requires **Recreate**: only that pair disconnects and receives a new UUID. An app explicitly
bound to an old endpoint may need to reconnect. Restoring Windows defaults does not migrate
those individual preferences. Cancelling or keeping the same name
leaves the UUID intact. Ordinary restarts reuse the saved IDs. If a configuration reload requests
a changed pair with the same UUID, the manager allows eight seconds for both old ends to leave
the active list before reusing the IDs. This protects against overlapping connections but cannot
force Windows to refresh its cached name.

After both ends are stable, the manager checks the label on each device by SAR identity.
It can replace generic English and Russian speaker/line labels with the saved name. It leaves
other names alone. At initial setup it also replaces the stock `mmres.dll,-3010` speaker
icon on matching `VstcOut` endpoints with the line connector (`-3012`). Other icon paths
and recording icons are left alone. New cables request **Listen to this device** by default. Existing files
without a `listen` field retain their Windows setting until the user changes it. The checkbox
shows the Windows value when available. If Windows differs from the saved preference, clicking
the checkbox to reapply it sends just that UUID to the engine without rotating the file backup.
The pair stays connected. The creation dialog saves the device format, Listen destination
and enabled state with the new name. Disabled pairs open no endpoints and show −∞ dB.
The Listen checkbox in cable settings controls the selected pair. Leave the destination unchanged, select
the system default or select an active non-SAR render endpoint. The agent checks the
destination before enabling Listen and verifies the write. These endpoint property writes can require
administrator access. Check the recording device's Listen tab if Windows refuses a write.

`AppOutputs` lists Windows audio sessions by executable. Selecting an app immediately routes
it to that row's cable. The three buttons open the Windows mixer, refresh all app lists and
reset the displayed app. **×** and **Default** both clear that app's preference and saved
binding. The next assigned app appears if one remains. Reset before deleting a cable to
clear the Windows preference too. Apps that open a device explicitly can ignore this choice.

`cables.json` stores the executable path and cable UUID in `outputs`. The background engine
checks sessions every four seconds while saved cables are ready. It restores a default output
or a stale endpoint of the same cable, including the previous UUID after a rename. A different
explicit output is left alone. To stop restoration, use **×** in VST Connector; Windows alone
cannot distinguish a manual reset to Default from a lost preference.
Restoration rechecks the saved binding under the same lock as reset and deletion. Windows
writes verify the running process, its start time, the unique SAR endpoint and the previous
multimedia and console policies. Tools also supports recording preferences. Playback and
recording bindings are independent. An offline executable can be registered for its next
audio session. Communications preferences are left alone.
The engine logs restoration attempts and notifies the UI to refresh after an open list closes.
Hover over the application selector for instructions and active sessions. A framed notice
fades in over the bottom of the list without shifting the rows. It fades out after three
seconds for cable creation, five seconds for a successful assignment or eight seconds for
an assignment error. **×** dismisses it early. Each timeout applies only to its own notice.

With `VstConnectorCables` installed, Windows starts the service after Audio Endpoint Builder.
It runs as LocalService in session 0 from a protected copy in Program Files. Only this process
opens SAR controls. It reads a validated manifest of enabled pairs and timing options from
`HKLM\SOFTWARE\VstConnectorCables\Data`. Application paths, effects and profiles stay in
the owner's account. Closing the interface or stopping VST leaves the devices in place.
The top tray exit command also signals a manual-reset event scoped to the service PID,
accessible to LocalService and the owner. The service releases all pairs without
changing the manifest. The next host launch clears the event; a new service process
also starts with the saved configuration. Without the service, `--apo-engine` owns
the handles. The middle command keeps it running with only cables until a new
interface attaches, and the top command closes it.

The owner's sign-in entry starts `--apo-engine`, which launches `--cable-agent` before loading
plugins. The agent publishes the manifest, verifies default devices and manages Listen and labels.
The service sends silence until the active console user's checks pass. The permission expires
after 1.5 s without a heartbeat. The service and user exchange audio through a per-pair
mapping and event scoped to the service PID, cable ID and format. The user verifies LocalService
ownership of both objects. If the effects host disappears, the cable passes dry audio by default;
the per-cable mute option requires a recent processing response.

An optional `--cable-profile` child runs a saved profile for one cable. The user host checks
the service link and starts this process only when there is no competing cable-free route.
The child checks the owner host, session, profile and scanned plugin catalog. The service
never loads plugin binaries. One bounded audio block can be outstanding. A late reply
cannot replace a newer block. The fallback is delayed dry audio or silence, according to
the cable setting. The host checks isolated processes independently of UI status delivery.
Launch failures, unexpected exits and heartbeat timeouts allow three retries with 2, 5 and
30 second delays, gated on the previous process having exited and processing being enabled.
The first healthy heartbeat of a retry counts once. After 60 seconds of healthy operation
the budget resets. Profile, catalog, channel and state errors require manual correction.

Windows retries a failed service after 2, 5 and 30 seconds. The agent watches the effects host
with the same retry delays and leaves normal exit alone. The retry budget resets after ten minutes
of stable operation. The host still checks its interrupted-plugin marker on every unattended start.
Cable diagnostics shows the service PID and uptime under **All cables → Windows service**.
Hovering over the row shows the time from service start to the first audio clock tick and
the number of service restarts observed by this host.

A manager thread opens one control handle per pair on SAR 0.14.0.433. Expand the
cable to edit two rows:

- **Windows** sets one rate (15 presets from 8,000 to 192,000 Hz), PCM depth
  (8, 16, 24 or 32 bits) and channel count (1, 2, 6 or 8) for both devices. The
  default is 48 kHz, 16-bit stereo. Windows or apps may reject particular formats.
  Changing an enabled device requires confirmation and restarts just that pair.
  Windows endpoint IDs can change, so app preferences and APO registrations may
  need to be set up again. Existing `range` entries keep their previous selection
  (rate closest to 48 kHz, upper depth and channel count). New selections set
  both bounds to the same format.
  Experimental 6/8-channel transfer routes each output by index or silences it.
  Speaker positions depend on the Windows channel mask. A separate profile requires
  matching plugin buses. Optional stereo downmix sends L/R to outputs 1 and 2, omits LFE,
  silences the other outputs and supports stereo effects. Format conversion requires mono or stereo.
- **Processing** is off by default. To hear 8 kHz, 8-bit audio while keeping
  Windows at 48 kHz, 16-bit stereo, enable this row, choose 8000 / 8 / 2 and
  click **Apply**. Uncheck and apply to bypass. The optional `processing` array
  stores rate, depth and channels, each capped at the device setting. A rate
  reduction filters and resamples the signal, quantises it to the selected PCM
  depth and resamples back to the device rate. At 48 → 8 → 48 kHz the two
  filters add about 4 ms. Mono averages left and right. Live changes crossfade
  over 10 ms without reopening the pair.

The selected cable's mixer follows the effect chain and optional format processing.
The optional `mix` array stores gain (−60 to +12 dB), balance (−100 to 100),
channel mode (original, swap, mono average, left to both, right to both) and mute.
Channel mode and balance require stereo. Gain changes and channel
switches ramp over 5 ms without reopening either endpoint. Mute silences the output
while the input meter and effects continue running. With equal stream widths,
neutral mix and no effects or conversion, the direct path copies PCM bytes.

Cable settings take effect immediately. Slider drags are saved at most once per 100 ms
and once on release. Gain, balance and mute updates retain the latest connection,
Listen state and meter readings until the next engine report. The toolbar mute
button and Ctrl+M act on the selected cable.
The host and session agent share the writer's file lock. If a save is in progress, they
keep the current pairs and retry the read on the next pass. The service reads the complete
registry value in one call so a change in its length cannot interrupt a two-step read.
Channel mode, mute on missing VST processing and manual clock correction in Tools are staged until **Apply**.
The engine panel has its own **Apply**. The optional `engine` array stores scheduling
class (normal, MMCSS Audio or Pro Audio), wake interval (1–4 ms), timer request
(none, 1000, 500 or 250 µs) and workers (1, 2 or 4). Defaults are normal, 1 ms,
1000 µs and one worker. The 4 ms option plans batches of 4, 4 and 2 ms per
10 ms half ring to keep the 8.25 ms refill window. Extra workers process disjoint groups of cables and finish
before the next wake. Windows may decline a request. Manual `ppm` adjustment
(−500 to +500, default zero) changes the frame rate of both rings on one cable.
Optional clock tracking compares an output's WASAPI clock to QPC over a 20-second
window. Without a usable estimate the manual correction stays in effect.

A shared clock thread advances each ring in one-millisecond increments
(44 or 45 frames at 44.1 kHz, exactly 441 frames in ten ticks), with bounded
catch-up after a stall. The UI receives status, instance numbers, peaks and missed ticks.
The status bar queries `NtQueryTimerResolution` and converts the current system value from
100 ns units to microseconds. The readout makes no timer request. The wake interval,
system timer resolution and end-to-end latency are distinct. Missed clock ticks do not
measure lost audio packets. Click the timing readout for live values and an explanation
of each line. The selector switches between clock statistics for all cables and
one cable's stream widths, ring sizes in frames, direct insert buffering, held
output peaks, overloads and stream changes. A stream stop can be intentional.
The direct VST bridge counts unanswered requests at the next block and attempts
to submit while busy separately. One delay may trigger both counters. Neither
measures SAR driver overruns or underruns. Resetting one cable leaves the shared
clock and all other cables untouched. Resetting all also clears clock statistics.
`cables.log.txt` records sampled connection changes and transfer counters. The Tools
event view filters recent entries independently of the recording level. Tools also
provides a configuration ZIP, cable export and import, disabled copies, application
assignments, channel settings and service maintenance. The ZIP can include local paths
and plugin state. JSON imports receive new identifiers and start disabled.
Configuration ZIPs carry `settings.json`, optional cable and APO state, and
`profiles/<UUID>.vcprofile`. The reader rejects unexpected or duplicate names,
symlinks, invalid content and archives above the size limits. After confirmation
and engine shutdown, restore first writes a safety ZIP, then replaces each
matching file atomically. A failed write triggers a rollback attempt. Other
profiles, including those omitted by earlier backups, stay in place.

Batch changes use a single configuration save keyed by the checked cable IDs.
For six and eight channels an optional signed percentage matrix replaces the
one-source-per-output map before downmix and processing. The endpoint speaker
mask comes from the Windows device format when available. The input repeat
counter compares PCM frames one rounded 10 ms period apart, counting a run
only when it ends after at least one but fewer than two matching periods.
Silence and sustained periodic signals are excluded. Results are diagnostic
clues and cannot establish audible loss. The repeat history is allocated at the configured
sample rate and frame width. Isolated sender buffers are allocated outside the real-time loop
only for cables configured to use them. The agent checks default roles every 250 ms and
scans stable endpoints once per second, with earlier scans after notifications.

After confirmation, the latency probe opens the selected pair by exact Windows endpoint IDs
in shared mode. It checks the cable UUID, direction, sample rate and default roles.
Auto-reset WASAPI events wake the probe on both endpoints. It drains capture first,
primes render with 10 ms of silence and pads each marker to four 10 ms chunks.
An event wait that times out after 100 ms aborts the measurement. This avoids
adding the Windows sleep timer's scheduling granularity to packet delivery. Three
distinct 127-chip signals at about −36 dBFS are correlated with first-channel capture in
memory. A full-rate search refines each onset before looking up its packet. The median uses
monotonic times immediately before render release and on capture delivery. This includes
queueing, processing and packet scheduling. Missing or ambiguous matches, capture discontinuities
after transmission and spreads over 25 ms invalidate the result. No samples are saved.

The host samples Windows kernel and user times and process working sets about once per
second on the control thread. CPU uses one logical core as 100%. Each shared chain has an
audio worker; auxiliary threads and shared memory are accounted for at process level.
Isolated profiles are sampled using their process handles. The host publishes the readings
over the UI channel without changing the service mapping. Recommendations use these readings,
stream states and accumulated cable counters. They never change the configuration.

At full logging verbosity the host samples cable counters about once per minute in the
rotating journal. Diagnostic export includes the current summary, detailed measurements,
component builds and matching history by cable name. Changing names can split history.
Component management uses the existing setup paths. Driver removal invokes Windows Installer
with the supported package's fixed product code and requires disabled cables and no service.

If a render endpoint disappears after a format change, the direct route looks up
its saved SAR identity. A unique active replacement on the same mono/stereo cable
can run the existing chain through the insert if no conflicting route or active
APO owns it. The saved profile and Windows APO registration stay on the original ID.
Cables normally pass audio directly.
For an enabled, installed render route with effects, `CableEngine` matches the playback
endpoint by Windows ID. If `CaptureHost` has no Windows APO session, `CableInsert`
feeds the same rack on its existing worker. It collects a block of stereo frames and
allows one block for the reply. The default is two 5 ms blocks. Turning off device
or master processing releases the insert, so the cable can pass dry audio or enforce
mute without effects. A new insert generation discards stale audio on restart.
The optional total budget is 5, 10, 20 or 40 ms with at most 1024 frames per
block, rounded down to whole frames. This does not resize the driver's rings.
The SAR clock never waits for a plugin. Both the **SAR** readout and the latency summary
include those two blocks plus reported
plugin latency, excluding application and Windows queues. An attached Windows APO
session takes priority and uses one buffer period for the estimate;
the cable then passes the samples through without a second effect chain. A change
of stream generation or loss of transfer permission discards the queued cable audio.
Muting the microphone or voice route does not silence another application sending audio
straight into a virtual cable. Use **Mute** on that cable to silence its output.

**Connected** means playback and recording are both running, even if the samples are silent.
Windows can keep a shared driver stream open after an application stops. **Waiting** covers a
missing source, missing receiver or both. The row tooltip explains which end to connect.
The output meter shows the level below the cable name and its scale below the status.
The selected cable has separate L/R bars in its settings. Hiding the
window resets its meters and stops their animation. The background clock keeps running.

Windows may automatically select a new endpoint as default. Before creating a batch of pairs
the manager snapshots the six playback and recording roles. `CableDefaults` attempts to
restore a role only when it now points to a new, unambiguous SAR ID in this batch and the
previous Windows endpoint is still active. The manager rechecks the role immediately before
calling `IPolicyConfig::SetDefaultEndpoint`. Windows can link console and multimedia; conflicting
assignments are left alone. There is at most one attempt per new endpoint and role, within
500 ms of first detecting that endpoint and at most 12 s after requesting creation. This includes
recreation and launch with saved cables. A manual selection of the new cable in that interval
cannot be distinguished from an automatic change. The manager rescans after attempted writes.

`CableGate` waits for both ends
to remain active for 500 ms and checks all six default assignments. A default or SAR identity change
invalidates the previous check. Transfer stays silent if either end is a default or the scan
fails. A missing SAR property is normal on other devices; an unreadable property invalidates
the scan. The panel identifies a default input, output or both. The sound settings buttons
and sample rate menu open the classic Sound panel on Recording (`control.exe mmsys.cpl,,1`).
The Windows mixer shortcut still opens per-application volume and device preferences.
If any cable is a Windows default, the main window marks **Via cable** and its **Virtual cable** button with `!`.
When the interface is minimised to the tray, it requests a Windows notification on the first
such transition. The background engine alone has no visible tray icon.
If restoration fails, check the normal and communications defaults in Windows.
Notifications are asynchronous. Before starting a route, the interface checks SAR IDs against
its own active routes to reject feedback loops. It repeats this check when the device list or
an identity changes. If Windows reports an ID late, the interface first stops any monitor
in the loop, then rechecks the voice and main routes in turn. An unrelated route can keep running.
Connections made in other applications are outside this check. The [manual SAR tools](../tests/sar/README.md)
use dedicated IDs. `--test-folder` uses memory buffers and creates no SAR endpoints.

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
each display interval; a separate marker holds peaks for 400 ms. Peaks above full scale
trigger a two-second warning. Guitar mixing measures the sum before limiting, and cable
meters also receive per-channel overload flags before PCM packing. Clearing the warning
does not reset diagnostic counters.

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

**Built-in effects.** `BuiltinEffect` provides three `AudioPluginInstance` types. The catalogue
resolves them by format, ID and identifier without looking up a file. Profiles store a `VCF1`
header, effect kind and three signed bytes. An EQ with custom frequencies or active cuts uses
`VCF2` and appends five little-endian 16-bit frequencies (bass, mids, treble, low cut, high cut)
and a two-bit enable mask in one byte. Older `VCF1` records use the original band centres with
both cuts off. The detailed compressor uses `VCF2` with six signed 16-bit values: threshold,
ratio and makeup in hundredths, attack in tenths of a millisecond, release in whole milliseconds
and detector low cut in Hz (zero disables it). The detector filter leaves the sound path intact.
`VCF3` stores the current and last manual settings plus the selected preset UUID. A chain can
therefore reopen with the same sound after a library entry is changed or deleted.

`effect-presets.json` is shared by the main window and worker editors. `BuiltinPresets` rereads
it under an interprocess lock and checks the previous entry before replacing the file atomically.
The configuration archive includes this library. Each instance reads its own atomic settings once
per block. The compressor and sample limiter link the channels; the EQ maintains separate
filter histories per channel, slews frequencies and fades cuts in and out. None uses lookahead.
While the editor is open it reads peak
levels from that instance. The EQ passes complete 2048-sample frames through a bounded FIFO;
the editor calculates the spectrum on the message thread. If the editor falls behind, the
processor skips visualization data and continues processing audio.

For application chains, the UI flushes editor changes before requesting unload. Each worker
detaches the bypassed effect, captures its settings and closes the editor. Loading again keeps
the effect bypassed; enabling it loads and activates it in one step.

**Editing the running chain.** The message thread creates a `SignalPath::ScopedEdit`. The audio thread
fades out, acknowledges and does not touch the chain until the edit is over; both outputs are silent
meanwhile. The unprocessed microphone therefore never leaks through a half-built chain. If a plugin
does not return within two seconds, the edit is refused and nothing changes.

**Clocks.** Two devices at "48 kHz" differ slightly. `ClockBridge` keeps the fill level between them
constant by resampling with a tiny, slowly changing ratio. With equal clocks it is bit-transparent.

**Plugin state in Via cable.** Plugin listeners set an atomic flag. During playback, autosave reads
changed parameters after about 0.7 seconds of quiet input. It can also read them while muted or
stopped, when an editor closes, before switching profiles and on exit. The host can save changes
to plugin order and bypass independently.

**Switching profiles.** Plugins have to be created on the message thread, and some need seconds for it.
A plugin that the next profile uses too is therefore taken over and only receives its new state.
The others are destroyed one by one afterwards.

**Failures.** `session.json` records the plugin and Windows logon ID while loading a plugin or opening
its editor. Completing the operation removes the marker. Only a pending operation for a named plugin
from the current logon and boot offers safe start. An ordinary shutdown can interrupt the process
without blocking the next sign-in. Settings and profile files are
replaced atomically and keep one backup. A file that another program holds is tried again within a tenth of a
second, then every two seconds; the user is told once and the notice goes away when the file is written.

## Per-application playback

The interface owns `ApplicationAudio` for its lifetime, including time in the tray. `applications.json` accepts up to 16 unique EXE paths across all rows. Each row has a primary path and optional `others`, one output endpoint, optional profile ID, enable flag, chain bypass and routing mode. New rows start enabled in SFX mode on the Windows default output. Loading an existing rule preserves its settings. The row power button controls the enable flag. Safe start pauses workers. Each enabled EXE gets a separate `--app-audio` child once its mode's requirements are met. SFX waits for a profile selection; automatic and manual routes allow pass-through. A local mapping carries stop, heartbeat, state, peaks and dropouts. The child monitors the parent handle.

If the destination, the SAR output or the connection to the source app becomes unavailable, the automatic worker releases its route and retries after 2 seconds, then 5 seconds, then every 30 seconds. Each attempt rechecks the EXE, session and destination. A minute of connected operation resets the delay. Stop and safe start still take effect during the wait. Profile errors, conflicting explicit mixer assignments and worker crashes require manual intervention.

Automatic rules own a render-only SAR endpoint. The worker starts muted and enables playback only after observing the process on that endpoint. For a player that supports direct switching, the worker shares the endpoint ID and a heartbeat through a per-PID local mapping. The player verifies the SAR identity before switching. Discord, PTB and Canary use only the per-app communications role and WASAPI loopback of their dedicated SAR endpoint. A concurrent ordinary session on speakers is allowed. Windows cannot separate individual sounds mixed on that endpoint. Other apps use checked per-app console, multimedia and available communications roles. Explicit mixer assignments are preserved. Cleanup can reset a matching assignment only while the same process is alive. Manual rules retain the separate muted source requirement.

While a Discord session is active on its dedicated SAR endpoint, the worker requests `AudioCategory_Communications` for processed playback. This is separate from the `eCommunications` routing role. It lets capture clients that omit communications streams leave the call out of a screen share. Capturing the entire playback endpoint can still include the call. If opening or starting fails, the worker retries ordinary playback on the same device and reports the fallback. It returns to ordinary standby when the dedicated session goes idle to avoid keeping Windows communications ducking active.

Automatic workers can prepare before playback by locating a unique same-EXE process tree in the current Windows session. The child checks creation time, excludes its own ancestors and rechecks after activation and periodically while running. Detection is asynchronous: brief transitions and lost initial audio are possible. Outside the Discord exception, WASAPI captures the PID **and its descendants** via `ActivateAudioInterfaceAsync` at 48 kHz float stereo. `AudioEngine` uses the normal output clock bridge.

An output of `*` follows the Windows console playback role. A fixed endpoint ID stays pinned. Workers resolve the selected default before playback and recheck it every 250 ms, excluding SAR endpoints. A change between usable devices reopens playback while keeping the automatic source assignment. The SFX observer instead releases the old stream hosts and checks the new endpoint's existing SFX registration. It never routes the source or installs an effect on a default change.

Each processing instance has a `liveProfile::Host` with its own `EffectRack`. A row shares one control mapping for bypass commands, editor requests and up to 4 MiB of changed plug-in state. The restricted SFX host inherits a handle to it. The editor runs in the selected processor's process. State is compared with a snapshot taken just before opening. On close the host publishes changes to the other instances and the interface writes the profile. Rows referencing the same profile ID receive individual bypass and parameter changes through their own mappings. Structural changes reload all affected rows. A conflicting disk edit blocks autosave until the user saves a separate copy. Application audio buffers are never shared through this control mapping.

### Continuous per-application SFX

The optional `sfx` flag is mutually exclusive with `automatic`. A separate, confirmed setup operation adds the embedded `VstcStreamApo` class to the playback device's CompositeFX stream list. The elevated helper checks the original list before writing, refreshes the selected endpoint and restores playback roles. Saving a rule does not install an APO. The driver entries remain in order. Like APO installation, setup turns off Protected Audio DG if needed and shares its saved value with APO; the previous value returns when the last effect of either kind is removed.

Connecting a first effect requires a vacant stream slot without legacy effects. A registry transaction creates the list, adds missing processing modes (Default, Communications, Media) and records ownership for removal. Disconnect preserves third-party additions and removes the newly created key only when empty. A failed refresh or shared audio initialization triggers rollback.

The elevated helper silently tests playback and communications on a newly created list. It keeps the first connection with a verified channel. Only two conclusive unmatched results allow a fallback. Missing events, unsupported formats and failed setup stop selection and trigger cleanup. The helper moves only an entry it owns between CompositeFX property 13 (REG_MULTI_SZ) and FX property 5 (REG_SZ). The helper rechecks ownership, class, available slots, modes and effects switch inside the transaction. The original modes and ownership records stay in place. Both properties count as references during DLL cleanup.

**Check output** primes separate shared playback and communications streams without starting them. It correlates the calling thread's render buffer events with a read-only check of the effect's exchange header and request event. A matching Windows Audio initialization event alone cannot establish that the exchange is open. Missing events are inconclusive. The target application's live packet status and meters remain independent of this diagnostic.

The observer enables a dedicated ETW provider during the check. The SFX reports COM activation requests, initialization, routing, session creation, memory locking and the final lock result. `DLL.marker` tests event delivery from the observer itself. Factory and creation counts cover the entire check interval. Only matching activity IDs provide stream-specific evidence. `unbound` means the activity was missing; `unpaired` means the observer could not establish a render pair. Neither identifies a client. No events are written from `APOProcess`. The report omits activity IDs and audio samples.

If FX13 and FX5 both fail to expose a channel, the helper restores FX13 and can move a standalone registration to legacy pre-mix FX1. The setup transaction checks occupancy, temporarily removes only the stream modes it added, and restores them on return to FX13. FX2 (post-mix) is never installed. The render DLL accepts the original `APOInitSystemEffects` structure in addition to versions 2 and 3. `initBytes` records the size passed by Windows. The same per-stream activity and endpoint checks apply; missing activity cannot select a client. A successful registration or a working silent probe alone does not establish that a specific application is processed.

On shared non-RAW stereo render streams at 48 kHz, the stream APO publishes a per-activity exchange with `left` set. Unattached streams bypass the delay line. Each enabled SFX rule with a selected profile runs an administrator observer that correlates the activity with both render buffer methods in a real-time ETW session. This correlation is an observed Windows implementation detail. The observer checks EXE path, session, process birth, the LocalService owner and the exact endpoint. Up to eight streams per rule can each launch a separate `--sfx-profile` process with a restricted token and only the specified inherited handles. The host checks the saved profile and scanned catalogue before attaching. Audio never passes through ETW.

There is no timer limiting processing. Each matched stream uses one maximum APO packet of delay plus plug-in latency. On a missed deadline the APO immediately passes through the current input and clears the old delay on resumption. A stopped host or failed trace leaves the source audible. The interface and tray control the workers; stopping an application rule leaves the shared device registration intact.

## Cable-free capture and playback

Windows lets a DLL, an [audio processing object](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/implementing-audio-processing-objects)
(APO), change the signal on the way to a recording application or a playback device. Plugins never run there: a crash in
`audiodg.exe` cuts off all sound of the computer. The DLL only hands each packet to the program and returns
its answer one packet later. The project uses the Windows SDK, its own host and its own file format. It has no
build or runtime dependency on Equalizer APO.

**Processes.** The interface owns the Virtual cable page's effect chain and the list of cable-free chains.
Enabling an APO device or creating a SAR pair starts a second instance (`--apo-engine`) in the user's
session. It has no tray icon and keeps processing across interface exits. Enabling an APO device also
adds `VST Connector APO.lnk` for sign-in. Enabled service-backed cables keep this shortcut
even without an APO. The engine and the interface both check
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
unchanged, a key that did not exist before, the registration and the DLL. When the last APO or SFX effect is
removed, the previous value of `DisableProtectedAudioDG` is restored as well, unless another program has changed
it meanwhile. Windows Audio may keep the file open; then it is deleted at the next restart.

Windows Audio also keeps a class that it has loaded, whatever file is registered later. So six bytes of the class ID come
from the contents of the DLL. Reproducible linking avoids a new class on every relink. VST Connector 0.4.0
recognizes compatible 0.3.0 through 0.3.3 installations by full SHA-256. A changed binary can still get a new
class. During upgrades, a locked old DLL keeps its COM and APO registrations until a later setup can remove it.

The UI checks shared-mode initialization after launch, successful setup and stream loss. The probe runs
off the UI thread, releases the client without `Start` and never accesses samples. The same check is available
in **Audio details**. Only repeated `0x887C003A` errors offer service recovery. After confirmation and UAC,
the helper verifies that the APO is still installed and the error persists before restarting `Audiosrv`.
The UI then checks the devices again. Other failures never trigger a service restart.

**Recovery.** The notes record the requested state. Slot 7 or the CompositeFX endpoint list in slot 15 records the installed effect. If only the notes are left, Windows or a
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
Ordinary installation and repair never replace conflicting effects or turn on disabled enhancements.

**Fix APO** can join an existing CompositeFX endpoint list on a playback device with the default processing
mode. The elevated helper checks the layout again, saves the original list and inserts our class before
the driver effects in one registry transaction. Only `join-output-with-effects` can also enable enhancements.
The helper refreshes the output, restores default playback roles and checks for a Windows Audio session
for this APO while opening a shared stream. Failure triggers rollback if the list still matches. Removal
subtracts our class from the current list to preserve later driver changes. SFX and the endpoint APO share
the saved enhancements setting until the last one disconnects on that output.

**Signature.** By default Windows Audio is a protected process and loads only APOs with a Microsoft signature.
Ours has none. Installing APO or connecting SFX therefore sets `DisableProtectedAudioDG` to 1 for the whole system,
as Equalizer APO does, and restores the previous value when the last effect is removed. This affects protected DRM
playback but does not change driver signature checks, Secure Boot, HVCI or other protections. A restart of Windows
may be needed for the change to take effect.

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
