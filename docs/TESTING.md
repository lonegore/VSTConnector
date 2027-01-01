# Tests, measurements and limitations

## Automatic tests

`.\cmake\build.ps1 -Preset release -Test` runs eleven groups. They use synthetic signals, temporary folders,
their own VST2 and VST3 test effects and devices that do not exist. No audio device is opened, the
real startup folder is not touched. A single group: `ctest --preset release -R Signal`.

| Group | Covers |
|---|---|
| Asio | Simulated JUCE driver, mono input 2, two output pairs, 64/128/256 frames, real VST2/VST3 effects, mute, unload, busy device, latency estimates, disconnect, silence after failure and manual restart. Capture also verifies guitar plus voice with the separate APO engine at 44.1 and 48 kHz, paused and muted mix states, live guitar level changes without affecting voice or headphones, independent mute and no second monitor. |
| PluginFormats | VST2/VST3: scan, create, process, editor, state, second instance, release. VST3: saved latency before the first block in both startup orders and after a stream format change. Built-ins: empty catalogue, editor reopening in both languages, manual settings and saved presets across instances, state validation, signal levels, compressor ratio, whole-millisecond release and detector low cut, EQ spectrum, adjustable frequencies, both cuts, old EQ profiles and linked eight-channel limiting. |
| Signal | Transparency, bypass with a sine, listening does not alter the main output, clock drift, mute, editing under load, a hanging plugin, NaN, every buffer size on 10 ms packets |
| Sar | In-memory SAR: stereo PCM, connection order, silence, restarts, invalid registers, ring wrap, notifications, clock stalls, delayed clients, paced catch-up, queue limits, packet timing, streaming verification, shared-client patterns, late drops and injected crosstalk. Exercises the reconnect worker on one of seven pairs, transient activation, cancellation, failure and Windows events without a driver. See the [optional accelerated simulation and manual Windows tests](../tests/sar/README.md). |
| Scanner | Duplicates, crash, timeout, results while a plugin hangs, 32-bit files, cancelling, unchanged files, no leftover processes |
| Import | Light Host order and key rules, damaged and hostile files, matching, states of both formats |
| State | Profiles, backup, newer versions, failed writes, settings, interrupted runs, texts. Virtual cable IDs, order, UTF-16 names, recovery of `cables.json`, device properties, default changes, duplicate endpoints, the 500 ms safety check and asynchronous removal before ID reuse. |
| App | Chain, latency, profiles and taking over plugins, independent copies for devices, editor title button hover before and after restoring focus, per-application built-in meters with two instances of one profile, unloading and reloading bypassed effects in grouped apps, repeated saving of locked files, missing plugins, waiting for devices, 20 start and exit cycles, release metadata and ZIP verification |
| Capture | Capture and playback on isolated registry keys, simultaneous streams, overlapping microphone sessions, conflict names, confirmed Equalizer APO replacement and restoration, updates, refusals, safe start, mute, status and tray menu. Seven simulated cables in a separate process with no APO, exact stereo data and peak readings, transfer permission and silence, single-pair replacement, UI reconnect, restart, backup confirmation, feedback checks and coexistence with a running APO route. |
| Ui | Both languages, all dialogs, small window, 125 to 200 % scaling, keyboard, tray menu, drop-down lists, level display, moving rows and panels, clearing the selection, notice overlays preserving list sizes and scroll positions. Virtual cable: navigation from Via cable and back by button or Escape, independent panel layout, add, duplicate name, unchanged name, cancel, confirm recreation with a new saved ID, delete, eighth cable, Listen preference and simulated app output controls. |
| Process | The real program: eight startup combinations, second start, closing to the tray, simulated cable continuity through UI exit and restart, end of session, killed process, replacement and restart of a disposable executable |

`App`, `PluginFormats` and `Ui` share CTest's `desktop_focus` lock because their native windows
can take keyboard focus from each other. Keep parallel tests in a single CTest invocation.
Run `Process` without other JUCE test programs, including those from a different build preset.
The second instance waits for responses from JUCE windows. CTest's `RUN_SERIAL` only applies
within one CTest invocation.

Set `VSTC_SNAPSHOTS` to an existing folder to keep the pictures rendered by Ui and Capture. The documentation
uses `overview`, `main`, `direct`, `asio`, `asio-mix`, `voice`, `voice-cable`, `settings`, `folders`, `import`,
`application-profile`, `application-group` and `virtual-aligned` in English and Russian.
Review all 26 PNGs in `docs/screenshots/0.7.2` before packaging. Check the version in Settings,
both expanded chains and the three built-in effects in the Discord profile and the green and grey selection squares in the group menu.
The test uses simulated devices, levels, application activity and example effect names. Check minimum-size layouts separately.
`virtual-devices-ru.png` and `virtual-devices-en.png` show the seven simulated cables.
Open **+ Add cable**. Check `virtual-create`, `virtual-duplicate` and `virtual-create-offline`
in both languages. Blank and duplicate names must disable creation. Correcting a duplicate
clears the warning in the dialog. Turning Listen off disables output selection. Save a
disabled cable and check that its row still shows −∞ dB (`virtual-disabled`).
Check `virtual-created`: the framed notice overlays the bottom of the cable list. Close
it with **×** or let it fade after three seconds. Neither panel should move or resize.
Show a second notice before the first expires. It must remain visible until its own timeout
or dismissal, even when the first timer fires.
`virtual-recreate` shows the name change warning. Switching languages keeps the edited
name and updates the warning and action without replacing the cable. App routing instructions appear only
on hover. Check immediate selection, then the Windows mixer, refresh and **×** in that order.
The placeholder must remain legible at minimum width. Selecting another row must preserve
all seven simulated cable readings.
Check the VST buffer label at 48, 96 and 192 kHz (Auto, 10 ms).
Choose 5 ms, refresh and check that it stays at 5 ms. Select Auto to restore it. Hover, click
and tab through the checkboxes. Only the label should change colour on focus; the
indicator should remain a single 11 × 11 square in logical pixels.
In Tools → Channels, check that the stereo mode is shown only for stereo cables.
The standard VST mode hides the profile selector. Choose a separate process and verify
that a new selection requires a valid profile. Set manual clock trim and switch tabs before applying. Reopen
Channels to check the saved value. Apply a change on the second cable and verify
that the first cable, clock sync, channel map and unavailable profile ID are preserved.
Exactly 0 dBFS is valid. Test a higher peak, a repeated peak extending the two-second
warning, manual dismissal, and a single-channel overload before PCM packing.
Drag an expanded cable by the grip, cancel with Escape, then repeat and drop it. The controls
move with the row, the selection follows the cable, and only the drop saves the new order.
`virtual-dragging-ru.png` and `virtual-dragging-en.png` show the lifted row.
On Via cable, Virtual cable, Cable-free and ASIO the status strip up to the language buttons
shows a pointing hand and opens the corresponding details on click. Voice speed has a normal
cursor and no report. Check the eleven rows under **All cables** and ten per cable in both
languages (`virtual-details` and `virtual-one`). The Windows service row belongs only in
the overview. Hover over it for the first tick and restart count. The engine panel ends
with its buttons. Compare `virtual-fixed-825` and `virtual-fixed-784`: the visible
rows must line up exactly. At both heights, at 900 and at minimum height the engine
panel stays 298 logical pixels high with 46 px between rows. Short columns scroll, and
extra space stays below the panel. The selected name uses the green 24 px voice
speed style. Open **Preset** and click outside once: the selection stays unchanged and the
field has its normal border. Open it again with the keyboard and press Escape: focus
returns to the field for further keyboard navigation. Check the mixer in `virtual-mix`: drag, scroll
one step or double-click to reset. Check that sliders and switches take effect immediately.
Toggle **Mute** next to Windows sound settings. The selected cable keeps its connection,
Listen state and input meter while its output goes silent. Check the first UI update
before the engine responds and verify that **Unmute** restores sound. The separate
VST safeguard in **Tools → Channels** takes effect on **Apply**. Check intermediate wheel
frames for the list and the settings column, and confirm that scrolling over an enabled
slider leaves its parent stationary. Engine settings and the monitoring level use **Apply**.
The ASIO guitar send changes immediately on drag or wheel (1 dB per step). Double-click resets it to 0 dB.
Voice speed, slowdown limit and sensitivity change immediately. `Ui` sets 0.85×,
10 s and −6 dB on a simulated microphone and checks the resulting speech delay.
In `voice-small`, check that the speed control and the status strip both show
1.25× immediately after moving the slider, before the next timer tick.
Check the engine explanations over both the labels and their selected values.
At minimum width the dB reading sits below the cable name and the thin bar
below the status. Hover a waiting row to see which end is missing.
A muted cable keeps its input signal and endpoint IDs. `Capture` checks swap, overload, mute and counter reset on
simulated rings. `PluginFormats` delays a reply to distinguish a late VST response
from an occupied request slot.

In `tools-matrix` check all eight rows and columns. `Capture` verifies weighted
sums and differences on modeled rings. Check `tools-batch-empty`, `tools-batch`,
`tools-batch-volume`, `tools-batch-balance` and `tools-batch-many` in both languages. Verify the old
and new values, the affected count, stereo-only selection and cancellation.
Tab to the eighth cable and back. Check that the focused row stays in view,
the list shows seven whole rows and the long name retains its final character.
`Ui` also checks that a stale preview cannot overwrite newer settings. At
960 × 524, open Tools and switch tabs rapidly. The underline should settle
under the last selection. With Windows animations off, changes are immediate.
Click **Refresh status**
in Components, then switch to Backups: Duplicate should have no focus outline.
Tab to the button and check that the keyboard outline is visible.
`Sar` checks isolated repeats, silence and periodic input.
`State` exercises ZIP round trips in disposable directories, including legacy
profile names, malformed contents and duplicate paths. Never restore fixtures
over a user's running configuration. Verify isolated profile retry separately
with a disposable profile and confirm unrelated workers stay connected. `Sar` checks
the 2/5/30-second retry schedule, paused processing, budget exhaustion, heartbeat
accounting, one-minute reset, configuration failures and format-sized repeat storage.
`Ui` checks report scope and simulated component action guards. Compare `tools-status`,
`tools-detail`, `tools-service`, `tools-driver` and `tools-apo` in both languages.
`Sar` locates three markers in synthetic input at 8, 44.1, 48 and 192 kHz, including
onsets at packet boundaries, silent padding to 40 ms and a mix with quiet playback. It rejects silence, masked
signals during loud playback, competing echoes and inconsistent delays.
`Capture` checks worker CPU and process CPU, PID and working set across the host channel.
`Ui` checks advice, simulated signal guards and the `tools-resources` view in both languages.
On a dedicated test pair, lower the volume, disconnect listeners and keep an app playing
quiet audio. Verify that Latency is enabled and Test tone is disabled. Confirm Latency twice.
Check the result against a known delay inserted in the chain, then suppress the marker and
check that no stale result survives. Confirm that CPU / RAM lists shared memory only once.
When comparing buffer settings, keep the same event-driven probe and endpoint formats.
Report the range and median of all nine samples from three runs. Older polling measurements
include additional wake-up delays and cannot demonstrate a change in playback latency.

In `tools-events`, verify that the selected cable's timeout includes the retry delay,
the shared missed-tick warning is visible and the other cable's events are omitted.
The exported diagnostic report keeps the original event fields. In `tools-apps` with
no session selected, check that Assign and Unassign are disabled and Add EXE is available.
On a disposable Windows installation, verify the device list and cancel before testing
APO changes. Check that enabled cables prevent service removal and that an installed
service prevents SAR removal.
`Sar` checks the planned intervals across 600 wakes per mode, including the 4/4/2 ms
sequence. `Capture` switches between one, two and four workers on seven simulated
pairs and checks 6- and 8-channel PCM transfer. Check speaker positions separately
on Windows before relying on a surround layout.
`virtual-long-name` checks renaming a cable with a 63-character name. Cancel and verify
that the original name and ID remain unchanged.
In both languages, the test checks that the tray shortcuts for **Settings** and **Virtual
cable** are disabled while a cable confirmation is open.
The UI test does not read the user's device names, plugin folders or profiles.

In `Capture`, each simulated playback ring contains 960 frames. The left channel counts from
1 to 960, the right channel sets a different peak on each cable (0.25 to 1.0). Replacing the
fourth pair introduces a new mapping with a peak of 0.125. Toggling Listen on the third changes
only that pair's reported preference and keeps every instance ID. Reapplying the same setting
preserves the previous backup. `State` tests that a retry targets only the requested UUID and
leaves unspecified preferences untouched. The test keeps all eight mappings
open across child restarts, checks each displayed level and held peak within 0.1 dB, and
compares every byte of the recording rings after shutdown. It hides and shows the window,
checks all three tray exit commands, opens **Virtual cable** from the tray in a new interface
and exercises all four combinations of playback and recording. Switching a pair off and
back on keeps the other instance IDs. The header follows the selected tab.
`virtual-levels-ru.png` and `virtual-levels-en.png` show four connected pairs and three
with one or both streams stopped. This checks routing and IPC;
the Windows audio engine and driver are outside the simulation. The feedback test supplies
a missing SAR ID followed by an uppercase ID and checks direct and indirect loops after refresh.

`Sar` checks one second of ring transfers at the preset rates from 8 to 192 kHz and
additional fractional-frame cases, at 8/16/24/32 bits and one/two channels. Checks include
exact frame and notification counts, wraparound, unsigned 8-bit silence (128) and signed PCM.
`Sar` also checks mono mixing, 8-bit quantisation and conversion from 44.1, 48 and 192 kHz
to 8 kHz and back: a 1 kHz tone keeps its pitch and level, a 6.5 kHz tone is suppressed
and reconnecting clears the filter history. `Capture` switches the second pair to
8 kHz / 8-bit mono processing and back without changing any of the seven instance IDs.
`Ui` expands the row and exercises six non-editable lists, device limits, live processing,
restart confirmation and cancellation. `State` validates saved formats and reads legacy settings.

`Capture` also loads a saved gain plugin on two simulated SAR outputs in a separate
engine process. The cable list reverses the order of the routes. Each input has a
different level and format (48 kHz stereo PCM16 and 44.1 kHz mono packed PCM24).
The test checks the original PCM peaks alongside processed and bypassed
peaks, Windows session priority
on one output while the other stays on SAR, resumption after that session ends,
receiver reconnection, and the actual stereo samples in the first recording ring.
It checks the route and summary buffer estimates
as the session switches from SAR (two 5 ms blocks) to Windows APO (one 10 ms packet)
and back. With device processing off, check dry audio and an inactive SAR insert.
`Ui` assigns two simulated apps to one cable, resets one while retaining the
other and checks both the **×** button and the first row of
the open list (Up, Enter), protects assignments to another cable, checks the field
and the cleared assignment, and saves
`virtual-default-ru.png` and `virtual-default-en.png` when screenshots are enabled.
`State` reloads the executable and cable UUID from disk and uses a simulated policy writer
to test restoration. Changing the PID is safe; a different executable path, a separate
console output, another explicit output, a disabled cable, a reassignment or a reset during
enumeration must prevent stale writes.

On a Windows desktop, close any existing Sound dialog before testing each shortcut.
Open **Windows sound settings** from the Via cable toolbar and sample rate list,
Virtual cable and Cable-free. Check that the classic Sound window starts on Recording in each case.
**Windows mixer** should still open the per-app preferences. No device change is required.

In a short supervised Windows 10 check with SAR 0.14.0.433, `vstc_sar_engine` ran the
application's `CableEngine` with one temporary pair. Windows changed the default input and
output. The external test supervisor restored the original devices and verified all six
assignments before sending audio. Both connection orders matched 48,000 stereo frames each
with no packet discontinuities. The peak returned to zero. Median submission-to-read times
were 47.0 and 48.0 ms including a 30 ms queue, Windows and the test reader. This check
did not exercise the live UI, renaming or sustained playback.

A separate two-pass check kept the same UUID and requested a different name. Both Windows
endpoints retained the original name. Audio passed in both orders before and after the change,
but the final meter reading was still nonzero at shutdown and the host failed the check.
The [revised test](../tests/sar/README.md#application-engine-check) requires new IDs, checks both
names and waits for two complete silent meter intervals after each pass.

The revised check on Windows 10 with SAR 0.14.0.433 passed. Both endpoints received new IDs
and displayed the requested name. Windows selected the replacement devices as defaults; the
external supervisor restored and checked all roles before the second pass. All four 48,000-frame
patterns passed without discontinuities or missed clock ticks, and both meter checks passed.
This exercised the application's engine through the manual harness. The GUI tests use simulation.
Both live checks predate the engine's own default restoration. `State` tests it with fake
Windows assignments and policy writes, including linked roles, delayed identities, missing
devices, competing selections, failed writes and expiry. See the [manual check](../tests/sar/README.md#manual-check-of-the-windows-warning)
for verification without external intervention.

`.\cmake\build.ps1 -Preset release -Test -Package` also checks the ZIP against the list of expected
files and rejects empty, duplicate, missing or additional files. CI uploads only that archive.

For an optional live GitHub check, set `VSTC_TEST_RELEASE` (version without `v`),
`VSTC_TEST_DIGEST` (lowercase SHA-256 hex) and `VSTC_TEST_BYTES` (ZIP size) before running
the App group. This verifies the public download in memory. CI runs offline by default.

`App` pauses the test VST3 inside `GetPluginFactory` until the message loop switches to another
profile. The replacement must load and the interrupted plugin must not reappear. `Capture` opens
both tabs during direct startup, then opens a single cable editor and checks that the remaining
cable effects only load on Start.

### Cable tools and Windows service

Run automated tests in the isolated test folder first. Confirm the single Listen checkbox,
staged mixer and engine presets, disabled copies, independent playback and recording
bindings for one executable, and a transfer with a late or stale isolated VST reply.
Check the 8-channel path and stereo downmix with distinct channel signals.
`Capture` also checks that the Browser row and L/R peaks follow playback with Listen off
and no recording client, while the output stays silent and VST stays idle. At −6 dB,
the input level stays unchanged until a recording client connects. The meters and
output statistics then show the attenuated signal. `Sar` checks the playback-only
path across ring boundaries and with the safety gate closed.

On a dedicated Windows test machine, check first-cable installation, UAC cancellation,
upgrade, rollback, repair and removal with all cables disabled. Verify that a saved profile
with matching buses runs in its own process. Test both fallback policies and confirm that
other pairs keep working. Verify channel positions against the actual Windows speaker mask.
Compare the optional clock estimate with an independent reference. The diagnostic tone
requires explicit confirmation and an idle non-default cable; disconnect monitors before
testing it. Never run these checks as part of unattended unit tests.

Use an elevated 64-bit PowerShell as the intended owner. Back up the program, configuration,
active endpoints and all six default roles first. Supply a trusted release path and its
independently verified SHA-256 to `.\cmake\cable-service.ps1 -Executable $exe -Sha256 $hash`.
The installation check opens a SAR control and creates a test mapping without creating devices.
Stop the previous local host before starting the service-aware client. Check the LocalService
account, automatic startup, AudioEndpointBuilder dependency, recovery actions and file permissions.
Verify that only enabled cables are in the registry manifest and that no application paths appear.
Compare roles, endpoint IDs, levels, Listen, profiles and app assignments with the backup.
Check `cable-agent.log.txt` for authorization of every pair and `cables.log.txt` for active streams.

On a dedicated test machine, check sign-out, cold boot, resume and forced host/service failures
separately. Verify that only the service owns SAR, that quitting the host leaves endpoints alive,
that the mute-on-failure option silences the selected cable and that recovery stops after three
failed restarts. Measure time to device enumeration separately from user-session audio and VST
readiness. To revert, exit the UI and host, run `.\cmake\cable-service.ps1 -Remove` as the
installing owner, then launch the local client. Removing the service disconnects the pairs.

### Per-application audio

- Simulate an unavailable output for two automatic rules. Check independent 2/5/30-second retries, a 30-second ceiling and reset after one connected minute. Disable one rule while waiting. The other should resume when its original output returns without rewriting `applications.json`. Verify profile errors and explicit mixer conflicts do not trigger retries.

- Verify automatic routing with a player that switches outputs directly and with a source that follows Windows policy. Check the original destination returns on disable, explicit mixer assignments are preserved, only one render endpoint appears, and all six default roles remain unchanged. Check hover across the text and arrow of all selectors.
- At minimum width check the three adjacent add buttons in both languages. Open **+ Add application** during playback. Apps with a signal should appear first. Pause and resume while the list is open: the indicator should change without reordering. A silent active stream should not be marked. Check that unrelated helper processes are hidden and Browse for EXE remains available.
- Add a silent EXE from the list and another by path. Both should start enabled with **Cable-free SFX** and **Windows default**. Cancel the connection prompt. Verify the row requests a profile, no worker starts and the endpoint remains unchanged. On a previously connected test output, select a profile, start playback and check the meters. Reselect a disabled app and check its saved mode, power and output. Drag an app between devices, cancel with Escape, reorder again and reopen. Check that the editor title contains only the plug-in name, including after reopening a minimized editor.
- On a compatible test output with system effects off and Protected Audio DG enabled, check that the prompt names the output and warns about driver effects, Protected Audio DG, DRM audio and the playback pause. Changing the default while the prompt is open must invalidate confirmation. With permission, confirm and then disconnect. Check the original system effects switch, driver effects, defaults and the restored Protected Audio DG value. `Capture` uses an isolated registry to check rollback, automatic Protected Audio DG disable for SFX, sharing with APO and restoration after the last effect.
- `Process` exercises update cleanup in a temporary folder. Verify numbered and matching hash backups disappear after startup, while unrelated files, hard links and incorrect hashes survive.
- Add an EXE on a connected output without SFX support. Verify that its row expands and application settings open automatically. Choose **Use SAR**. With the driver missing, check **Install SAR** in this same window. `Ui` simulates a failed download, wizard launch, an inactive driver, a version mismatch and a ready driver in both languages. Only a compatible driver should unlock Apply for an enabled automatic rule. Reopen a saved SAR rule with the driver absent via the sliders icon and check that Install SAR is enabled immediately.
- With Discord idle, check that the row names the dedicated output and that application settings show the path under **Voice & Video**. Check again with a non-Discord app: no Discord instructions should appear.
- In **Automatic (SAR)**, test Discord with concurrent voice, mute/unmute sounds and a stream. Only the communications role should switch. Compare the dedicated output against the main output; record which sounds the installed client actually routes there. Repeat with an explicit output, then verify all three app roles and six system defaults after disabling.
- On the sharing PC, check that **Communications** appears during the call. With a consenting listener and headphones, share the entire screen with sound and play a game. The listener should hear the game once and no delayed copy of their own voice. Compare sharing only the game. Note the Windows build, Discord version, playback device, any **Standard output** warning, and whether game volume changes during or after the call. Check OBS application capture and full device capture separately; the two can include different streams.

- Check Applications at minimum size in both languages: refresh, select by path, choose a profile or pass-through where supported, apply and confirm/cancel removal. Power is controlled only in the row. Applying settings to a disabled row must leave it disabled. Round-trip `applications.json` through backup. Check safe start and malformed rules.
- Check saved application rows, output selector, power, post-effect dB and routing settings. Verify the Profile label and selector align with device rows in both languages. Toggle several EXEs without closing the list. Check the green and grey squares, live, idle and closed labels, removal of the primary EXE, duplicate rejection and mixed row order.
- Check that the output list contains devices only. Scroll a long list twice, check an intermediate frame with Windows animations on, and click the visible row. The underlying device list should stay still.
- Open the same plug-in in two rows sharing Music. Edit the first and close both, leaving the second untouched. Reopen to check that the first edit was retained.
- Add and bypass effects, close the editor unchanged, then adjust a parameter and close it. Check automatic persistence across two rows sharing Music, independent chain bypass, explicit Save As, protection of external edits and editing with a damaged device draft. `App` checks two processors sharing one row and a third on another row. `vstc_stream_check --continuous` checks individual and chain bypass changes in a restricted SFX host while the control stream remains unchanged.
- Compare a pinned row with **Windows default**. Switch from speakers to headphones and back, including temporary loss of the default. Check automatic SAR playback follows without moving the pinned row. For SFX try both a source following Windows and a pinned source. Confirm the new output requires separate SFX setup and a pending confirmation cannot be applied to a different output.
- Use a quiet test source on a dedicated muted playback device. Keep the session unmuted. Verify pre/post meters and the tone on a separate output, with and without a profile. Unmute the source device: processing should pause. Mute it again and restart the source; verify recovery. Check matching endpoints and ambiguous processes are rejected.
- Verify tray operation and shutdown of the child when the interface exits. Restore device mute and routes.
- For playback latency comparisons, obtain consent and back up first. Use one test EXE, the same physical output, 48 kHz stereo, fixed render queue and identical markers. Measure direct playback, continuous SFX, automatic SAR and any cables already monitored on that output. Use the same zero-latency plug-in chain where supported and record bypass separately. Verify processing by gain and leave a control stream untreated.
- Time each marker from just before `IAudioRenderClient::ReleaseBuffer` to just after `IAudioCaptureClient::GetBuffer` returns the destination loopback packet containing its first frame. Record padding, marker offset, dropouts and capture flags. Report median and range over at least nine markers per path. Repeat the series if any marker is ambiguous or a stream breaks up. Keep the render stream open across direct playback and SFX to measure the frame shift separately. Reopening on SAR resets the source frame counter. Cable capture alone excludes monitoring; endpoint loopback excludes the acoustic path.
- Check gain separately from timing. The SAR output meter reads samples after clock correction. Interpolation can change peaks on wideband markers even with constant plug-in gain. Use the steady part of a quiet calibration tone and cross-check the coded signal against direct playback. Keep loopback audio in memory and save only measurements.
- Stop the SAR worker while the test source is still running, verify its temporary assignment was released, then close the source. Compare profiles, application rules, active devices, defaults, volume, mute and monitoring with the backup.

### Experimental per-stream effect (manual diagnostic)

With the Windows SDK and permissions to start a real-time ETW session:

```powershell
.\cmake\build.ps1 -Preset release -Target vstc_stream_check
.\build\release\tests\vstc_stream_check.exe --self-test
```

The explicit target builds `VstcStreamProbe.dll` outside the application resources and installer.
`CapturePeer` loads it directly with simulated endpoint objects. The test sets a known thread
activity, sends synthetic client events under a private test provider and verifies the owner
across two processes. Check both initialization versions, missing activity, discovery, RAW,
capture, in-place and separate buffers, silent frames and zero declared latency. No real
device, route or effect registration is involved.
The self-test expects one class factory request and eight calls each to `CreateInstance`
and `Initialize`. One intentionally invalid initialization, two discovery requests, one
capture and one RAW stream must contribute no owner. The three eligible renders include
two with the same test activity and one without an activity.
The same command loads the local VST2 and VST3 test modules in the observer. It checks
their combined impulse response through `CaptureBridge` at 48 kHz: a gain of 0.25 after
480 frames, then 720 frames with 240 samples of latency in the second plug-in.

On a separately prepared lab endpoint only, `--watch <audiodg PID> <client PID> [...]`
listens for ten seconds. Open a new shared render stream during that interval. The probe must
already be attached as an SFX. Match its initialization event to both render-client buffer
events by activity, with up to eight pinned client processes in the observer's session.
For a silent check, launch two test executables and wait for `Listening` before initializing
three shared clients per process on the same explicit test endpoint. Use private session
GUIDs, `AUDCLNT_STREAMFLAGS_NOPERSIST`, `GetBuffer(0)` and `ReleaseBuffer(0, 0)`.
Do not call `Start`. Keep both processes alive until the observer exits. Require six distinct
SFX activities, six client activities, three matches for each PID and no missing or lost events.
Check the per-PID counts even on exit code 0, which indicates at least one match.
For a silent compatibility check on an explicitly authorized composite SFX endpoint, use
`--alongside <audiodg PID> <client PID A> <client PID B> <existing SFX CLSID>`.
Keep the original SFX first in the list. This command observes for four seconds and never
arms a processing command. During the window open three zero-frame clients per EXE as above.
Require three `companion` and three `both` results for each PID. Each match needs a Windows
event 50 for the existing CLSID and the probe's own initialization on the same activity
as the pinned client. Discovery events and other audio hosts do not count. After restoration,
repeat the silent check: expect exit code 2, three `companion` and zero `both` for each PID.
Verify the original effects list, volume, default roles and active application routes.
This only verifies initialization. Actual audio through the combined effects needs its own test.
The separate Windows initialization count uses audio event 50 for the probe CLSID on
Windows 10. It is a troubleshooting aid only. A match always requires the probe's own event.
The DLL also reports calls to `DllGetClassObject`, `CreateInstance` and `Initialize` before
parameter validation, plus discovery, RAW and capture counts. These markers carry no stream
identifier. They cover only the observation window: Windows can cache a factory before the
watcher starts. Zero matches without any `Initialize` entry cannot disprove the ID hypothesis.
For activation troubleshooting, start the watcher before publishing the isolated test device.
Compare its `DeviceGraphInitialize` event with the registered processing mode. The graph mode
alone does not prove that the DLL ran. If the same DLL is tested separately as an endpoint
effect (EFX), use only its activation counters. An EFX receives the mix; even a matching
activity ID would not identify the owner of the mixed audio.

On Windows 10, check event 50 for both the original and the test SFX class. A readback of
the new CLSID can coexist with six activations of the previous class. On a dedicated, idle
USB lab output, disabling and re-enabling just the render endpoint after changing the class
made Windows reload the effect. Repeat the refresh after restoring the original class and
effects switch. Verify the saved properties and repeat the silent clients with the probe
detached: require zero new probe initializations even if `audiodg` still has the DLL loaded.

For a separate gain test, use an idle lab endpoint and two different synthetic tone executables.
Start `vstc_stream_check.exe --pulse <audiodg PID> <target PID> <control PID>` elevated
before opening either shared stream. After `Listening`, start one stream per process on that
output. Only two unambiguous activity matches with no lost events allow the observer to
publish a single command and exit. The diagnostic SFX checks the stream key at block
boundaries and multiplies only the selected stream by 0.25 for 1200 ms. No audio crosses
the control mapping. If the mapping cannot be opened, verified or locked, the SFX passes
audio unchanged. The pulse expires locally even when the observer has already exited.
Measure both frequencies with WASAPI loopback on the lab output. Require about −12.04 dB
on the target, an unchanged control, and both back at baseline after expiry. Repeat with
the PID order reversed. Check each trace and the restored endpoint properties separately.
Do not replace an in-use device's effects or restart Windows Audio for this diagnostic.

For the VST trial, substitute `--vst <audiodg PID> <target PID> <control PID> <render endpoint ID>`.
Use an idle 48 kHz stereo output. The observer checks the Windows Audio owner and endpoint
of the selected stream's exchange and warms the two test plug-ins before issuing the command.
Only that stream sends blocks for processing during the 1200 ms window. The host runs outside
`audiodg`. A missed reply ends the trial's processing and returns the stream to direct playback.
Require zero lost events, late replies, empty render queues and loopback discontinuities.
Repeat with the two PIDs reversed and `--vst-delay` to add exactly 240 frames in VST3.

For an offline check of saved application profiles, run
`.\vstc_stream_check.exe --profile-test $PID` from an ordinary PowerShell window.
It uses the launcher's identity, a synthetic endpoint, and a temporary application rule,
catalog and profile containing the two test plug-ins. A separate process loads the
saved VST states. `CapturePeer` loads the diagnostic DLL locally and drives two
in-memory render streams. Require 128 ordered replies at gain 0.25, an unchanged
control, and rejection of the wrong endpoint and a mismatched process creation time.
The test deliberately withholds reply 129. The next packet must pass through unchanged
and report exactly one missed reply. No Windows Audio stream is opened. The local
peer uses ordinary pageable memory; it does not exercise real-time scheduling or the
page locks required by `audiodg` in session 0.

The lab-only `--profile-host <target PID> <render endpoint ID> <absolute test data folder>`
rejects administrative tokens and requires an isolated copy of the test data. Use a
standard user at medium integrity or lower. When UAC is disabled, an explicitly
restricted token at that integrity with only `SeChangeNotifyPrivilege` also works.
The enabled rule
must match the full executable path and output and have a profile. Only use trusted
test plug-ins. Supply the returned ticket as the last argument to the separate observer:
`--vst-profile <audiodg PID> <target PID> <control PID> <render endpoint ID> <ticket>`.
The observer checks the session owner and process identity; it never loads this profile.
The host times out after 30 seconds. Use the same quiet sources and 1200 ms limit as
above. The relay rejects late, non-finite or excessive replies (peak above 0.005).
Its 15 ms timeout applies outside Windows Audio; a shorter audio deadline can still
cause an earlier dropout. This test does not enable continuous processing.

When checking coexistence with a vendor SFX without recording the output, use two
known, quiet sources and the probe's before/after peak counters. These cover only
the selected and reference activity IDs from 150 to 1050 ms of the trial. Require
nonzero packet counts, a 0.25 target peak ratio and an unchanged reference peak.
These counters cannot measure acoustic latency or effects downstream of the probe.

Use independent `LatencyMarker` codes per source and marker, including three before, three
during and one after processing. Compare the loopback sample index minus the generated
sample index against each stream's baseline. The selected stream must shift by the SFX
maximum frame count plus plug-in delay; the control must retain its level and timing.
Check both again after expiry. Measure `ReleaseBuffer` to loopback `GetBuffer` separately:
this includes queued playback and packet delivery, and excludes the headphones' acoustic path.
The diagnostic changes latency abruptly at the window boundaries and has no production
latency compensation. Keep it confined to synthetic signals on an isolated output.

An exit code of 2 means no confirmed match; 1 means a diagnostic error. ETW data stays in
memory. This is diagnostic evidence only: the relationship between the providers is
undocumented, and this tool does not authorize or process an audio stream.

### Continuous SFX

- Build `vstc_stream_check` and run `vstc_stream_check.exe --continuous` as administrator. This offline test uses a private ETW provider, synthetic output, separate test client, temporary catalogue, the production stream DLL and a restricted `--sfx-profile` host. Check the original signal before attachment, then a distinct first block and 180 replies. The processed signal must lag by one 480-frame block (10 ms at 48 kHz); the control must return the current block. As one plug-in and then the whole chain enter and leave bypass, the gain must follow 0.25 → 0.5 → 1 → 0.5 → 0.25. The peer allows extra reply time, so the block shift gives no wall-clock latency estimate. No audio device or installed rule is used.
- `Capture` exercises the CompositeFX list in a private registry hive. Check preserved third-party entries, rejected unsupported outputs, failure rollback and removal. `State` rejects incompatible mode flags. `Ui` checks mode selection at minimum window size in both languages.
- On a test Realtek output with CompositeFX 13/14/15 and the default endpoint mode, check **Fix APO** with Windows enhancements off and on, with and without VST Connector SFX. Cancel first and check that nothing changed. Confirm, check that the driver effects remain in order, verify playback and an audible gain change, then remove the effects in both orders. Check enhancements, default playback roles and Protected Audio DG after removal. Never detach speaker protection to run this test.
- Check **Connect SFX** on an empty output. Verify the first working registration wins and that failed automatic selection restores the original output and offers SAR. Test failure during refresh and shared audio initialization, disconnect after a driver change, and restoration of missing vs. existing properties. On a consenting test machine, verify actual meter movement during playback, bypass comparison and successful disconnect before removing the build.
- Use **Check output** after registration. Confirm separate playback and communications results and discard late results when switching outputs. `vstc_stream_check --self-test` uses synthetic client events and a local shared block to check a matching endpoint, a different endpoint and missing events. A successful silent probe alone does not establish that the target app is processed.
- Verify automatic FX13 → FX5 → FX1 fallback only on a fresh output. A working channel in either category must stop the search. Check that uncertain event data never triggers fallback. Exercise failed refresh, failed initialization and occupied slots in the isolated registry. Compare reports without sharing audio, file paths or device IDs.
- In the private registry, disconnect the previous single SFX with a different DLL, reconnect and verify complete cleanup. `vstc_stream_check --self-test` loads the shipping SFX in a separate process with two synthetic streams. Check the observer marker, matched initialization and lock, separation of the other stream, missing DLL events, failed priming and timeouts. Zero activation counts alone do not prove that the DLL was never loaded.
- Verify FX13 → FX1 → FX13, blocked transitions on occupied driver slots, rollback on refresh or graph failure, and direct removal of FX1 with and without pre-existing modes. Run `vstc_stream_check --continuous-legacy` and `--continuous`. Both use two synthetic streams; only the selected stream should change gain. On the target machine check `FX1=ours`, `initBytes`, render pairing and the open channel, then test Discord and an unrelated app separately.
- Separately, with consent and a verified backup, check initial connection, shared output, multiple EXEs, disable/re-enable, host loss, standby, source restart and removal. Compare driver effects, output levels, defaults and unrelated app assignments afterwards. The synthetic check does not validate the installed Windows event provider on another build.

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
speed, limit and sensitivity span the panel and take effect immediately. Only the width of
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
On expanded device and virtual cable rows, the stripe ends at the bottom of the header,
including while dragging and after dropping the row.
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
For cable-only changes, also compare the `CAPTURE_APO` resource in the new executable with
the previous release build. A change to the shared bridge can change the DLL hash and
the component CLSID. Check both startup logs for unexpected component update requests.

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

## 0.7.2 compatibility and release checks

- Reproduce the `Clear.vst3` crash seen on exit of an earlier device APO engine. Test normal exit,
  update and restart with the editor both open and closed. Check Windows Application events and
  verify the last saved state after restart. A UI restart with the engine still running skips this case.
- Repeat the seven-pair SAR hardware run. An earlier run lost 144 frames after 15 min 9 s.
  Record discontinuities, late wakeups, clock drift and CPU load over several hours, including
  the default VST buffer and the optional 5 ms setting. Keep the hardware results separate from simulation.
- Use clean Windows 10 and 11 x64 machines. Check first run and upgrades from 0.5.0, 0.6.0, 0.6.1, 0.7.0 and 0.7.1 with existing
  profiles, startup settings and routes. Test driver and service setup, SFX connection, cancellation,
  removal and recovery after sleep, reboot and a process crash. Verify original driver effects,
  recording and playback defaults, app assignments, levels and monitoring after cleanup.
- Switch the default output with active playback in SFX and automatic SAR. Check pinned outputs,
  a player that follows Windows, a player with a fixed output and an output without SFX.
- Check that a clean checkout contains the new source files, service script, test fixtures, guides
  and all 26 screenshots. Build and test the release commit in CI. Unpack the ZIP in a clean folder
  and check the EXE version, both READMEs, images, local links, licenses and SHA-256.
- Verify that both READMEs and the English and Russian website pages link to
  `VST-Connector-0.7.2-x64.zip` under `v0.7.2`. Compare the downloaded ZIP with the local build.
  Check the social previews, interactive demo and the update from 0.7.1 against the published asset.

## Additional coverage needed

- Cable-free: a real voice in Discord, computers other than the development one,
  Bluetooth and microphone arrays with more than two channels
- Acoustic latency including the headphones. The Sony loopback measurements end at packet delivery.
- Editor and preset compatibility across other commercial plugins
- Moving the window between monitors with different scaling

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
  Device APO plugins run in a separate engine. Application processing uses separate workers.
  Safe start applies to interruptions while
  loading a plugin or opening its editor during the current Windows sign-in.
  One that hangs forever cannot be stopped; exit the program.
- In cable mode, input and output must be set to the same sample rate in Windows. The headphones may differ.
- Cable-free devices need a computer where Windows accepts unsigned audio components. RAW mode and
  unsupported formats bypass processing and microphone mute.
- Application SFX requires an administrator session, a compatible shared 48 kHz stereo output and
  enabled system effects; confirming setup automatically disables Protected Audio DG if needed. Audio may pass through unchanged before stream identification or when
  the host misses a deadline. Test notification sounds as well as the main application stream.
- Automatic SAR routing depends on the app using its assigned output. An explicit device choice
  inside the app can override Windows routing. Discord uses the communications role only.
- ASIO requires one x64 driver for both the instrument input and headphone output. The automated tests
  simulate the driver; check latency and channel routing on the actual interface using [ASIO.md](ASIO.md).
- WASAPI uses shared mode. The host supports 64-bit effects only; instruments are unsupported.
- Effects see mono or stereo. Side-chain inputs receive silence.
- Changing the chain interrupts the sound for a few milliseconds, or for as long as a plugin needs.
- In **Via cable**, continuous input above the quiet threshold can delay autosaving plugin parameters.
  Forcing the program to quit can discard changes made since the last save.
- VST2 support relies on FST, an independent description of the interface. Rare functions of some
  plugins may be missing.
