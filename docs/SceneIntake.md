# Delivering new game scenes to both eyes

The display can turn an older stereo picture many times without advancing
an animation. Count new game frames, new scenes first presented, and new
stereo pairs separately. For freshness, also time the first appearance of
each scene. All experiments here used the local motion simulator.

## Two opportunities

The game sometimes finishes using one of the two capture slots between
the ordinary frame decision and the first eligible depth draw. The
`second` experiment credits a start at that draw to the right frame and
checks once more for a vacant slot. It requires a settled two-slot capture,
adjacent frames, the ordinary memory check, and single-threaded ordered
surfaces. It respects late deferral, failed camera retries, map transitions,
scanning and the start of a new calibration. Never evict an undisplayed
scene. Recheck the memory budget at the start of each new session.

With `prep`, a private worker can index immutable data during texture
import. The world thread owns the device context and commits the actual
build only after successful import. A rejected import breaks its promise.
An unfinished job prevents another early start. An allocation failure
or failed preparation falls back to the ordinary build. These switches
are private to the measurement host.

## First game comparison

Six 30-second runs in one stationary scene with a moving simulated headset,
1,821 pixels square per eye at 80 Hz. The common renderer used `shade
layout gain4 witnessplain supply`. The active section below spans seconds
10 to 26. Rates are observations per second.

| Run | Additional switches | Game frames | New scenes | Stereo pairs |
|---|---|---:|---:|---:|
| 1 | None | 33.11 | 26.35 | 35.62 |
| 2 | second | 32.15 | 28.90 | 37.91 |
| 3 | second prep | 31.84 | 30.15 | 37.78 |
| 4 | second prep | 34.15 | 31.02 | 37.84 |
| 5 | second | 32.71 | 30.21 | 38.09 |
| 6 | None | 34.03 | 28.52 | 36.90 |

The second chance admitted 83, 123, 97 and 74 starts respectively during
the four enabled intervals. All four completed without a refused start.
The two preparation runs completed 481 and 497 jobs. On average 1.58
and 1.52 ms of preparation overlapped import. Overlap measures time spent
inside another task and is only an upper estimate of the possible saving.

For 17 of the 32 candidate seconds matched to controls by the workload
comparison, new scenes rose from 27.76 to 30.75 per second and new pairs
from 36.60 to 38.14. Across all display samples in those intervals, the
median scene age went from 103.63 to 98.44 ms and the 95th percentile from
149.69 to 133.47 ms. The rate of original game frames fell from 34.33 to
33.49. There were no skipped source or scene IDs in the six active
intervals. The comparison is small and the draws vary. Repeat with a
second independent run and compare preparation separately before making
either behavior the player default.

Use `python tools/IntakeTiming.py <timing files>` for admission, overlap
and first-display age. `tools/CompareSceneTiming.py` includes all sampled
ages. A run must stay in geometry with no failed or missing frames and
unbroken source and scene IDs to qualify for the intake report.

## Controlled follow-up in the player configuration

The revised second attempt only reuses the idle older lane. It checks
the expected owner and sequence, the callback boundary after querying
the graphics context, that no transition intervened, and that the retired
worker has exited. An acknowledgement can no longer redirect this attempt
to a blocking join on the newer lane. Credit for an ordinary marker start
is a separate experiment now. `preplite` prepares opaque constants and
placements alone, leaving late effects until a successful import.

We ran the three variants twice, in reverse order the second time, with
no other experimental changes besides simulation, timing and equal eye
sizes. All six delivered 80 simulated display updates/s. Over seconds
10 to 26, all four candidates together found 473 extra launches. No
active section showed a missing source or scene sequence number. The
two preparation runs finished 490 and 495 jobs and overlapped 0.68 and
0.77 ms of work on average.

| Candidate | Matched s / 32 | Scenes/s | Pairs/s | Median age ms | 95th age ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Reference for second attempt | 21 | 28.33 | 36.81 | 104.10 | 141.73 |
| Second attempt | 21 | 28.95 | 37.19 | 111.17 | 147.84 |
| Reference for both changes | 15 | 28.92 | 37.85 | 101.32 | 138.31 |
| Second attempt and early opaque preparation | 15 | 29.58 | 37.35 | 101.53 | 139.02 |

Reference windows come from the same two control recordings. Workload
matching can reuse a control second. The comparison uses 10% draw count,
15% texture traffic, ten points of pose coverage and five points of
adjacent capture as tolerances. A start at a depth marker can replace
an ordinary start and increase time in the queue. In this sample the
additional attempts alone grew average queue time from 9.63 to 14.48 ms.
There is no repeatable joint improvement yet. Keep the player policy.

## Playout clocks

The recorder's `actors` trial tracks two clocks for the same sequence of
confirmed player poses. The regular clock begins a new blend when the
world worker first sees the pose. [PoseArrival](../tests/PoseArrival.h)
also calculates when it could have started after the previous blend
finished and the new sample was offered. Recovery stops at the last
pair and at 33 ms. A long pause, a future timestamp or a discontinuity
cannot provide credit. Only the regular clock drives skinning.

Use `python tools/PoseArrivalTiming.py <files>` to compare lag and
changes in the content clock between consecutive displayed pairs with
blending active. The estimate omits missed pairs, non-gliding poses and
intervals over 66 ms. Report excluded counts and check for reversals and
speed spikes. These clocks cannot prove visible joint movement.

### What happens when interpolation stops

Use `python tools/PoseBreakTiming.py <files>` on the motion host's
`actors` recordings. A change of `adTick` identifies a distinct stereo
pair. The game post number can change while the worker presents the same
pair again. Using the post number as the denominator gives incorrect rates.
`adJoined` counts interpolated player slots submitted to both eyes. A slot
is a draw input. It is neither a whole character nor proof of visible pixels.

For the four Wizard's Tower runs in delta26, seconds 10–26 included 2,305
distinct pairs. On 808 the player was outside interpolation. We counted
295 interruptions and 250 backwards changes in the animation clock.
Of the interruptions, 163 were a missing previous sample for a 400-byte
row in an update with a cloth group and a link to the previous scene.
The body had advanced to the new pose, while the clock still represented
an unfinished blend. This is a clock error, not evidence that the body
literally animated backwards.

The isolated regression uses a body and two weapons. One weapon turns
too far to match, and the other misses that packet. The next interpolation
must start at the confirmed time and position already shown. Retaining the
missing weapon's old pose lets it rejoin the hand at the same phase. The
second regression makes one coat jump outside the admissible distance.
When the coat is on the player, the entire body must still move together.
When it is on a separate character, that skin must remain attached to its
coat without stopping the player's motion. The test inspects the output
constants and cloth vertices.

Delta27 held the clock correction constant and compared the old grouping
rule (takes 1 and 4, timing-host marker `oldgroups`) with the scoped one
(2 and 3). All four used the 80 Hz simulator, 1821 square per eye,
Fixed Mode and a stationary character during a camera pan. No backwards
content steps were recorded on 2,301 distinct pairs in seconds 10–26.
The previous group rule stopped the player on all 89 unrelated cohort
failures. The new rule let at least one submitted player part continue
on 69 of 77 such pairs. Counts are across changing crowds, so the overall
interpolation shares of 598/1,142 and 778/1,159 cannot be attributed to
the grouping change alone. The 80 Hz presentation rate includes reusing
older pairs. Actual pair rates across seconds 4–30 were 36.17, 37.48,
35.44 and 35.13/s. This test does not demonstrate faster rendering.

## When a new scene drops a coat

The producer creates a Base from rows that the previous scene selected.
The new scene will decide what to draw later. Between those steps the
cohort check can see an unselected sibling, then discard even a linked,
verified garment. The next animation update has no matching prior row.

The `localbase` host trial builds a separate immutable Base after selection.
It uses the resolved constants and vertex data of the same scene. Require a
registered, consistent sample and a skin and streamed piece identified as
one player cohort. Validate every selected member, its layout, topology,
position, byte counts and any rows already in the packet. Recheck all size
limits before reserving storage. Keep unrelated rows and the original
remaps unchanged. The local packet replaces only a reference to that exact
Base in the player lane after publication. A timestamp alone cannot select it.

The first three delta29 passes used a common zoom in the Wizard’s Tower
at 1821 square and 80 Hz, with changing crowds and simulated head turns.
Seconds 10–26 gave these measurements from the initial implementation.

| Pass | Distinct pairs | New local Base available / used as goal | Interrupted blends | RMS animation time step error |
|---|---:|---:|---:|---:|
| Original | 600 | 0 / 0 | 94 | 25.28 ms |
| Local 1 | 588 | 218 / 67 | 46 | 17.05 ms |
| Local 2 | 593 | 68 / 18 | 29 | 15.60 ms |

The original had 60 first missing player streams caused by an unselected
sibling in the same scene. Neither local pass had that case. Other joint
checks still interrupted motion. The zoom changed before the control
repeat, so a second balanced test is needed. These counters measure the
animation clock, not visible motion or a verified change in frame rate.

The next regression test made an unfinished glide change scene and
receive an immediate Update. A group could stop at rebase but leave its
clock and feet behind until after the Update. Align the player as soon
as the group stops. Let independent neighbors continue on their own way.
The test failed before the change and passed afterward.

## Can a single worker fit extra character draws?

`tools/PoseSupplyTiming.py` uses the first repeated display of each
worker pair. Keep only confirmed forward changes to submitted player
inputs in both eyes, outside the projection, without overtaking the
following confirmed pose. Stop the available interval at the earlier
of the repeat's submission and the next worker pair's start. This is
generous because presentation needs time and the GPU can be occupied.

Across all six passes, 1,922 out of 3,539 pairs had a candidate repeat
in the analysis window. Median available time was zero. Just 262 had
3.03 ms available, 175 had five and 58 had ten. Adding a serial actor
render at every repeat would compete with incoming complete pairs.
No extra actor render or image warp is enabled.
