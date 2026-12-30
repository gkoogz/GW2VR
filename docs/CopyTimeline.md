# How much GPU time goes into collecting constants?

In the test host, add `copytime-NN` to a numbered worker run. Use
`doublecb-NN` instead for a deliberately redundant command after every
successful constant-page copy. Each replica goes into an independent
staging buffer with the same description and offset. It is never mapped,
bound or passed to the renderer. Standalone fallback copies are counted
separately and left alone. The trial never changes what Map returns to GW2.
The released player has neither the recorder nor the extra copies.

`tools/CopyTiming.py copytime-01.tsv ...` requires the matching pace files.
Each extended recording reserves 3 MiB of local timing data. Analysis uses
seconds 10–26. Each picture is tagged by its actual full-scene vertex
work or, without that, by animation sampling. A picture in the second
group can still gather preliminary surface normals for a possible
late start. The player and display continue normally.

Subtract the union of the stereo worker and display spans from each
game picture's GPU interval. GPU timestamps measure elapsed time.
Scheduling and waiting inside a span can inflate a measurement. Concurrent
work counts toward VR first. The three columns must not be added together.
A missing channel, incomplete replica, timing gap, mixed trial, file
overflow or inconsistent clock origins invalidate comparison.

## Six stationary passes in the Wizard’s Tower

Fixed Mode with simulated 80 Hz head turns at 1821 square per eye. The
camera distance changed between passes 3 and 4. Passes 4–6 used the same
15.198 m target and original animation route.

| Pass | Page commands | Full pictures | Full median ms | Other median ms | Game ms/s | VR ms/s | New pairs/s |
|---|---|---:|---:|---:|---:|---:|---:|
| 4 | Regular | 461 | 6.580 | 4.891 | 224.1 | 738.6 | 35.97 |
| 5 | Twice | 484 | 7.289 | 5.501 | 247.7 | 716.5 | 37.24 |
| 6 | Regular | 461 | 6.683 | 4.700 | 231.3 | 732.2 | 36.72 |

The 1,360,139 extra copies raised the full-picture median by 0.66 ms
against the midpoint of the controls. There was no corresponding
decrease in stereo throughput. The scene included other players and
the workload varied. This bounds expectations for this particular
experiment. It cannot measure the exact cost of removing the first
copy or predict a different map.

Across all six passes there were 8,235,546 original page copies. The
census of normal, world vertex and material inputs covered 8,072,109.
Zero of those inputs were immutable and none aliased another observed
binding in the same draw. The remaining 163,437 copies came from the
animation observer. Seeing a dynamic buffer again at the next draw
does not establish that its contents are unchanged.

The larger opportunity in this session was the stereo worker, whose
spans alone covered 697–726 ms per second. Keep the original transfer
semantics. This result gives no reason to intercept the game's writes.

## When do the stereo commands run?

Use `copytime` with `fixedpx`, `worker`, a numbered pan and an 80 Hz
simulated display. The extended ledger puts CPU issue and final timestamp
submission alongside the original GPU span. Use `tools/QueueTiming.py`
with the new files. It checks the adapter clock calibration and records
the mean duration of each queue's spans. The first timestamp follows
preparation on the world worker. A fresh pair advances the source picture
sequence. A repeat draws from that same sequence with updated poses.

To separate the streams, add either `pace53-NN` or `pace81-NN` to a
simulator run. Seconds 6–27 include a bounded delay after the game
context's end stamp and a flush. No sleep is applied to either VR thread.
An alternative `captureonly` run clears the eyes after the first 60
pairs. This still pays for capturing and preparing scenes and serving a
display. All three modes are unusable for play and absent from the player.

Stationary, same scene as above, 1,821 square per eye. Six passes in
sequence. Seconds 10–26. Counts and means come from the stamped work,
before the display chooses a pair.

| Pass | Pacing | GW2/s | New pairs/s | Fresh/s | Fresh mean ms | Repeat mean ms | Display wait p90 ms |
|---|---|---:|---:|---:|---:|---:|---:|
| 1 | Ordinary | 32.5 | 36.0 | 24.2 | 21.55 | 15.67 | 6.91 |
| 2 | 53 ms | 19.0 | 41.7 | 15.4 | 14.25 | 12.14 | 3.74 |
| 3 | 81 ms | 12.4 | 16.8 | 9.8 | 28.05 | 18.12 | 26.17 |
| 4 | Empty eyes | 38.6 | 43.4 clear | — | — | — | 1.57 |
| 5 | 81 ms | 12.4 | 15.3 | 10.4 | 29.29 | 20.07 | 24.21 |
| 6 | Ordinary | 35.5 | 36.0 | 29.6 | 21.33 | 15.62 | 7.93 |

In pass 2, 134 fresh pairs had zero overlap with the stamped game
interval. These averaged 11.74 ms with 6.38 ms from the CPU starting
the first stamp to finishing the last. The 20 fresh pairs overlapping
the game for at least 90% of their interval averaged 18.29 ms with
6.68 ms issuing. The corresponding 170 and 148 repeats averaged 9.17 and
14.39 ms. The display continued in all cases. Work preceding the first
shadow map or after PostRender is outside the game interval.

The first and final controls had only 7 and 8 non-overlapping fresh
pairs. Weighting the two controls equally, a typical fresh span was
21.44 ms. Removing stereo replay entirely still left 25.03 ms issuing
each full game picture in pass 4. A short span can result from a cheap
scene, and also has a better chance of fitting between game submissions.
These conditional means cannot establish a context-switch cost. GPU clock
changes, driver batching and changes in CPU availability remain possible.

Reject slower game pacing. Even the best display result reduced fresh
scene supply. Both 81 ms passes had 90th percentile display waits above
24 ms and visible-pair rates below the controls. Retain independent
measurements of issue time, display delays and new scenes for scheduling
changes. A faster pair alone cannot validate the change.

## How close should the game run to the scene rate?

Two stationary live comparisons in the Wizard’s Tower used simulated
head turns, Fixed Mode, 1,821 pixels square per eye and 80 Hz. Each
recording lasted 30 seconds. The counters below cover seconds 10–26.
The simulator issues a flush after the game stamp. During a pacing
trial only, it then yields any time left until the next target post.
The player DLL keeps its ordinary scheduling.

| Run | Trial | Matched seconds | New pairs/s | New scenes/s | Pair age p50 ms | Scene age p50 ms | Scene gap p95 ms |
|---|---|---:|---:|---:|---:|---:|---:|
| 36 | Same features, ordinary | 15 | 33.87 | 28.91 | 43.98 | 107.07 | 53.61 |
| 36 | Same features, 30 ms | 15 | 36.52 | 28.29 | 39.47 | 100.70 | 57.67 |
| 37 | Ordinary | 18 | 34.34 | 29.59 | 42.93 | 103.24 | 54.23 |
| 37 | Storage reuse, early HUD, 30 ms | 18 | 35.69 | 28.54 | 40.39 | 97.86 | 58.78 |

The game can deliver slightly newer stereo pairs while the worst gaps
between scene updates grow. Keep the distinction visible. Run 37
changed several things together, including which other characters were
present. Its fastest stretch reached 38.84 pairs/s, but only 2 of its
16 seconds matched the controls. The flush alone in take 04 shared four
comparable seconds with the controls. Neither observation justifies a
default delay. Across all eleven usable takes no camera step was scored
as stuck by the simulated turn check. No physical headset was measured.

Use `tools/QueueBalance.py <folder>` with the matching timing tables,
then `tools/CompareSceneTiming.py --start 10 --end 26 --tile-tolerance .15
--pose-points 10 --adjacent-points 5` and one `--pair` per candidate with
controls 02 and 05. A reference second may be reused. Both groups used
`pan eighty worker fixedpx actors copytime`. Run 36 had `hudahead hudscan
posepool rowpool` throughout. Pacing codes were 28, ordinary, 30, 30,
ordinary, 28. Run 37 had the extra features on 01 and 06 (30 ms) and
04 (flush only). Its 02 and 05 controls had none of these extras.

Take 37/03 refused to create a file that already existed. A control
probe had overwritten the timeline filename. The other five timeline
tables were recovered under their proper names after verifying the
headers and final dropped counts. The empty attempt is excluded. The
recorder now constructs each path separately and still opens exclusively.
The optional `pacepick` switch checks a signalled handoff during the
28 or 30 ms wait. There was no successful take with that switch in
these two sessions.

The actor columns measure the first display of each distinct pair.
They include the backward sample and 248.65 ms step error in 36/02.
Two worker clock samples preceded publication by up to 0.014 ms. A
publisher can finish between reading that clock and checking the inbox.
The analysis reports these overlaps separately and does not shift the
input times to make a hypothetical playout rule look better.

## Picking up completed scenes while yielding

Run 39 repeated the camera path with the early HUD and buffer pools,
`sourcebase` in all arms and no change to the eye resolution. The two
ordinary controls were 02 and 05. Takes 03 and 04 only used `pace30`.
Takes 01 and 06 additionally used `pacepick`. All six kept the steering
response during the scored interval, with one display gap over 18.75 ms
in 02. The simulator refreshed at 80 Hz including repeated pairs.

| Matched recordings | Seconds | Game posts/s | Pairs/s | Scenes/s | Scene age p50 / p95 ms | Pair gap p95 ms |
|---|---:|---:|---:|---:|---:|---:|
| Ordinary for both changes | 32 | 39.41 | 33.08 | 27.81 | 110.36 / 155.95 | 42.09 |
| Paced with pickup | 32 | 32.86 | 35.52 | 28.11 | 100.50 / 139.21 | 38.55 |
| Ordinary for pacing | 20 | 38.93 | 32.80 | 28.17 | 108.53 / 151.06 | 42.97 |
| Paced | 20 | 32.30 | 36.15 | 28.34 | 98.67 / 129.16 | 38.14 |
| Paced for pickup | 26 | 32.43 | 35.37 | 28.55 | 99.72 / 129.41 | 38.12 |
| Paced with pickup | 26 | 33.24 | 34.93 | 28.26 | 101.19 / 135.77 | 38.59 |

Service happened on 421 and 428 waits in the active intervals. It found
103 and 117 opportunities for pickup. Delay after the GPU fence fell to
1.69 and 1.26 ms vs 2.65 and 2.92 ms without service. **Pickup did not
improve the delivered result.** The 38.62 pairs/s in 04 coincided with
only 825 draws vs 934 in 03. Compare each arm using its own matched
seconds. No fixed pacing is enabled for play. The gain in pairs
and the shorter median age do not resolve the risk of slower game
updates. In the 32 matched seconds, p95 gaps between scene updates also
rose from 55.77 to 57.60 ms.

## Waiting for an occupied capture slot

Run 40 kept the same common switches as 39, without any pacing. In 03
and 04 only, the `offer` trial looked for an ordinary admission that was
due but blocked specifically by a busy preceding scene. It yielded in
one-millisecond slices, up to five, watching for the existing acknowledgement.
It never touches draw buffers, releases resources or commands the GPU
during a wait. Oversleep by more than two milliseconds disables the trial.
The two ordinary controls were 02 and 05. Discard the two mesh inspection
passes for timing. They changed the staging path.

Of 238 waits covering 999 ms of the 32 measured seconds, 75 ended with
an available lane. In 25 matched seconds, stereo pairs/s went from 35.09
to 34.89. Fresh scenes/s increased from 28.79 to 29.87, p95 scene gaps
fell from 55.89 to 53.08 ms and queue time rose from 9.06 to 10.20 ms.
Median scene age was 103.73 vs 103.92 ms. A long display gap occurred
in one trial. Extra admissions did not improve stereo delivery or median
age. Keep the wait out of the player.

## Submitting the desktop immediately after a display update

Run 45 tested `slotflush` without sleeps, resolution changes or extra
draws. The display posts the time it actually flushed a pair of projected
head views. The game context consumes each signal at most once. Only a
draw within 1.5 ms can flush accumulated work. A separate worker
experiment delays optional submissions near a predicted display update.

`tools/DisplayReleaseTiming.py` reports display GPU waits over 10–26 s
and separately while no stereo pair was pending at any point between
display issue and GPU start. Count a pair from CPU issue through GPU
completion using the calibrated adapter clock. Excluding only the span
between the first and last GPU timestamps would miss queued work.

In 02, 03 and 06 the game flushed 3,306 times from 3,759 offers and the
calls cost 178–194 microseconds on average by take. Display wait p90
was 7.35, 8.43 and 7.08 ms vs 7.30, 8.29 and 6.99 ms in the three
ordinary takes. Both groups had one long display gap. Without a pending
pair the p90 range across all six was 1.42–2.30 ms. In 24 matched
seconds, new scenes/s went from 27.65 to 28.64 but stereo pairs/s
went from 35.18 to 34.76 and median scene age from 104.11 to 104.33 ms.
The phase experiment stays out of the player.

### Measuring one full stereo cycle

`python tools/StereoCycle.py --pooled-only <take-folder>` joins the first
display of each pair to its own GPU submission using the worker's begin
and issue interval. Use the actors and copytime markers. A missing clock,
two possible matches, an overlapping second flight or a changed published
pair invalidates the measurement. A skipped GPU job breaks adjacency.
Rerendering an old scene and holding the same pair are separate cases.

The five elapsed intervals below sum to the time from starting one pair
to starting the next. The CPU can be issuing commands after the first
GPU stamp. Its full issue time and the wait for the next display tick
overlap this cycle. Adding either again would overstate the cost.

| Six takes per location, 10–26 s each | Adjacent cycles | Before first stamp | Queue | GPU span | Completion | Restart | Mean ms | p95 ms |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Hall | 4,798 | 2.305 | 3.242 | 11.132 | 0.906 | 2.199 | 19.784 | 25.002 |
| Tower | 3,314 | 2.646 | 3.408 | 20.675 | 1.008 | 1.154 | 28.890 | 38.507 |

The 80 Hz simulator used 1,821 pixels per side. These are two historical
experiments with different controls. They locate expensive phases and
cannot establish a speedup. The GPU span includes other work interleaved
on the adapter. The first column of times may also contain GPU commands
before the stamp. The reader excluded 23 and 4 gaps respectively. The
hall had 4,618 fresh cycles at 19.881 ms and 180 repeats at 17.295 ms.
The tower had 2,726 fresh cycles at 30.000 ms and 588 repeats at 23.742 ms.
Track the rate of fresh arrivals separately from the display rate.
