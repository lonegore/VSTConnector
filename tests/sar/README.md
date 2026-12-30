# SAR prototype (Windows x64)

The offline test, manual host and application share the 48 kHz stereo PCM16 code in `src/audio/SarPair.h`. Each tick copies
48 frames (192 bytes). The 1 ms period describes the host clock. See below for client timing.
The host, WASAPI probe and offline test are separate from VST Connector and its package.
The host and application share `SarDriver.h` and `SarEndpoints.h`; the host uses dedicated
test IDs. Its tests do not verify the application's driver discovery, protection against default
changes or device management UI. The `State`, `Capture` and `Ui` suites exercise these controls
with synthetic device data. `--test-folder` keeps the engine in simulation even if SAR is installed.

## Application engine check

Build `vstc_sar_engine` explicitly and run `vstc_sar_engine.exe --check-driver` to check discovery
and driver version through Configuration Manager. This command never opens the driver or publishes devices.

The separate **live** mode `--create-engine-pair` uses the application's `CableEngine` with a
fixed test UUID, without opening profiles or launching the UI. It requires a supervisor with
fresh manual-reset `Ready`, `Safe`, `Cancel` and `Stop` events under `Local\VstcSar<session>`,
where `<session>` is `VSTC_SAR_SESSION`. Wait for `Ready` (creation requested), verify both active
endpoints and all six original Windows default roles, then wait for `Safe` (the engine's default
check has passed). Only then run `vstc_sar_probe.exe --verify-engine-pair` in the same session.
The host requires the probe's transfer mutex as well as the normal default check.
Signal `Stop` on probe success or `Cancel` on failure. The host times out after 20 seconds.
Check both exit codes, the reported peak, return to silence, skipped ticks and final Windows
assignments. Windows may automatically select a new device even while transfer is blocked.
This check is excluded from CTest and the application package.

For a supervised rename check, use `--create-engine-rename` with an additional manual-reset
`Rename` event, initially unset. After the first successful probe exits, reset `Ready` and
`Safe`, then signal `Rename`. Wait for both checks again, including verification of all six
defaults. Keep `Rename` set for the second probe. Verify that both Windows IDs changed and
both names changed from `VST Connector Test Engine` to `VST Connector Test Engine Renamed`, then
repeat `--verify-engine-pair`. Request `Stop` only after the second probe succeeds. Cancel on
any failure. The two passes share a 30-second timeout. Check that the host reports two different
instances with nonzero peaks and a return to silence both times. The first reading after each
request can include audio from the previous interval. The host discards it and checks for two
consecutive zero peaks. Windows cached both original names when the old UUID was reused in
testing; this check now recreates the pair with a different UUID, as the UI does.

## Manual check of the Windows warning

Use a disposable Windows account on a test PC with SAR installed. The normal application can
create real endpoints and Windows can select them automatically. Record the original input,
output and communications defaults first. Keep other audio applications closed.

1. Create a single cable in **Via cable → Virtual cable** with **Listen to new cable** off. Observe all six roles without a script that
   changes them. If Windows selects either end, verify that the engine restores the original
   active devices including separate communications defaults. A run with no automatic switch
   does not verify restoration. Check for **Idle** once both ends settle with no clients.
2. After **Idle**, manually select the cable as the default output. The engine should leave it
   selected, pause transfer, mark **Via cable** and its **Virtual cable** button with `!` and explain the pause on hover.
   Restore the output manually. The warning should clear after the check.
3. Minimise to the tray. On the test PC, select one end as a communications default. Check
   for a single notification if Windows permits notifications. Reopen the panel from the tray
   and confirm the warning remains while that role is assigned.
4. Restore the original assignments, remove the test cable, then use **Stop all processing and
   exit** if available. Verify the pair leaves the active list and recheck all six roles.

The offline suites check the states that trigger the warning. They cannot verify notification
delivery by the Windows shell.

## Manual check of the cable controls

On a test PC, create two cables and send different signals through them. Note their Windows
IDs. Turn off one cable using the power button in its row. Both of its endpoints should leave
the active list. The saved row, name and format should remain, and the second cable should
continue playing. Re-enable the first cable and verify that the same IDs return. Repeat with
a quick off/on and with the last enabled cable. Allow time for Windows to remove the old pair.
Check all six defaults after each change.

Expand a row and click the text in each rate field. Both must open a preset list without
a text editor. Previously saved custom rates should still appear for that cable.
Check that cancelling a format change leaves both endpoints intact.
Changing the effective format can replace Windows IDs and invalidate existing app routes.

Click the SAR status bar near the language buttons. Check each of the four explanations
in the timing window. The displayed system resolution is a Windows reading in microseconds;
the missed tick counter alone cannot tell whether audio was lost.

## Manual check of names, monitoring and app output

On the disposable test PC note the existing Windows defaults and use headphones at low volume.
Create a cable with monitoring enabled. Check both device lists in `mmsys.cpl` and the
recording device's **Listen** tab. Verify that changing the switch leaves both IDs intact.
Change it in Windows, confirm the panel follows it, then use the panel to restore the saved
setting. Verify the change in Windows and check a second cable was unaffected.
Test a custom Windows label across restart. Check the warning if endpoint properties are
read-only. Avoid enabling a second monitoring path in the receiving application.

Start a player set to the system output and refresh the app list. Select the player in the
cable row. Verify the immediate assignment in the adjacent Windows mixer and check the signal.
Relaunch the player if needed. With an active test session, reset its output in Windows alone.
Allow a few seconds for the saved binding to return, then check the cable log. A different
explicit output must remain untouched. Reassign the player, choose **Default** in VST Connector
and check that the assignment stays cleared after relaunch. Repeat with **×**. Check other applications,
communications devices, microphone and system defaults are unchanged. The manual tool's
`--check-app-outputs` only enumerates sessions. No automated test writes Windows app preferences.

## Manual check of output effects

On the test PC, send separate signals to two cables and open a receiver on each. Check
**Connected** for both pairs. Enable the two playback outputs in the APO panel with a
gain plugin set to attenuate on each. Verify the effect at the receiving ends. Bypass
one chain at a time: only that signal should return to its original level. Check the
**SAR** indication on any output without a Windows APO session. Where Windows has
attached the APO, the gain must still apply exactly once. Close one receiver and reopen
it, checking that the other path stays active throughout.

Select each cable in **Via cable → Virtual cable**. With both ends connected, check the two readings
beside its name. For a steady signal processed by the SAR path, a gain of 0.5 should put
the output about 6 dB below the input. If Windows processes the sound before it enters
the cable, both readings already include that effect. At idle, compare the input and
output over several updates. One count in 16-bit PCM is about −90.3 dBFS. Only a
zero peak reads −∞ here. Disconnect the receiver and check that the readings clear.

## Offline

From the repository root:

```powershell
.\cmake\build.ps1 -Preset release -Target vstc_sar_tests
ctest --preset release -R '^Sar$' -V
```

The synthetic writer and reader use different ring sizes. The test checks each channel of every
frame over 60 simulated seconds. It also checks pauses, stream replacement, silence when playback
is inactive or transfer is disabled, and bounded catch-up after a clock stall. The checker accepts
gain attenuation and rejects swapped channels, old patterns, dropped frames and missing signals.
Two simulated pairs test isolation, including an intentional leak into one channel at 1/128 gain.
Seven simulated pairs use separate 960-frame rings. Removing the fourth at 317 ms and restoring
it at 562 ms checks sample order, positions and notification timing on the six uninterrupted pairs
and on the newly started pair. The model uses the host's worker, named commands and transfer gates.
The fourth pair sends silence for ten ticks before removal and after restoration while the other six
continue. Tests also cover cancellation before handoff, a failed recreation and group gate loss.
Another test leaves the control open, stops each side of the
fourth pair separately, and restarts it with a new generation and ring. It models a 40.429 ms
pause crossing 41 clock deadlines. It checks processed frame order and notifications, assuming
the clients pause with the host. This does not exercise Windows endpoint removal.
The continuous pattern check verifies alignment after leading silence and a dropped frame near the end.
An injected 38,827 µs pause checks the catch-up limit, deadline and order of already queued frames.
Another simulation uses two notifications per 960-frame ring. After an 8.329 ms host pause, a client
that services the second notification 8 ms late can read overwritten samples or leave stale playback
data. The paced clock passes this case for ten pause positions. The same positions also pass
with consecutive host wake intervals of 5.788, 0.233 and 8.078 ms and an 8 ms client delay.
A 12 ms refill delay still fails.
With a regular host clock, a separate test delays one client by 12 or 15.412 ms after a boundary.
Both delays cause stale playback or overwritten capture in the 20 ms ring. A 40 ms ring passes
these cases and fails with a 22 ms client delay. The simulated delays are independent of host stalls.
Two consecutive wake intervals of 23.093 and 10.163 ms starting at a half-ring boundary leave
a 34 ms notification gap even though an ideal client can still retrieve ordered frames.
The model schedules client work between wakes and assumes ordered notifications. It does not model
Windows scheduling or establish the cause of a live mismatch.
There is no hardware or Windows audio I/O.

For an accelerated 30-minute simulation, run `.\build\release\tests\vstc_sar_tests.exe --simulate-30min`.
This optional test drives seven pairs through 1,800,000 ideal clock periods. It uses the streaming
generator and checker described below, with 480-frame packets in 960-frame rings. It does not
wait on a timer or measure scheduling reliability. The regular CTest covers split packets, gaps,
late drops, corruption, and leakage inside a quiet window. It also injects the same 480-frame
backward shift on either side of the host copy. Both cases produce a polarity mismatch at
frame 470770 in the receiver; only the first produces a mismatch in the host.

## Manual host and WASAPI probe

Build explicitly. Running either program without arguments exits with code 2 before device discovery.
CTest never runs them.

```powershell
.\cmake\build.ps1 -Preset release -Target vstc_sar_host
.\cmake\build.ps1 -Preset release -Target vstc_sar_probe
```

`vstc_sar_host.exe --clock-only` measures the timer for 60 seconds without opening the driver
or creating devices. `--clock-only-paced` runs the experimental clock under the same conditions.
In all modes the host requests 1 ms timer resolution with `timeBeginPeriod(1)` and releases
it with `timeEndPeriod(1)` on exit. Each wake targets the next millisecond from the original start.
The host processes up to four overdue ticks per wake. The basic clock skips any excess.
Higher timer resolution may increase power use and does not guarantee timely scheduling.

The paced clock requires at least 8.25 ms between tick timestamps ten processed periods apart.
This models the 480-frame half of the observed SAR ring. The paced clock retains up to ten
pending ticks including the current burst. It defers the rest of that work to subsequent wakes
on the millisecond grid or the earliest allowed window boundary, whichever comes later.
The limit applies to host timestamps; actual client service can be
later. A different ring size or notification count may need a different limit.

Prefer a disposable Windows VM with a snapshot. On a physical system, obtain approval, back up
audio settings and prepare recovery before installing the verified original
[SAR 0.14.0](https://github.com/eiz/SynchronousAudioRouter/releases/tag/v0.14.0).
Neither tool installs or verifies the driver. Check Windows playback, recording and communications
defaults before, during and after the test. On Windows 10 build 19045, publishing the pair caused
Windows to select both test devices for all roles. Close calls and other audio clients first.
If defaults change, restore the original assignments before running the probe. Neither executable
changes them explicitly. A change during the test could route other applications through the pair.
Run as a standard user. In separate terminals, start the host, wait until the test pair appears, then
start the probe while the host is still running:

```powershell
.\build\release\tests\vstc_sar_host.exe --create-test-pair
.\build\release\tests\vstc_sar_probe.exe --verify-test-pair
```

For two simultaneous cables, start the host with `--create-two-test-pairs` or, for the experimental
clock, `--create-two-test-pairs-paced`. Either publishes four
endpoints. Choose one probe below and start it promptly after verifying the defaults. Run only one
host and one probe per session.

| Probe option | Signal per cable | Order |
| --- | --- | --- |
| `--verify-two-test-pairs` | Two 1 s patterns with separate quiet windows | Both orders |
| `--continuous-two-test-pairs` | One uninterrupted 45 s pattern (2,160,000 stereo frames) | Recording first |
| `--compare-queues-two-test-pairs` | Same continuous test, playback queue capped at 30 ms on pair 2 | Recording first |
| `--short-queues-two-test-pairs` | Same continuous test, playback queues capped at 30 and 20 ms | Recording first |

For seven simultaneous cables use `--create-seven-test-pairs-paced` and `--verify-seven-test-pairs`.
This publishes 14 endpoints, including ten more than the two-pair test. Recheck all default roles.
The probe starts recording first and targets 30 ms of playback per cable. Each 45 s pattern goes
quiet for 200 ms starting at its cable number in seconds (1 through 7). The other six signals
remain active. The same polarity, silence and discontinuity checks apply to all 2,160,000 frames.
The host also checks the copied blocks through the end of the signal. Keep the default SAR
buffer request: forcing a 40 ms minimum led to shared playback initialization failing with
`0x887C0054` on Windows 10 build 19045 before the probe could submit audio.

The 45 s tests need about 47 seconds of the host's 60-second lifetime. If setup takes too
long, let the host close and check the defaults. Never skip the default checks to fit the deadline.

For automated supervision, a parent can set `VSTC_SAR_SESSION` to a unique token and create
two manual-reset events named `Local\VstcSar<token>Ready` and `Local\VstcSar<token>Cancel`.
The host opens both before publishing devices and signals Ready after the driver requests complete.
Windows enumeration can lag behind this signal. Wait for all expected active IDs, then verify the
defaults. Signal Cancel on setup or probe failure. The host checks cancellation between pair
creations and during the clock loop; cancellation cannot interrupt a pending driver request.
Both reconnect and long tests require supervision.

### Shared clients on one pair

Run `--create-shared-test-pair` with `--verify-shared-test-pair`. The paced host runs for 15 s
(15,000 ticks). The probe opens two independent shared playback clients and two capture clients
in the same process, all on the first pair. One writer sends a left-only pattern, the other a
right-only pattern, each with a separate quiet window and a 30 ms queue target. Both readers
must receive both 48,000-frame patterns with no gaps or empty playback writes. The two starts
must fall within 100 ms of each other on each reader. Both startup orders are tested.

To test a same-channel mix across two processes, use the same host and a supervisor. With the
`Local\VstcSar<token>` prefix, create four initially unsignaled manual-reset events:
`CaptureFirstLeft`, `CaptureFirstRight`, `PlaybackFirstLeft` and `PlaybackFirstRight`.
After checking defaults, launch two probes together, one with `--verify-shared-left` and one
with `--verify-shared-right`. Each opens one writer and one reader. Once both streams are
running, each signals its event for that order and services the streams with silence while
waiting up to 500 ms for the other process. Only the left process enables the host gate.
Require all three exit codes to be zero and eight 48,000-frame matches across the two logs.

The first process writes A on the left. The second writes B on both channels. Each reader
checks B on the right and recovers A by subtracting right from left. Each recovered signal
must match its own pattern, including its quiet window. Active magnitudes must stay within
four PCM16 units of their rounded mean. This checks summing at low levels with equal channel
gains. It does not measure absolute gain, clipping, exclusive mode or app-specific DSP.

WASAPI playback events wake the two processes. Queue targets for A/B are 30/20 ms when
recording starts first and 20/30 ms in the reverse order. Each process times its own signal
from submission to capture read, including the queue and the wait for the next event.

### Supervised reconnect test

Use `--create-seven-test-pairs-reconnect` and `--verify-seven-test-pairs-reconnect` with the
supervisor above. During the 60 s host lifetime, six pairs carry 45 s patterns. A separate probe
thread checks pair 4 for one second, closes both WASAPI clients, then requests removal. After
the clock thread releases the pair between wakes, a worker closes its SAR control. The probe
waits for both original Windows endpoint IDs to disappear or become `NotPresent` before
requesting recreation. Both IDs must become active again and match the original SAR properties.
The probe checks both IDs every 25 ms and requires 500 ms of consecutive active observations
before opening clients. Each wait times out after 8 s. The final one-second pattern uses the opposite startup order.
Windows can report `Active` before WASAPI activation succeeds. On `AUDCLNT_E_DEVICE_INVALIDATED`
from `Activate` after recreation, the probe closes both clients and retries after 100, 200, 400
and 800 ms at most. Each attempt checks defaults, SAR properties and both original Windows IDs
on the endpoints it actually opens. No retry is allowed once the signal starts.
The host creates session events `Remove4` and `Restore4`; only the probe should signal them.

Check both exit codes, two `Pair 4 PASS` lines, and six uninterrupted 2,160,000-frame matches.
The host reports only the recreated pair's counters for pair 4. A change to Windows defaults
during recreation could interrupt other applications. Check them again after teardown. This
test closes the clients before removing the pair; forced removal with a client still open is untested.

### Supervised 30-minute test

The long test requires separate approval on a working PC. Reserve the audio devices for the
entire test. The supervisor must provide the events above, check all 14 endpoints and default
assignments before starting the probe, and cancel on any failure. Allow at least 31 minutes
for teardown and check all defaults again after the endpoints disappear.

For stress runs, also create `Local\VstcSar<token>Stop` as a manual-reset event, initially
unsignalled. Keep all three events open until both processes exit. For a manual stop during
transfer, signal **Stop** alone. The probe checks the current packets and flushes `PARTIAL`
counts before releasing the gates. The host keeps the devices alive until gate release.
Only the verified prefix counts; samples still queued at shutdown are excluded. Both processes
return 3 for a manual stop without detected errors. The host still returns 1 for a local
mismatch or skipped ticks. A stop already signalled at launch returns 3 before discovery.
Use **Cancel** for failures or if the host fails to exit after the probe. It immediately
tears down the host and may create a discontinuity in a still-running probe.

- Host: `--create-seven-test-pairs-30min`. Requires supervision before opening the driver.
  The paced clock runs for 1,820 seconds including setup and drain. The host stops early if
  the probe fails to enable all gates within 17 seconds of Ready or disconnects prematurely.
  For each pair, the host checks its local 48-frame block after advancing the recording ring
  and signalling notifications. It keeps the first mismatch and lets the probe finish independently.
  The extra check adds CPU work during stress runs. A passing host must match all 86,400,000
  frames on every pair and meet the clock requirements below.
- Probe: `--stress-seven-test-pairs-30min`. Recording first, 30 ms target per cable. Each pair
  generates and verifies 86,400,000 frames incrementally. A different 200 ms silence window
  on each pair repeats every minute. The checker skips initial silence, then stops the run on
  the first wrong frame or a discontinuity starting inside the signal. Truncation fails at the end.
  The first failure reports the zero-based frame, packet flags and size, and a reason: invalid
  packet, discontinuity, signal above the quiet-window threshold, unexpected silence, low level
  on a channel, or wrong polarity. `read_interval_us` measures the time since the preceding
  successful capture packet; `write_age_us` is measured from the latest playback submission.
  Either can be -1 when unavailable. `last_padding` is the frame count just before that write.
  These observations describe client timing and cannot identify the cause of a signal failure.
  The probe keeps two generator checkpoints per pair, no audio or packet history, and no latency
  percentiles. On failure it searches the current packet for a 64-frame stereo match within
  ±100 ms of the expected position. `in_packet_source_offset_frames` is positive for a jump
  forward and negative for a repeat. Zero indicates realignment. No value means insufficient
  evidence (e.g. too few frames left in the packet). A match never turns a failure into a pass.

### Transfer and checks

The host opens a separate control handle under the current user's permissions for each cable.
Each gets its own layout, two endpoints with stable IDs and an independent notification queue.
One clock drives the positions and signals events for 60 seconds (15 for shared clients, 1,820 for stress). The host then
cancels outstanding waits and closes the control handles. Closing each handle removes its two endpoints from the active
list asynchronously. Windows may retain inactive entries.
No registry filter, ASIO host, VST effects or physical devices are used by the tools.
See the [driver protocol](https://github.com/eiz/SynchronousAudioRouter/blob/v0.14.0/driver/docs/behavior.md),
especially sections 5, 6, 9 and appendix A.

The probe selects the unique active playback and recording endpoints by SAR's custom ID property
(`VstcSarTestPlayback`, `VstcSarTestRecording`, suffixes `2` through `7` on later pairs). Before opening
streams it rejects a missing, duplicate or default test device. It never falls back to another
device. The host writes silence until the probe starts all shared-mode streams and holds all
the test mutexes. The probe releases them on exit. An abandoned mutex stops the host.
The probe subscribes to Windows default changes and aborts when it observes a change.
Notification and shutdown are asynchronous; other clients can still use the endpoints.
The short probes start capture first, then repeat with playback first. Each run sends a different
one-second stereo pattern per pair.
Each pattern has a distinct 200 ms silent window (200–400 ms or 600–800 ms). Success requires
48,000 consecutive matching stereo frames: correct polarity and magnitude of at least 8 when
active, magnitude at most 4 during silence, and no WASAPI discontinuity inside the match.
This checks routing and leakage above the threshold during those windows. The two-pair continuous probe
uses distinct patterns without quiet windows and applies the same active-frame and discontinuity
checks to the full 45 seconds. Neither mode measures gain accuracy or long-term stability.
No recording is saved.

Check both exit codes. A zero host exit code requires 60,000 periods (15,000 for shared clients, 1,820,000 for stress), none skipped
or still queued at the cutoff, and joint transfer on every requested pair at least once.
The host groups intervals by transfer state at the end of each interval (`Probe` or `Idle`).
`catch_ups` counts wakes with multiple new periods due. `Peak pending periods` includes deferred
work before applying the cap (ten periods paced, four otherwise). `stalls` counts wakes exceeding
the cap; `skipped` totals the excess periods. Only processed periods advance audio positions.
The longest interval is split into time before arming the timer (including the previous audio work),
arming and waiting, and time after the wait (including event and gate checks), all in microseconds.
Each part includes time the thread was off the CPU. For one or two pairs only the probe checks the signal.
The host accepts only stereo streams and caps catch-up at four periods. Invalid or inactive playback
produces silence; the protocol has no per-frame indicator of a running client's underrun.

### Reading the logs

- For seven pairs, `host_matched` counts consecutive matching frames after leading silence.
  `host_status` reports `complete`, `partial` or the first signal error. If the count exceeds
  the probe's first mismatching index, the host's local block matched through that frame.
  This does not verify when Windows read it. If both fail at the same index, the discrepancy
  was already present in the copied block. A shorter partial result may be inconclusive.
- On a stress error, `device_frame`, `qpc_100ns` and `valid` give the previous/current WASAPI
  capture packet's first-frame position, timestamp and validity. `position_step` compares the
  current start with the previous start plus `previous_frames`. Missing or flagged timestamps
  yield `unknown`. A `continuous` position can still carry repeated audio. These values are
  diagnostic only; the per-channel signal check determines whether the received frames match.
- `one_core_pct` is the host's process CPU time divided by wall time over the full clock run,
  including idle periods, as a percentage of one logical CPU. `peak_working_set_KiB` is the
  host process peak resident memory. These exclude the probe, Windows audio engine and other processes.
  A zero CPU time reading is reported as unavailable. `cpu_cycles` is the raw process cycle count;
  CPU frequency varies, so it cannot reliably be converted to seconds.
- `target_frames` is the playback queue target, bounded by the actual WASAPI capacity. In the
  first comparison, pair 1 fills the buffer and pair 2 queues at most 1,440 frames. In the short
  queue comparison, the targets are 1,440 and 960 frames respectively. The capture
  side is unchanged. Check that the targets actually differ. `padding_before_write` gives the
  minimum and maximum queued frames observed just before writes containing signal. `empty_writes`
  counts those writes starting with zero padding; a zero reading alone cannot prove a dropout.
- `submit_to_read_us` follows the first signal frame of each playback write, from just before
  `ReleaseBuffer` until the probe retrieves its matching capture packet. Successful matches report
  the first, last, median, 95th percentile and maximum in microseconds. These include playback
  padding, Windows processing and probe polling. They describe the test application's delay.
  Even a difference between queue targets cannot isolate SAR latency.
- `boundary_intervals` counts intervals between successive host notification boundaries while both
  streams advance during transfer. Min and max use the host wake timestamp shared by all ticks in
  the same burst. They exclude delivery and client response time.
- `ring_frames` gives the SAR playback/recording ring sizes on the first joint transfer.
  `WASAPI_frames` gives the corresponding client buffer capacities. Divide by 48 for milliseconds
  at 48 kHz. Capacity alone does not tell how much audio was queued.
- The latest 64 `Stall` lines cover intervals crossing more than four new deadlines or losing
  ticks, with absolute times in microseconds and the remaining queue after each wake. A line
  with `skipped=0` shows deferred work and does not increase `stalls`. `target_us` is the
  target wake timestamp. `work`, `arm`, `wait` and `checks` are elapsed microseconds before
  arming, in timer setup, in the wait and between its return and the clock sample. They include
  scheduling delays. For seven pairs, `matched_before_wake` lists each monitor's matched frame
  count before the current burst. A failed monitor keeps its first mismatch index.
  Supervisor cancellation during
  the clock loop, stress startup timeout and early probe disconnection print partial statistics
  and still fail the run. For short runs the probe reports the receipt
  times of packets covering the expected signal, the first unmatched frame on failure (zero-based,
  timestamp 0 if missing), and up to 16 discontinuities per pair and run. The totals are uncapped.
- Both programs use the Windows MSVC steady clock. Compare the host intervals with `received_us`
  from the same run. Receipt time includes buffering and scheduling. A nearby stall is a lead to
  investigate; establishing a cause or measuring end-to-end delay requires additional evidence.
- On a continuous failure after a valid prefix, `quiet_frames` counts consecutive near-silent
  frames from the first mismatch. Every millisecond for up to 100 ms the probe looks for a
  64-frame stereo match within ±100 ms of the expected position. If `aligned_again=1`, a positive
  `source_offset_frames` means the signal jumped forward; negative means it fell behind. Zero
  means alignment resumed on the original timeline. Ignore the offset if no match was found.
  This local estimate never turns a failure into a pass.
