# Starting the next world during GPU execution

This is a motion-host experiment. The player still submits one world at
a time and uses the ordinary completion query. The trial changes neither
eye's resolution, geometry, shader, depth test nor camera. It does change
which pictures get finished in time to show.

## How it works

The world context signals one increasing value after the left eye and
another after the right and its depth stores. The headset and world workers
can each observe the completed value and publish whole pairs. Neither makes
a context call on the other thread. The headset need not wait for the next
world submission to finish before seeing the previous one.

The three shared slots are unchanged. Drawing, submission, display and
retirement are separate ownership states. The second issue needs a free
slot, a finished left eye, another complete scene and a new display request.
A slot reused for a later ticket ignores a late proof of its older contents.
A map retirement cuts off prior work without releasing a texture still in
use. The FIFO holds at most two submission records and no payload pointers.
The player path remains available if setup fails. A device loss sentinel
can never confirm completion.

* `timeline` changes the handoff only.
* `tail` allows one additional ready scene after the normal timing gates.
* `tailready` can use a recent valid measurement to admit a ready scene
  earlier. Admission still requires measured headroom, a stable scene, a
  current local-clock request, valid material startup, no display pressure
  and fixed resolution. Late worker observations suspend the trial.
* `tools/DriverCost.py` reports the entire cycle separately from the subset
  that starts after GPU completion. Observed time is when the worker polls.
  A pair can already have been shown by then. Use actual first presentations
  and long display intervals to judge the result.

## Validation

The CPU tests include cancellation, stale proofs, device loss, a blocked
initialization, lifetime through concurrent close, mode and generation
changes and a bounded recovery. The Windows software-renderer test exercised
eight ordered marks, verified six eye buffers and covered a partial pair,
a skipped ready frame and a reused slot.

Delta22 used GW2 at the Wizard's Tower with a fixed position and simulated
head and desk turns. All six takes were 1,821 square per eye, 80 Hz, 60%.
The same fast HUD and scene intake were active in each arm. Seconds 10–26
are below. Long intervals exceeded 18.75 ms.

| Run | Overlaps / submissions | Cycle ms | Game/s | Scenes/s | Pairs/s | Long intervals | Scene p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Control | 0 / 534 | 29.95 | 38.43 | 30.30 | 33.36 | 1 | 146 |
| Timeline | 0 / 543 | 29.47 | 38.75 | 31.36 | 33.93 | 3 | 138 |
| Tail | 166 / 574 | 27.87 | 38.06 | 30.61 | 35.87 | 14 | 146 |
| Tail ready | 177 / 572 | 27.93 | 37.33 | 30.95 | 35.64 | 7 | 141 |
| Layout sharing and material clocks | 0 / 552 | 28.99 | 37.84 | 30.27 | 34.53 | 3 | 144 |
| Control | 0 / 538 | 29.74 | 37.28 | 29.34 | 33.65 | 4 | 146 |

The moving comparison retained 16 of 32 seconds for the two overlap
arms, using the [same matching thresholds](CollectorTiming.md). Pairs
rose from 34.00 to 35.81/s. Fresh scenes rose from 30.20 to 31.13/s.
Queue time fell from 11.09 to 7.88 ms. Matched draw counts still averaged
858 versus 810. The early arm skipped one source ID in its full moving
window. The two simulated display queues waited for swap-image retirement
69 and 39 times over the full sessions, versus 25 and 15 in the controls.
All submitted display images retired. **Keep overlap experimental.**
Higher throughput does not compensate for the additional missed deadlines.

The fifth take shared 386,081 input declarations with the immutable layout
registry. No detached step-rate edits were needed in that sample. The
nested material sample estimated 0.43 ms/post for block staging and 0.26
ms/post across light, normals and atlas publication, including about 0.13
ms/post inside key release. The measurements sample rare events and cannot
establish a win for either layout sharing or delayed publication.

## GPU thread priority

A second trial kept the same work and changed just the stereo device's
priority. The headset device retained its usual +7. We recorded six
30-second stationary True VR runs on the same character at 60%, 1,821
pixels per eye side, with simulated head and mouse turns at 80 Hz.
The table covers seconds 10 through 26. Waits count delayed display
texture retirements. Long gaps exceed 18.75 ms.

| Take | Pair priority | Waits | Wait ms | Long gaps | Pairs/s | Scenes/s |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | +2 | 2 | 4.44 | 0 | 33.46 | 29.34 |
| 2 | 0 | 15 | 83.03 | 6 | 34.03 | 29.71 |
| 3 | +4 | 6 | 24.23 | 2 | 33.99 | 28.61 |
| 4 | +4 | 8 | 40.56 | 2 | 33.40 | 28.71 |
| 5 | 0 | 7 | 18.95 | 1 | 33.34 | 28.46 |
| 6 | +2 | 3 | 15.51 | 1 | 35.40 | 29.21 |

Take 5 is compromised for a smoothness comparison. In 248 of 1,207
requested changes over 0.1 degrees the displayed desk yaw advanced by
less than 0.02 degrees. The cause could not be inferred from the old
columns. The recorder now reports the turn gate mask at both pair and
display time. Run `python tools/PanGateTiming.py pace-01.tsv pace-02.tsv` on individual
paths to count the reasons. Concurrent flags can overlap. A turn limited
by collision or a held frame may be intentional.

Neither alternative demonstrated a joint gain in throughput and display
delivery. Keep +2 in the player. Priority overrides are test-only.

## Timing the handoff against the display

The motion host reports when both head images have been sent to the
driver. After three consecutive intervals with less than 1.5 ms error
at the same refresh rate, the worker may combine optional handoffs from
2 ms before to 0.75 ms after the expected next submission. The headset
never waits for this. An invalid interval, reset, pressure, unknown
stage or end of eye retains the ordinary handoff. Missing a deadline
restores the normal rules without polling. `slotpair` tries it on the
ordinary boundaries, `slotstage` on grouped stages. `splitlarge` separately
uses larger groups and keeps the handoff after the source replay,
opaque draw, lighting and end of each eye. All modes retain the final
completion marker, HUD and eye-specific transforms.

Run 46 compared these timings in GW2 with a simulated 80 Hz headset,
the same 1,821 square pixels per eye, a stationary player and the same
view motion. All six 10–26 s windows had zero long display gaps or swap
waits. In 02 and 05, the 34 handoffs per pair fell to 26–27. Across 11
matched seconds stereo pairs/s went from 37.55 to 37.37. In 03 and 04
there were about 13 handoffs and CPU time in those calls fell to
4.17–4.36 ms vs 5.02–5.16 ms. Across 15 matched seconds pairs/s went
from 37.18 to 36.47. The selection of seconds has a large effect on
these rates. The first grouped window alone beat the first ordinary one.

## Within-session checks

`crossa` and `crossb` switch between the ordinary and experimental
handoffs every two seconds using opposite ABBA sequences. Each eye pair
takes a single snapshot of that decision. The steady part of each arm
starts 250 ms in and ends just before its two-second boundary. This leaves
four neighboring comparisons per take. Each take also has its own full
display-gap and retirement counts, including transition time. Keep
those separate from the short-window totals. Do not interpret four
comparisons in one scene as four independent game sessions.

Run `python tools/AlternatingTiming.py <directory>` for order, workload,
controls and the subset within 10% draws, 15% texture volume and ten
percentage points of pose coverage. The program rejects changed mode,
missing samples and timing counter resets. Age and gap percentiles in
the summary are averages of the per-window percentiles.

Run 47 used the same setup as 46. Each method had one take of each
order. All eight neighboring comparisons per method are included.
Entries are ordinary / trial. Long gaps exceed 18.75 ms. A swap wait
measures waiting for the driver to retire an earlier display image.

| Group | Pairs/s | Scenes/s | Game/s | Scene p50 ms | Scene p95 ms | Pair gap p95 ms | Long gaps | Swap waits |
|---|---|---|---|---|---|---|---|---|
| Eye | 34.21 / 34.82 | 28.73 / 29.71 | 35.28 / 34.82 | 105 / 101 | 143 / 135 | 39.68 / 37.87 | 0 / 1 | 0 / 4 |
| Large | 34.73 / 35.88 | 28.56 / 29.61 | 35.52 / 34.81 | 104 / 100 | 134 / 136 | 38.46 / 38.10 | 1 / 0 | 2 / 1 |
| Phased stages | 33.62 / 35.18 | 27.93 / 28.56 | 37.15 / 36.32 | 108 / 105 | 144 / 137 | 38.04 / 40.79 | 0 / 0 | 2 / 2 |

Large groups won six of eight pair comparisons and six of the seven
meeting the workload criteria. Phased stages also won six of eight,
but the interval between pictures was less consistent. Through the
full 4–30 s window, both long gaps across six takes are accounted for in
the table, including the one in the ordinary portion of take 02. No
projection failures or missing texture transfers were recorded. There
were no stuck turns during seconds 9.75–25.75. These are simulator
results. Wait for a repeat and an end-to-end check before promotion.

## Preparation during right-eye work

`tailprep` uses the earlier left-eye proof and the bounded flight queue.
The worker starts the next complete scene and allocates its own images.
Before issuing that scene's eye draws, it publishes any completed pair
and rechecks the ticket. If the driver is still busy it can spend at
most two one-millisecond waits on the existing worker event. A late
or stale wake grants no permission to display. Only the fence can do
that. The display never waits here. The experiment retains the original
two-flight limit on a timeout and records how many previous submissions
actually completed before the first new eye draw. `tlOverlap` counts
a preparation begun with the previous pair still in the queue. It does
not imply two sets of eye draws were in flight simultaneously.

Run 48 used six 30 s takes at 1821 px per eye and 80 Hz. Order was
ordinary, preparation, both, both, preparation, ordinary. Both includes
large groups. During seconds 10–26 the previous pair retired before
the next draw on only 74 of 299 early preparations alone and 101 of
389 combined. The worker did not spend measurable time waiting. The
event can already be signalled while GPU retirement is pending.

| Method | Pairs seen/s | Scenes seen/s | GW2/s | Display gaps >18.75 ms | Swap waits | Worker interval ms |
|---|---|---|---|---|---|---|
| Ordinary | 33.56 | 28.91 | 35.46 | 3 | 3 | 29.83 |
| Preparation | 34.75 | 29.50 | 36.61 | 2 | 4 | 28.84 |
| Both | 36.12 | 28.78 | 36.55 | 3 | 11 | 27.66 |

The combined result looks attractive until checking scene arrival.
Across 28 matched seconds scenes fell from 28.96 to 28.51 per second
and the mean of the scene gap p95s grew from 52.65 to 57.07 ms. The
number of stereo draws rose without the same gain in new world data.
Preparation alone had a 6% lighter draw workload after matching. Keep
this experiment in the simulator. Retest large groups by themselves.

## Repeating the large groups against the same turn

Run 49 used six new 60%, 80 Hz takes. In order the trial was first,
second, second, first, first and second. In each consecutive pair
of takes the same part of the scripted turn is in opposite arms. Use
`python tools/ReversalTiming.py <take01> <take02> ...` on the pace files
in order. Each matched block keeps **both** comparisons within a
four-second stretch or neither. The thresholds from AlternatingTiming
apply to each direction separately. This retains six of twelve blocks.
Each age and gap p95 is the mean of the window p95s.

| Subset | Pairs/s | Scenes/s | Game/s | Age p50 ms | Age p95 ms | Pair gap p95 ms | Scene gap p95 ms |
|---|---|---|---|---|---|---|---|
| All | 35.71 / 36.28 | 28.72 / 29.75 | 35.12 / 35.51 | 102.94 / 99.48 | 148.09 / 130.58 | 39.26 / 38.54 | 57.47 / 55.50 |
| Close | 35.43 / 36.17 | 28.68 / 29.98 | 36.29 / 35.69 | 103.71 / 100.25 | 140.92 / 128.67 | 40.56 / 37.89 | 55.10 / 52.88 |

The three successive two-take differences were +0.49, +0.78 and +0.44
pairs/s. Only 12 of the 24 individual short comparisons won. Handoffs
dropped from 34.04 to 6.82 per pair, time in those calls from 5.19 to
3.75 ms and full worker period from 28.11 to 27.64 ms. There were three
swap waits on control and five on trial. Take 02 included a 24.12 ms
display interval, during trial, soon after a smaller wait. One ordinary
21.23 ms gap fell outside the scored turn. There were no missing display
projections or transfer failures.

## Require consistent display timing

Run 50 added the display warmup to the large groups. This version
requires 32 consecutive on-time intervals in the same generation,
complete GPU timestamps and no display pressure. Both eyes must fit
2048 per side and the period must be 10–17 ms. It tests both the host
submission intervals and the predicted display clock. No work crosses
a shot or a device, and it never changes requested resolution. The
original handoffs resume during an interrupted pair.

In six further takes at the same spot and settings (reversed starting
order) the differences in successive pairs of takes were +0.53, +0.72
and +1.44 pairs/s. Across all scored windows pairs/s went from 37.01 to
37.91, scenes/s from 30.17 to 30.69, game frames/s from 36.79 to 37.21.
First-display median source age fell from 84.73 to 83.02 ms. Pair age
p95 went from 56.14 to 54.08 ms and scene gap p95 from 54.10 to 54.94
ms. Five balanced matched blocks gave 36.97 to 37.81 pairs/s, 30.75 to
31.32 scenes/s. Sixty pairs returned to the original schedule. There
were six interior samples per arm and no stuck turns.

Swap waits rose from one to five. The 20.18 ms display gap in take 03
was on trial. One display submission started on the GPU 30.57 ms after
it was issued and ran for 0.68 ms. Its successor waited 19.86 ms to
start. A fresh world pair and several desktop frames were issued in
the meantime. Driver timestamps cannot attribute the delay to a single
draw. Detecting a missed deadline after the fact leaves a chance to
reduce this backlog sooner.

### An outstanding display picture

In run 51 the worker reverted to ordinary handoffs for four good display
ticks after seeing a second pending display completion query. The query
was already being polled before waiting for the next refresh. Scored
takes 02–05 used the same sweep and alternating method. The two
differences were +0.73 and −0.18 pairs/s. Overall delivery went from
34.70 to 34.98 pairs/s, 28.94 to 29.41 scenes/s and 37.58 to 37.56
game frames/s. Each arm had one long display gap. Scene age p95 fell
from 139.76 to 138.02 ms, but pair gap p95 rose from 38.76 to 39.89 ms.
251 trial pairs used the fallback, with 14.02 handoffs per pair on
average. Only three of eight blocks matched the workload tolerances.

For the trial gap in take 02 the most delayed display submission waited
32.62 ms before 0.43 ms of GPU work. The world pair in that interval
had finished CPU issue before the next display picture was even issued.
Reacting after the second submission cannot change those queued commands.

Using only calibrated samples inside the same scored intervals,
from CPU issue of the first timestamp to the last GPU stamp, a repeat
averaged 17.37 / 16.22 ms. A new scene averaged 25.99 / 25.82 ms. The
display pass averaged 3.86 / 4.30 ms with p99 of 16.88 / 17.88 ms.
Most of the lost time was before the first display GPU stamp.

### Testing the same path in a quiet instance

In the busier open map, six Orbit trials at 80 Hz gave 34.33 → 34.66
fresh pairs/s and 27.82 → 28.47 distinct scenes/s. The p95 age of the
displayed scene changed from 143.48 to 138.43 ms. Each opposite-order
comparison was positive (+0.60, +0.03 and +0.36 pairs/s). Only eight
of the twelve blocks passed the additional workload match. Two intervals
exceeded 1.5 display periods in the six full 4–30 s windows, including
intervals omitted by crossover scoring. The central windows alone cannot
certify comfortable display timing.

A separate series used Fixed Mode at the entrance of a private instance.
The arm was shortened by geometry there. All twelve blocks passed the
workload match. In the scored slots the reference and guarded groups
gave 42.88 and 43.17 fresh pairs/s, 38.66 and 39.13 scenes/s, p95 scene
age 96.29 and 88.61 ms, and 34.50 and 8.32 submissions per pair.
No long display intervals were observed in the six settled windows.
This does not isolate a difference between maps or between camera modes.

More importantly, in all 7,200 presentation samples at 10–25 s the
obstruction rule stopped the turn adjustment between completed pairs.
Do not use this position to claim smooth steering on an unobstructed
path. Report it separately as the contact case.

### Keeping private-instance measurements separate

The optional motion-host file `target-map.txt` accepts one positive
decimal map ID. Prepare it before launch. A stale link, an unknown map
or a different map resets warmup. Use `wait-position` to hold the first
trial at the destination while an operator positions the character.
The simulator logs horizontal displacement only. Rename the marker to
`at-position` to begin the normal warmup. The operator controls the
character throughout. Each subsequent trial still requires its own
fresh request. Verify each timing start in the log against the intended
map. Retain the binary hash, revision, configuration and exact marker
list for each series. GW2VR.log can contain older sessions.

### Separating a held turn from a slow pair

Moving about 10 m along the open floor used the same Fixed Mode,
60% (1821 × 1821 per eye), 80 Hz and six opposite-order trials.
All twelve matched blocks qualified. The reference and guarded groups
delivered 42.93 and 43.31 new stereo pairs/s, 39.14 and 39.47 distinct
scenes/s and p95 scene ages of 90.62 and 87.94 ms during the scored turns.
These are small gains. Compare against the same position and interval.

The full settled range, 4–30 s, revealed a separate problem. Of 8,025
requested turning steps at the entrance, 3,737 showed almost no change.
On the open floor it was 0 of 8,035. The display was submitting at
80 Hz in both places. The wall rule disabled late steering whenever a
collision shortened the camera arm, even with clear space to either
side. The user would see one heading repeated until the next pair.

The repeat at the entrance used the same binary (258f310) and the
same handoff schedule on every take. Only takes 02, 03 and 06 added
`contactturn`. A moving step requests over 0.1° on the simulated
mouse curve. An effective hold moves less than 0.02° in that step.
These are submitted headings from live GW2 and a simulated headset,
with a stationary character. No hardware mouse or headset was measured.

| Full settled intervals | Old wall rule | Limited turn |
|---|---:|---:|
| Held / moving steps | 1,866 / 4,008 | 0 / 4,014 |
| Mean absolute angular step error | 0.720° | 0.015° |
| Fresh stereo pairs/s | 42.34 | 42.44 |
| Distinct scenes/s | 31.55 | 31.55 |
| Display intervals over 18.75 ms | 0 | 0 |
| Interior rays outside the wide view | 0 | 0 |
| Distant rays outside, both eyes | 204 | 2,561 |

The last row measures directional coverage on two 32 × 32 grids.
About 0.020% fell outside with the change, compared with about 0.022%
on the open floor. All misses were in the outer two grid rows or columns.
The grid cannot tell whether black pixels, occlusion or physical lens
masks were visible. Some individual turn errors remain. Verify sharp
corners, fast turns, mouse aiming, movement, and large leans in a real
headset. A reduction in repeated headings is independent of render rate.

The player candidate keeps the shortened seat, uses the existing
65 × 65 depth points and bounds the sweep of the arm between samples.
A point at radius R moving through at most angle a in radians moves at
most R a laterally and R a² / 2 inwards. Allow for the latter and the
eye offsets, then limit lateral motion against each measured point.
The render and display share one limit. The probe is sparse and cannot
certify unseen geometry. Expired evidence, a large camera change, or
insufficient clearance restores the previous hold. A subsequent check
also protects leans beyond 40 cm in game space at both stages. Physical
head tracking remains active. The motion host keeps the old wall
behavior as its control unless the take requests `contactturn`.

For a locally saved receipt, run `python -B tools/SessionEvidence.py
<directory>` on the session directory. It verifies the log boundary,
map, run order, markers, settled duration and timing files. Hashes bind
the evidence to the local build receipt. Keep the logs and receipts
private.

## Scheduling complete work in a quiet scene

The single-pair path had two avoidable delays. It sampled GPU time for
one pair in four, and a builder that had already finished could still
wait for the ordinary deadline on the other three. The game also tested
a 60 Hz capture limit only on whole game frames. For example, if a game
frame arrived just before the deadline, the next chance could be almost
a full game frame late. Starting each deadline from that late frame
discarded the elapsed fraction every time.

* `FreshPace` can use the measured cost for up to three intervening
  scheduling decisions. It expires 180 ms after issue, even when the GPU
  result comes back late. Early work still needs a completed packet, a
  healthy display, spare source frames and the existing GPU allowance.
  Only one stereo pair may be in flight.
* `SourceRate` measures at least 12 pairs over at least 360 ms.
  Opening needs 1.40 game posts per pair and 74% of refresh. Staying
  open needs 1.16 and 66%. Cuts, a source stall or a change in refresh
  or generation invalidate the history. Replaying the recorded supply
  with `tools/SourceRateReplay.py` admitted zero of 5,387 observations
  in six earlier busy-map traces. This is a retrospective check on the
  decision rule. A live test can change source supply.
* `CaptureDeadline` carries at most 45% of one late interval into the
  next deadline. No backlog accumulates. The 60 Hz long-run limit
  remains in force. A healthy two-second game window needs at least
  58 posts/s to start and 54 to continue, with at least 38 pairs and
  no 50 ms game gap. Both changes target 10–17 ms headset periods and
  world eyes up to 2048 pixels per side.

The motion host isolates the two controls with `surplus` and
`phasecapture`. An initial three-way comparison found that early work
alone increased pair rate but barely changed the rate of new displayed
scenes. Use both counters to distinguish a new camera or pose on old
geometry from a new scene.

### Live comparison

Six takes in one private home session used the same executable, Fixed
Mode, 1821 × 1821 per eye, 80 Hz simulated head motion, stationary
character and open floor. The control disabled both timing changes.
The test enabled both. Order was ABBAAB. `SessionEvidence.py` checks
the recorded settings against the requested ones. Values below are
three-take means in seconds 10–26 during turns. Percentiles are computed
per take before averaging.

| Measurement | Control | Both changes |
|---|---:|---:|
| Fresh stereo pairs/s | 43.21 | 50.33 |
| Distinct scenes displayed/s | 39.44 | 49.18 |
| Game source serial advances/s | 71.72 | 66.64 |
| Tagged player pose advances/s | 40.65 | 44.60 |
| 95th percentile gap between new scenes, ms | 50.00 | 29.65 |
| 95th percentile scene age, ms | 88.68 | 86.33 |
| 95th percentile pair age, ms | 42.96 | 40.76 |
| Idle after GPU completion, ms | 5.57 | 1.91 |

Over the longer 4–30 s interval, fresh pairs rose from 42.70 to 48.75/s
and distinct scenes from 32.67 to 39.72/s. No display interval exceeded
1.5 refresh periods. The far-ray check found zero interior misses in
both arms. It cannot judge shading, transparency or perceived smoothness.
In 42 of 48 matched one-second turn windows, draw counts averaged 451.61
and 450.77 and logical payloads averaged 39.43 and 39.41 MiB. The queue
wait increased from 6.55 to 8.89 ms. Faster stereo consumes some of the
game's headroom.

Five of 4,489 turn pairs lacked the joined player-pose timestamp. All
five still had actor inputs submitted in both eyes. The longest gap
between tagged poses was 137.3 ms. There were no recorded split groups
or backwards scene IDs. One intermediate ID was skipped in the control
and eleven in the test. Check brief effects, player motion and held
controls on a physical headset before extrapolating these results to
combat. This experiment does not establish a rate on larger eye targets.

### Testing a less restrictive source threshold

A second comparison at `75aefb3` kept both improvements on. The timing
host's `highsupply` variant reduced the opening and holding thresholds
from 1.40 and 1.16 to 1.30 and 1.05 posts per pair only when game posts
reached 75% of display refresh. One pair was still allowed on the GPU.
Replaying two earlier busy-map recordings opened neither policy in
10,650 observations. The quiet scene did exercise the difference.

Six 30-second takes used the same ABBAAB order, room, simulated 80 Hz
head turns, 1821-square eyes and native 2560 × 1440 game source. The
columns below are means of the three runs per condition, with each
percentile calculated within a run. The character stood still.

| Seconds 10–26 | Current player rule | Lower thresholds |
|---|---:|---:|
| Fresh stereo pairs/s | 49.95 | 50.62 |
| Distinct scenes displayed/s | 48.11 | 48.85 |
| Game source serial advances/s | 65.82 | 64.68 |
| Tagged player pose advances/s | 44.86 | 45.11 |
| 95th percentile gap between new scenes, ms | 33.52 | 34.17 |
| 95th percentile scene age, ms | 86.33 | 85.00 |
| Displayed scene ID discontinuities, total | 4 | 12 |

Matching consecutive test and control takes (2/1, 3/4, 6/5) with
`CompareSceneTiming.py` kept 46 of 48 one-second windows. The limits
were 10% for draw count and ten percentage points each for pose coverage
and adjacent capture. Fresh pairs went from 50.09 to 50.53/s, and new
scenes from 48.68 to 48.90/s. Over seconds 4–30, the mean of the scene
age percentiles increased from 95.35 to 96.67 ms. All six runs passed
the display interval, interior ray and split actor checks. Those checks
cannot show whether skipping an intermediate scene hid a brief effect.

Keep the current player rule. The extra scene rate was small, with
more skipped IDs, lower game supply and no consistent improvement in
the longest waits. The variant remains confined to the timing host.

### Time between GPU completion and the next stereo pair

At `6106f45`, the diagnostic host kept the same low-load instance,
80 Hz simulated headset, 1,821-square eyes and native 2,560 × 1,440
game image. The player permits a ready scene after 1.25 refreshes
when the other limits allow it. The `shortfloor` test tried one
refresh under the same conditions. All six 30-second turns used
`pan eighty worker fixedpx actors copytime splitguard contactturn
surplus phasecapture tailmask demandpose residentjoints`. Only 02, 03
and 06 used the shorter interval.

All 48 one-second windows in seconds 10–26 matched in
[`CompareSceneTiming.py`](../tools/CompareSceneTiming.py). The first
four rows below use its window estimates. Tagged poses use three
whole-take rates per condition over the same interval.

| Metric | Regular | Shorter |
|---|---:|---:|
| Fresh stereo pairs/s | 49.89 | 50.04 |
| Distinct scenes/s | 48.43 | 48.74 |
| 95th percentile scene age, ms | 84.33 | 84.38 |
| 95th percentile gap between new scenes, ms | 31.26 | 29.60 |
| Tagged player pose advances/s | 45.13 | 43.91 |
| Skipped scene identifiers, total | 10 | 10 |

[`SceneDelivery.py`](../tools/SceneDelivery.py) joins the first
display of each pair with its actual source, builder and worker
timestamps. It excludes 29 discontinuities between 4,773 usable
intervals. It charges any overlapping wait to the earliest allowed
start first, then to a pending scene until the ordinary deadline
permits a redraw. The builder time is a lower bound on readiness
because a future can become ready slightly after the final stamp.
Numbers below are means in milliseconds.

| Pair timing | Regular | Shorter |
|---|---:|---:|
| Complete to next start | 2.70 | 2.22 |
| Of that, waiting for earliest start | 2.04 | 1.62 |
| Of that, pending scene or redraw | 0.25 | 0.32 |
| Of that, remaining time | 0.41 | 0.29 |
| Start to start | 19.91 | 19.80 |
| New scene built before preceding GPU completion | 3.77 | 3.98 |

1,449 of 2,389 trial intervals had an earlier opportunity. Much of
the recovered time moved into GPU queueing and rendering. No missed
refreshes, backwards scenes, split player groups or missing interior
rays were recorded. Keep the regular floor. A gain of 0.15 pairs/s
with fewer tagged pose advances does not justify changing the pacing
policy. These stationary tests do not establish performance in combat.

## When the worker catches up to the game

An earlier start was normally offered only with 1.40 game posts per
pair at entry and 1.16 to stay enabled. A faster pair can trip that
guard even if GW2 is still providing an update for every pair.
The `sustained` comparison also accepts a supply of at least 58 posts/s
to enter and 54 to stay active, with **at least one post per pair**.
Both paths require the same share of the refresh rate (74% to enter,
66% to stay), the same GPU timing proof, a healthy display, a finished
packet and a free worker. They keep the 1.25-refresh minimum for early
starts. Source changes, missed refreshes and stale timing invalidate
the early opportunity.

Six new 30-second ABBAAB takes repeated the turn in Hunter's Hearth at
80 Hz and 1,821 pixels per eye dimension. Both sides used [parallel
lighting](LightingStorage.md). Only B used the additional supply check.
All 48 scored one-second windows matched in seconds 10–26.

| Metric | Earlier guard | Also accept sustained supply |
|---|---:|---:|
| Fresh stereo pairs/s | 48.67 | 52.77 |
| Distinct scenes/s | 47.89 | 51.27 |
| Mean of median scene ages, ms | 61.29 | 54.11 |
| Mean of 95th percentile scene ages, ms | 81.86 | 75.30 |
| Mean of 95th percentile new scene gaps, ms | 32.10 | 29.95 |
| Tagged pose advances/s | 43.70 | 46.77 |
| Mean game posts/s | 60.87 | 59.54 |
| Mean time from completion to next start, ms | 5.09 | 3.86 |
| Early opportunities offered, total | 716 | 1,472 |
| Skipped scene IDs, total | 5 | 13 |

The first five rows use matched seconds. Rates and waits below them
use three whole turns per side. The offer counts use differences of
the first and last observed counters. A separate check of adjacent
displayed pairs found 1,038 of 2,329 control starts and 429 of 2,512
trial starts had only the ordinary deadline. On new scenes the part
of the gate after GPU completion, builder completion and arrival of
the request fell from 2.45 to 1.40 ms. This overlap is an upper bound.
The builder stamp can precede publication of the result to the worker.

Every gap of two in scene IDs corresponded to two distinct fresh GPU
jobs. In the 13 trial cases their last GPU stamps fell 9.09–12.78 ms
apart. The next display used the newer result. The game and renderer
had supplied both. Forcing an older ready result to appear first
would add latency. The 80 Hz simulator recorded no missed refreshes,
long display gaps, interior ray misses, reversed scenes or split actor
groups. This test did not inspect one-frame effects. Check the two
changes together against the ordinary player path before adoption.

## Head turns and unfinished builds

During turn reversal the previous 250 ms pause before reducing
scenery updates was too short. Six repeated turns showed deferrals
near 19 seconds. In comparison 75 the two original turns had 27 such
deferrals in total. Four turns with a 500 ms pause had none, as did
six more in comparison 76. The player now waits for 500 ms of quiet
before slowing scenery updates. This does not block input or add
a fixed delay to a scene.

We also tested letting the stereo worker briefly wait for a scene
that had already uploaded. A first 5 ms limit reduced long holds in
sets 75 and 76 but lost some pose updates in the repeat. Set 79 used
the most recently completed build to predict which of these waits
might fit before a fixed deadline. The arms ran in BACCAB order at
80 Hz and 1,821 pixels per eye dimension. Only the worker could wait.

| Turn result | Ordinary A | Up to 5 ms B | Up to 7 ms C |
|---|---:|---:|---:|
| New scene on a granted wait | n/a | 23 of 24 | 30 of 30 |
| Observed redraws | 27 | 16 | 9 |
| Three or more refreshes with one scene | 51 | 43 | 36 |
| Four or more | 10 | 11 | 7 |
| Distinct scenes/s | 53.35 | 53.58 | 53.13 |
| Median displayed age, ms | 55.38 | 55.22 | 54.27 |
| 95th percentile displayed age, ms | 73.52 | 74.33 | 74.03 |

Counts cover two turns per arm. Rates and age use 32 out of 32
matched seconds, averaging one-second statistics. Neither trial
consistently improved scene delivery or the older frames. Both
worker waits remain confined to the test host.

## Refresh rate and ready scenes

When the game supplies at least one frame for each stereo render, the
sustained policy can qualify on the 60 Hz scene clock. At 90 Hz, requiring
74% of display refreshes still required 66.6 game posts/s to enter. At
80 Hz this threshold is 59.2/s. The player now uses the clock comparison
when 74% would exceed 60/s and the display period is supported. This
preserves the measured 80 Hz behavior. In the faster range the initial
requirement is 58 posts/s and the continuing requirement is the lower
of 54 posts/s and 66% of refreshes. The GPU budget, stale request check,
minimum sample count, handoff checks and display health protections
still apply. A test-only option for fewer samples at 60 Hz stays out.

Comparison 80 used 90 Hz simulated turns with the 1,821 × 1,821 eye
size, native 2,560 × 1,440 game source, parallel lighting and the
500 ms scenery rule. The order was BAABBA and all 48 scored seconds
matched. A used the sustained rule. B used the new refresh rule.

| Seconds 10 to 26 | A | B |
|---|---:|---:|
| Fresh stereo pairs/s | 54.39 | 55.07 |
| Distinct scenes/s | 51.95 | 52.56 |
| Mean of median displayed scene ages, ms | 57.34 | 55.34 |
| Mean of 95th percentile displayed scene ages, ms | 77.42 | 74.68 |
| Mean of median ages at first submission, ms | 54.48 | 52.86 |
| Mean of 95th percentile ages at first submission, ms | 69.92 | 68.43 |
| Observed redraws | 118 | 121 |
| Four or more refreshes with one scene | 44 | 45 |

The first four rows average matched one-second statistics. The next
two average one result per turn for complete scene intervals. The
last two are totals. The rates overlap across runs. The useful
difference is slightly earlier delivery. Long holds remain an issue.
No display gaps over 1.5 periods, missed refreshes, scene rewinds,
interior ray misses or split actor groups were recorded. No real
headset was measured. At full resolution the lighting pass may consume
the available time before this scheduling rule can start extra work.

For the next 90 Hz comparison, check repeats against the time remaining
on the following scene. Of 239 observed redraws, 225 began during the
build of the next visible scene. Several of those scenes could finish
within one short wait. The 80 Hz experiment above is a reason to test
older frames, pose continuity and input response before adopting a wait.
