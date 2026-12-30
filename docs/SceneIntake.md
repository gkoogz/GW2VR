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

### Repeat with the new capture clock

The newer scheduling policy closes many gaps on its own. We repeated the
second opportunity test at Native sampling with the same 1,821-square,
80 Hz setup in the private hall. The six runs used the order A B B A A B.
All ran with `fixedpx actors copytime splitguard contactturn surplus phasecapture`.
Only B added `second`. The moving interval is seconds 10 through 26.

| Policy | Stereo pairs/s | Scenes/s | Median scene age | 95th percentile scene age |
|---|---:|---:|---:|---:|
| A, regular | 49.72 | 48.28 | 63.33 ms | 85.67 ms |
| B, second opportunity | 49.94 | 49.46 | 69.67 ms | 95.00 ms |

These are equal-weight means of three takes, including the individual
percentiles. Across the three B intervals the marker started 1,197
captures with no refusals. Most replaced ordinary starts. All 48 trial
seconds also found controls at 10% draw and 10-point pose and adjacent
capture tolerances. On those matches queue time rose from 8.63 to 15.53 ms
and pairs went from 49.67 to 49.83 per second. Keep the second opportunity
off. A higher start count alone would favor a slower response.

`SessionEvidence.py` checks the producer's marker, retry and busy counts
even when the display misses intermediate IDs. A retry in a control is
an error. `IntakeTiming.py` still requires consecutive IDs for its
first-display report. No image parity conclusion follows from these timings.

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

## Separating a missing garment from a rejected pose

The repeat in the Wizard’s Tower (delta31) used the same camera sweep
at 1,821 square per eye and 80 Hz. Seconds 10–26 are counted once per
distinct stereo pair. “Interpolated” means at least one player part
with a blend was submitted to both eyes. “Stops” counts transitions out
of a running blend. A stop can span several more rejected packets.

| Passes | Pairs | Interpolated | Stops | Local Base available / used |
|---|---:|---:|---:|---:|
| Original 1, 6 | 1,062 | 420 | 135 | 0 / 0 |
| Local 2, 5 | 1,086 | 477 | 176 | 420 / 97 |
| Local, HUD scans and gain4 3, 4 | 1,091 | 534 | 130 | 4 / 1 |

Of the local goals, 97 came from a single pass. At matched load only
10 seconds compared the local trial with its controls. The rate of new
scenes was 27.76 and 27.75/s respectively. Just three seconds matched
the combined trial with the original. Keep the restored Base in the
test host pending stronger evidence.

In 859 interrupted blends, the first reported failing draw had 400
bytes and the first reported suspect palette was three transforms at
register six. These two counters could describe different slots. The
next comparison collects both on the specific part blocking the body.

### When a camera turn looks like a joint teleport

The timing host now records the failing slot, the register range of
the inferred palette and bitmasks of transforms that agree between
samples. Delta32 repeated the sweep three times, with localbase only in
the middle take. In 177 interrupted blends of streamed pieces the first
of three supposed joints was actually the calibrated perspective matrix.
The middle transform was stationary. In **all 177** the last transform
moved with the camera. The projection had already been rebased to the
current view. Its affine companion had not. Every false range test
occurred on that last transform. An actor moving between samples and a
different pose using the same slot remain separate failure modes.

The correction in [PoseBlend](../tests/PoseBlend.h) is limited to
streamed geometry where the projection starts this three-transform run.
Require the same layout in both captured endpoints, unchanged middle
matrix data, and agreement of all axes and translation when the previous
affine is expressed in the new camera. Transform the pose actually being
displayed, then run all of the original joint, cloth and cohort checks.
A turn does not authorize jumping to the destination pose. A mismatch
falls back to the normal checks with the coefficients untouched.

The regression reproduces a pan far from the map origin at two register
offsets. It checks mid-blend cloth position, camera agreement, unrelated
uniforms and an immediate reversal. A teleporting vertex, different
basis, different translation, changed local placement and an ambiguous
four-matrix run each have to fail. It failed on the original code before
the change.

Delta33 alternated the old (`oldview`, takes 1, 4 and 6) and corrected
(takes 2, 3 and 5) paths. Takes 3 and 4 additionally enabled localbase.
Each trial was a 30-second 80 Hz simulated headset pan in the same
live scene at 1,821 square. The character stood still. Seconds 10–26
count each rendered pair only once.

The corrected path verified 564 streamed transform updates. Comparing
the old and new test on **the same inputs**, 400 newly passed the joint
test and all 400 passed the subsequent vertex checks. None failed a joint
test they used to pass. The 400 updates were spread across 151 pairs, of
which 131 submitted at least one interpolated player part to both eyes.
A saved draw is not a whole frame, and an unrelated failure can still
stop the rest of the group.

| Actor timing | Old | Camera correction |
|---|---:|---:|
| Distinct pairs | 1,639 | 1,685 |
| At least one submitted player part interpolated | 1,326 | 1,531 |
| Actual blocker has the measured camera pattern | 176 | 0 |
| Pairs with interrupted blends | 249 | 124 |
| Transitions from interpolation to none | 67 | 100 |
| Partial interpolation among submitted parts | 47 | 308 |
| Mixed interpolation inside a clothing cohort | 0 | 0 |
| Split player clothing cohort | 0 | 0 |
| Backward player clock steps | 0 | 0 |
| RMS clock step error (all transitions) | 16.27 ms | 17.79 ms |

The number of comparable streamed pieces was different (922 vs 564).
Mixed interpolation outside clothing rose. The timeline still jumps
when the whole group has to stop, and more transitions can make the
clock error worse. These passes show a targeted correctness fix. They
cannot establish an overall frame rate or comfort win. Recheck other
palettes, especially partially filled transforms, actual usage by the
mesh and the transition out of a rejected pose. Never loosen the joint
limit based on these aggregate counts.

Run `tools/PoseBreakTiming.py` and `tools/PoseArrivalTiming.py` on
the same motion-host `pace-*.tsv` recordings with `actors` enabled.
The comparison above pools squared step errors over adjacent pairs
from each take, excluding steps across take boundaries. The old path,
survey masks and timing controls exist only in the motion host.

Follow-up tests cover a second packet for the same instant with a
slightly different camera, a reversal in mid-blend, and a displayed pose
that still contains earlier unverified object or view motion. The extra
checks and same-instant correction were tested offline after these runs.

## Replaying one clock for the whole player

Run `python -B tools/PlayoutStudy.py --pooled-only <takes...>` separately
for each arm. The study advances a single clock between two real poses,
never beyond the latest sample. A lost link forces the current pose. The
worker clock drives the model. First display time is used only for scoring.
These are retrospective estimates. They cannot establish that every
attachment was eligible before drawing.

| On the 1,685 corrected pairs above | Mean pose age at worker | RMS step error | Steps over 1.5× speed |
|---|---:|---:|---:|
| Actual renderer | 81.84 ms | 17.79 ms | 128 |
| Always show newest | 42.49 ms | 20.79 ms | 295 |
| Require all classified members | 47.79 ms | 18.53 ms | 211 |
| Require only members submitted to both eyes | 52.03 ms | 15.36 ms | 144 |

The last rule would have reduced the old arm's 16.27 ms to 13.00 ms,
but uses the intersection of two lists known only after drawing. It
misses parts visible in just one eye. Even this optimistic result leaves
the worst 195.65 ms error untouched in the corrected arm. Before a live
trial, validate all parts needed by **either** eye, including held rows,
against both endpoints before choosing a time. Verify actual submission
afterwards. No pose scheduling change is enabled by this study.

## Preserve a complete clothing group at a scene boundary

A new scene can arrive while the previous one still supplies the list of
parts to update. A coat may use both skinned and streamed draws. When a
linked sibling was outside the *old* selection, the all-or-none test
correctly dropped the group, even when all its bytes were already present
in the current game draw. Losing a streamed row can then stop the body.

The timing host has two alternatives. `localbase` tries after selection,
and only at the new scene. `sourcebase` tries while the **original**
mapped data from the game are still valid, after normal camera registration.
Every member must be linked in both directions and recorded in the
same draw. There must be a verified skin near the current player and a
previously selected streamed part with matching geometry. An incomplete
group, changed link or exceeded budget leaves the ordinary packet in
place. Newly recovered, previously unselected rows must never reach the
earlier scene. Do not pool rows from different times or use these rows
to vote on the camera.

Delta38 used the same live location and simulated head turns as the
pacing study. Each take had `pan eighty worker fixedpx actors copytime
hudahead hudscan posepool rowpool`. At 1,821 pixels per eye, use
`python -B tools/BodyTiming.py <folder>` on the first display of each
pair in seconds 10–26. Pool the squared step errors within takes only.

| Measure | Ordinary 02/05 | After selection 03/04 | At source 01/06 |
|---|---:|---:|---:|
| New pairs | 1,079 | 1,086 | 1,090 |
| At least one interpolated part submitted to both eyes | 773 | 876 | 896 |
| Stops in interpolation | 182 | 132 | 104 |
| Missing stream veto from unselected sibling | 22 | 0 | 0 |
| Pairs using supplemented destination | 0 | 41 | 456 |
| Split player clothing groups | 0 | 0 | 0 |
| Partly interpolated across all submitted groups | 173 | 155 | 185 |
| RMS clock step error | 23.90 ms | 21.04 ms | 19.14 ms |
| Absolute step errors above 20 ms | 406 | 306 | 257 |
| Median pose age at first display, two takes | 117 / 113 ms | 122 / 123 ms | 125 / 114 ms |

369 of the 456 supplemented destinations had a submitted interpolated
part. There were no backward pose steps. The remaining vetoes often
involve joint motion. Of 160 surveyed joint blockers in the source arm,
143 kept the same palette start and count. Those alone are insufficient
to establish which joints the vertex program actually used.

The 22 diagnosed cases do not explain all 78 fewer stops. Other players
and submitted pieces varied between passes. Of 32 one-second source
windows, only 16 matched the controls by the pacing study's criteria,
15 from the final take. Those 16 averaged 33.28 vs 33.86 fresh pairs/s
and 29.93 vs 29.43 scenes/s. Neither a frame-rate win nor a general
latency win is established. Test the exact joint inputs, the player in
motion, and actual stereo alignment before enabling either path for play.

## Cost of updating a confirmed pose

The same interpolation is used when applying a new pose to the previous
one, writing constants for a draw and rejoining an attachment. The x64
path processes four words at a time using SSE2. It keeps the original
64-byte equality boundary and the exact range test for each word. Packed
colours, flags, infinities and NaN payloads keep the newer bits. No change
to the animation clock, which parts qualify, or how eyes share the pose.

`PoseConstantsTests` compares against the scalar implementation across
unaligned starts, in-place updates, signed zeros, packed words, random
bytes and the numeric cutoffs, with denormal flushing both on and off.
The regular pose suite also checks actual constant buffers on a software
device. The motion host alone accepts `oldmix` to repeat the scalar path.

Run `PoseConstantsTests --cost` in Release. The following values are the
median of five run medians in microseconds per 24 synthetic rows. The
changed fraction applies to 64-byte chunks. Each measurement alternates
the two versions on the same data and includes 16 iterations per sample.
This measures a single operation. The samples do not establish the actual
mix of characters, the rate of new pictures or the size of a frame saving.

| Bytes per row | Changed | Scalar | SSE2 |
|---|---:|---:|---:|
| 400 | 0% | 1.18 | 0.69 |
| 400 | 10% | 2.01 | 0.81 |
| 400 | 50% | 3.38 | 0.92 |
| 400 | 100% | 4.88 | 1.11 |
| 16,656 | 0% | 37.67 | 24.11 |
| 16,656 | 10% | 73.73 | 30.00 |
| 16,656 | 50% | 209.23 | 44.82 |
| 16,656 | 100% | 239.91 | 47.81 |

### Write the final pose once

The old upload copied all the newest rows to a discarded buffer, then
visited the interpolated ones again and overwrote them. Each lane now
supplies its final constants in the first pass. A direct write requires
the exact current packet, scene and bound row. All padding in the
256-byte binding comes from the newest sample. A retained attachment
still takes the normal copy path. Streamed pieces avoid the first
duplicate vertex copy and keep their newest non-position attributes.
The map and unmap order and the two vertex allocations are unchanged.

The test compares the two paths byte for byte, including nonzero padding,
guard bytes, an inactive pose, the streamed coat before and after slot
renumbering and a rejected upload with no vertex destination. The
software device test also runs both animation lanes together.

`PoseBlendTests --upload-cost` uses synthetic poses in ordinary CPU
memory. Both arms use SSE2. For 24 rows of 432 and 16,656 bytes the
median of five run medians changed from 2.92 to 2.12 and from 62.53 to
49.64 microseconds per group. For 128 rows, the corresponding times
were 9.68 to 8.54 and 278.02 to 189.90. The test excludes driver cost
and timing changes in the game. Use `oldupload` in the motion host to
exercise the copy and patch control. Combine it with `oldmix` for the
original scalar implementation.

## Checking the bones that actually drive the mesh

The optional `skinaudit` pass in the motion host follows one blocking
player part per confirmed adoption. It does not use a shader name, item
name or hard-coded bone offset. A strict check of the vertex program must
establish a uint4 input and twelve dynamic CB0 reads, each addressed by a
lane shifted left two bits, plus a register within the same affine
transform. Any write to the address register invalidates the written
lanes. An unknown instruction, branch, ambiguous input, overlap with a
direct constant read or unaccounted access fails the check.

The survey temporarily stages up to 4 MiB of immutable mesh data on a
full scene. It considers all four lanes of every referenced vertex, even
those with zero weight. Only counts, types, register offsets and masks
are written to the local timing table. The aggregate result can identify
a false transition veto. This mode changes staging cost, so its timings
are excluded from the rate comparisons.

Run 41 used the previous source supplement in 01 and 06. At 10–26 s,
61 and 124 joint vetoes were observed. The program passed the address
check in 61 and 121. Complete index sets were available in 58 and 102.
In 45 and 76 the only addressed joint was zero. In 45 and 40 of those,
the old test found the actual palette start at both endpoints and a
stationary first joint. Its 68-inch motion limit was exceeded solely by
unused entries. In other cases the inferred palette started at an
entirely different row. These observations justify testing the real input
range alongside all normal identity, camera and body checks.

## Combined cost check

During the same run, 02 and 05 were the ordinary candidate at 60% and
80 Hz with actor and copy counters. In 03 and 04 we enabled `hudahead
hudscan posepool rowpool layout shade gain4 witnessplain` together. There
was no wait inserted. The same pan matched 22 of 32 one-second windows
at 10–26 s using 10% draw count, 15% tile volume, 10 points of pose
coverage and 5 points of overlap tolerance. Fresh stereo pairs/s changed
from 32.81 to 33.07, game frames/s from 37.84 to 39.47 and scenes/s from
28.25 to 27.77. Median scene age was 111.02 vs 112.02 ms. One control
failed adapter clock calibration, so do not infer queue improvements from
this run. The delivery counts and scene times use the host clock.
This result does not justify shipping the bundle as a frame rate fix.

## Bone indices the draw can actually read

Runs 42–44 used the same moving view in the motion host at 80 Hz, 60%
with the actor and copy counters. All comparisons below score 10–26 s.
There is no player switch. The validation is compiled only into the
instrumented animation path. `checkjoints` tests mesh use of a single
palette slot, `palette` the full proven set up to 32 slots. `tailmask`
also handles the case where both real samples and the displayed sample
share a landmark range but unrelated positions follow the last active
bone.

The draw needs an unambiguous immutable mesh link, fixed layout and
program, a verified four-lane unsigned index source, and the recognized
straight-line set of palette reads. The survey follows every referenced
vertex and all four lanes regardless of weight. The reusable proof
contains only a row, a row bound and an index set. Conflicting proofs
permanently invalidate the linked entry. The producer limits these
additional test reads to 4 MiB. A guard check never reuses a prior
decision about movement. It compares the new pose with the preceding
real pose and the displayed one. No stale or streamed row can use the
exception. Identity, player membership, placement, camera and orientation
checks stay in force.

The first trial with only one bone (03 and 04 against 02 and 05 with
the same source repair) rescued some parts but whole-player stops
changed from 96 to 90, and steps off by over 20 ms went from 248 to 253.
In 30 matched seconds, pairs/s went from 32.45 to 33.41, scenes/s 27.73
to 27.67 and p95 scene age 146 to 151 ms. No reliable delivery gain.

In run 43 the full set with strict rigid transforms and the source
repair (02, 03, 06) cleared 120 of 377 part checks. The common failure
was a verified set of bones 0–2 starting at row 21, where the comparison
also included three unrelated positions. In 39 matched seconds the
ordinary candidate delivered 35.52 pairs/s vs 34.23 with the experiment.
The last two controls had fewer animation stops than the first two
experiments. Comparing only the first control would overstate the gain.

Run 44 kept the same ordering with the verified landmark exception as
well. The exception requires each referenced joint to be within 68 game
units of both samples, even if the overall average would pass. Across
the three experimental windows 284 of 319 part checks passed. Joint
failures surveyed fell from 201 to 15 and unselected sibling reports
from 122 to zero. Whole-player stops fell from 256 to 116, with no
reported split in either group. But the first control had just 20 stops
and the last had 151. Nearby actors changed and only 21 of 48 seconds
matched within the usual tolerances. In these seconds pairs/s went from
36.17 to 35.62, scenes/s from 29.34 to 29.12 and p95 scene age from
131.47 to 144.03 ms. This is promising for character continuity in the
worst intervals, with no evidence of faster stereo rendering. Keep the
proof in the test host pending an identical-input evaluation.

## Cost on identical settings in a private instance

Six live 30-second takes in Hunter's Hearth used one build at 60%,
1,821-square eyes and an 80 Hz simulated display. The character stood
still. The desktop used Native 2560 × 1440 throughout. Controls 1, 4 and
5 enabled both `oldmix` and `oldupload`. All six shared the specialized
[effect search](EffectScatter.md) and the player scheduling rules.

Seconds 10–26 yielded these three-take means. The new timers cover the
worker's CPU time for animation and scene preparation on a new scene.

| Measurement | Two copies and scalar mix | One upload and vector mix |
|---|---:|---:|
| Animation ms | 1.285 | 0.747 |
| Entire preparation ms | 2.289 | 1.754 |
| Idle between completion and next stereo job ms | 2.036 | 2.416 |
| Start-to-start stereo cycle ms | 19.769 | 19.690 |
| Pairs/s | 50.29 | 50.50 |
| New scenes/s | 48.67 | 49.09 |
| Tagged pose advances/s | 44.94 | 44.75 |

The 42% saving in the animation stage held in each adjacent comparison.
It left more time before the next job. All 48 one-second windows matched
on draw count, pose coverage and adjacent capture within 10% or ten
percentage points. Their pairs/s were 50.30 vs 50.57. Display gaps over
1.5 periods, interior ray misses and reported split player groups were
zero. This supports keeping the lower CPU cost. It does not demonstrate a
perceptible improvement or fix animation interruptions.

## Comparing two player histories on one clock

In the timing host use `actors tailmask` plus one of these markers.
Both solvers receive the same real frame object, camera, seat and clock.
Only one writes the buffer used for drawing. The other keeps its own
history, including scene changes. It never renders.

* `sametwin` runs the original rule twice as a control.
* `prooftwin` draws the original and checks the proven bone set in parallel.
* `reversetwin` draws the proven set and checks the original.

`python tools/PoseTwin.py <take-directory>` counts the first display of
each stereo pair. It rejects mismatched source samples, changed group
membership, mixed policies or disagreement in the identical control.
Missing samples interrupt adjacency. A jump means the content timestamp
advanced by over 20 ms more or less than the display deadline advanced.
This detects clock discontinuities. It cannot judge garment shape, and
the extra work makes these runs unsuitable as throughput benchmarks.

### Same input in the hall

Run 65 used the stationary character and turning simulated headset at
60%, 80 Hz and native desktop sampling. Both identical-policy controls
agreed on all 1,594 displayed pairs. The four comparisons alternated
which solver was drawn and matched 3,208 pairs without missing inputs.
The verified set allowed smoothing on 57 additional pairs and removed
it on none. Transitions out of interpolation fell from 195 to 156.
Steps in error by over 20 ms fell from 283 to 216. Mean absolute clock
step error fell from 8.878 to 8.372 ms. Neither history reported a
split, mixed garment or backward step. Real headset inspection and
movement through a crowded scene remain separate checks.

Some vetoes remain even with the mask. A common case has a proven
two-joint set starting at row 19 and an inferred eight-position run
beginning at row 27. Those sets do not intersect. Excluding only the
tail of the inferred run cannot repair this case. The exact-address
test still requires orthogonality of the interpolated transform, which
linear interpolation of valid rotations does not guarantee.

### An on-demand check of immutable player meshes

Run 66 held the input constant within 1,598 control pairs and 3,207
comparison pairs. Neither solver encountered a relevant immutable mesh
rejection. Both stopped 40 times and had 62 timing jumps. This shows why
a low stop count in a fresh launch cannot establish a fix. New arrivals
and streamed clothing can also interrupt a transition.

The player now handles one narrow cause. A shader qualifies only if its
signature and all 12 indirect reads prove a three-row transform with a
four-row stride. Classification reuses the disassembly at shader creation.
A unique immutable mesh must retain its original vertex and index buffers,
layout, draw range, material binding and program through adjacent scenes.
An ambiguous occurrence unlinks the slot. Only a failed player joint test
requests the exact set of indices. Until verified, the normal decision
stands. This does not change which data enters the renderer.

The producer copies at most one requested range per scene, with one
outstanding read on that device and at most 2.25 MiB of lazy staging.
It polls once without waiting, never flushing the context. The consumer
receives a bit set covering **every** index of every referenced vertex,
including zero-weight influences. Unknown layouts, out-of-bounds reads,
indices over 31, missing buffers and device failures cannot enable the
alternative comparison. Cancellation discards the outstanding read.

Only after the placement, ownership, camera and turn checks succeed can
a verified set be used. Both the displayed and prior transforms must be
close to the arriving transform on every addressed joint. Nonfinite,
degenerate, heavily skewed, flipped or large changes fail. Nothing here
substitutes a held pose, forces a new pose, or changes the presentation
clock. No pose from another character can supply the missing data.

`JointReadback` compiles an original skinned shader and tests nonzero
offsets, 16/32-bit indices, rejection, handoff and cancellation on WARP.
`PoseTwin` varies only unused rows of a 16,656-byte buffer. The prior
heuristic stalled on 95 of 95 changes. All 95 went through the new check.
The projection and used joint rows matched the undisturbed history byte
for byte at all 192 display samples. That is a deterministic reproduction,
not a measurement of live frequency.

For a local motion host, use `actors tailmask demandpose` with the twin
markers above. The optional `samplejoint` requests up to four player
draws even during a clean session, without changing solver decisions.
In this mode `adJointEligible`, `adJointReads`, `adJointHits` and
`adJointRejected` count linked, pending, valid and rejected **slots** in
the scene when selected. They are not counts of GPU reads. The player
build omits the probes, the forced samples and the second solver.

### On-demand comparison in the hall

Run 67 alternated which solver supplied the displayed player. In the
two identical-policy controls, the host requested four meshes at startup
to check the handoff and both clocks agreed on all 1,625 pairs. In the
four normal comparisons there were no forced samples. The two histories
received 3,216 matching inputs and made 375 exact comparisons in the
10–26 second turn windows. All 375 passed the transform checks.

| Animation measure | Original | On demand |
| --- | ---: | ---: |
| Pairs with interpolation off | 264 | 107 |
| Transitions into a stop | 182 | 86 |
| Unchanged content times | 203 | 96 |
| Advances differing from the display interval by over 20 ms | 276 | 139 |
| Mean absolute step error | 8.845 ms | 7.671 ms |
| Mean delay behind the newest available pose | 26.099 ms | 28.128 ms |

The new history smoothed 160 additional pairs but lost three. Each loss
occurred on an increase from 24 to 26 player parts and lasted one
delivered pair. Neither solver mixed clothing, went backwards or split
the player group in these windows. Content time is an animation clock,
not a measurement of a moving pixel. The dual-solver test cannot measure
the change in overall GPU throughput. The roughly 2 ms increase in
buffered animation time matters when judging the result in a headset.

A follow-up can keep the verified index set in the resident mesh. Eight
bytes describe the blend attribute offset and the used indices. The
producer writes them. A pending read holds only a weak reference. The
original immutable vertex and index ranges already define the residency
key. A current draw must match that key and the attribute and qualify
independently for its own new shader and binding. The mask cannot make
a draw visible or restore animation after a camera reset. The host
switch `residentjoints` isolates this behavior. `adJointRestored` counts
new bindings that reused a mask since the start of that take.

The next six takes (run 68) removed forced samples. All six compared
the old and on-demand solvers at the same live time. The resident
lookup ran in takes 2, 3 and 6. In 4,845 paired observations there
were 533 exact checks. All passed. Across all takes, 182 pairs kept
smoothing that the old solver had dropped. Three lost it for a single
pair following changes to the player parts. Unchanged content times
fell from 274 to 139 and large step errors fell from 389 to 212.
Mean delay changed from 26.387 to 27.986 ms. There were no backwards
clocks, mixed poses, split groups or missed simulated display steps.

The mesh store supplied 85 masks without another read. Reuse did
occur. The three reuse takes had more than twice as many joint checks
as the others. These comparisons isolate the on-demand rule within
each take but cannot attribute a change in smoothing or FPS to
retaining the two mask words alone.
