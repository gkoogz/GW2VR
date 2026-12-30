# Same-frame HUD extraction

The candidate reads all the same cells, including those needed for input. Sixteen 4 × 4 cells at a time fit the extraction mask for one 64-pixel-wide artwork tile. Use integer SIMD for aligned-size groups, a scalar tail for an incomplete group, and separate masks for pigment, unclaimed ink and possible cards. Components grow in horizontal spans. Neighbours one cell beyond both ends preserve diagonal connections. Mutable ownership is always tested at consumption.

The reference and trial both read a single completed layout. The trial compares the ordered captions, their tracking state, contact points, coverage used by the pointer, window and skill geometry and occupied artwork tiles. Verification keeps the ordinary layout for display. The speed check uses independent per-layout draws of the old and new algorithms. Full-camera-motion trials then test the faster path alone.

## December 29, The Wizard's Tower

The same conditions as [the world tests](WorldWork.md) apply. The two hardware and software HUD fixtures, all 65,536 four-by-four binary masks, odd pitches and widths, 1080p, 1440p and 4K synthetic layouts passed. In the live simulator verification take, 973 paired layouts, 24,438 captions and 224,179,200 coverage cells matched with zero layout disagreements. The separate pixel-constant experiment saw 1,263,628 checks with zero mismatches by the final sample. It uses owner references already held by the same call, still obtains fresh bindings and still copies every accepted buffer.

| Stage | Ordinary mean | Trial mean | Estimated saving per game post |
|---|---:|---:|---:|
| Layout extraction, 269 and 260 samples | 2.037 ms | 0.681 ms | 1.321 ms |
| Constant capture, 184,395 and 184,452 samples | 250 ns | 203 ns | 0.032 ms |

The other four takes bracketed two trials of the HUD change alone. HUD time per post was 1.943, 0.706, 0.681 and 2.020 ms respectively. Only 23 of 32 candidate seconds matched the normal criteria. Game posts rose from 32.18 to 32.83 per second but new scenes fell from 30.66 to 29.84 and fresh pairs from 38.23 to 36.10. Mean queue time rose from 5.96 to 8.19 ms. We cannot infer that a shorter HUD stage reliably increases stereo delivery. Repeat under other scheduling policies and keep the scanner experimental until it benefits overall delivery.

Use `tools/SplitCost.py` for the within-take costs, `tools/PostTiming.py` for per-post times and the comparison parameters in [lighting continuation](LightingContinuation.md) for active seconds. All control markers live only in the simulator.

## Testing a second scan of unchanged pixels

The ordinary HUD extractor clears its ink target and tests each 4 by 4
cell for changes before fitting opacity. The `hudblank` trial also records
any change within either native name pass. Only a cell with zero control
evidence, no altered name, no minimap or private glyph overlap, and full
coverage of any separate window input may omit the final ink scan.
The shader still emits depth, actor flags, history and a zero statistics
cell. The original kernel remains the player shader.

Build `HudBlankTests` and pass `src/HudExtract.hlsl` as the first argument.
`--warp` runs software comparisons. `--timing` adds a 2560 by 1440 case and
balanced hardware measurements. The two variants consume the same inputs
and independent histories. In the first software run, all 39,932,672
bytes of ink, metadata and history matched across 26 synthetic frames,
including a scaled world and partial cells.

The hardware sweep also matched 705,003,520 bytes. The blank check reduced
the GPU pass from 1.48 to 0.94 ms on an empty HUD, 1.49 to 1.01 ms with
names and 1.50 to 1.02 ms with glyphs and the minimap. A dense fade had
little to gain. In delta25 the path ran 4,098 times without a fallback.
Only 6 of 32 seconds matched the control workload for the blank check alone.
In the repeat (delta26) the check matched 21 of 32 seconds, averaging
33.87 fresh pairs/s against 34.46 for the reference. New scenes averaged
29.28 against 29.20/s. These measurements justify the isolated saving
but do not establish a gain in play. Keep it in the timing host.

## December 30 · Exercise the shortcut on changing inputs

Run `HudBlankTests.exe src/HudExtract.hlsl --coverage --warp` from this
checkout. This is a software rasterizer check. The reference and candidate
keep independent histories. A third, instrumented shader marks which valid
cells used the early exit. Its markings never enter either history. A run
that accidentally disables the shortcut on every cell cannot pass.

| Inputs | Frames | Identical output bytes | Marked cells / valid cells |
|---|---:|---:|---:|
| 385 × 323, native and scaled, RGBA and BGRA | 84 | 179,585,616 | 328,128 / 659,988 |
| 1,080 square | 5 | 87,177,600 | 244,072 / 364,500 |
| 1,920 × 1,080 | 5 | 154,982,400 | 437,357 / 648,000 |
| 3,440 × 1,440 BGRA | 5 | 364,364,800 | 1,050,967 / 1,548,000 |
| 3,840 × 2,160 | 5 | 600,268,800 | 1,761,930 / 2,592,000 |

The fixtures include moving labels, overlapping controls, a dimmed dialog
and return to an empty layout. The 104 frames checked 1,386,379,216
bytes. The shortcut ran on 3,822,454 of 5,812,488 valid cells. That count
describes these inputs only. It cannot predict saved milliseconds, the
mix of a particular map, or which pair met a headset deadline. The next
gate compares outputs on the same live input before any timed trial.

## Preparing the prior layout while the game paints its next HUD

The motion host can start **one** CPU layout at WORLD_FINISHED or
BEFORE_WINDOWS. It considers only the newest pending GPU result with
both staging objects ready. An unresolved camera ticket waits for the
normal collect path. The worker owns a packed copy of the statistics
and decoded quads. It has no context, mapped address or command queue.
The game keeps rendering and never waits for a layout.

At collection the ordinary checks still choose the frame. Reuse needs
the exact source, previous layout, camera state, name mask and trial
epoch. The sequence and time of the captured data stay unchanged.
Already published layouts cannot be revised. On a miss or late result,
run the ordinary path immediately. A discarded result cannot replace
a newer slot. Reset joins the worker before unloading the host.

* `hudpair` compares a prepared result to the synchronous algorithm on
  exactly the same inputs, including coverage, order and contacts. The
  original always wins. A discrepancy disables the trial.
* `hudahead` uses a matching, timely result. `hudscan` separately enables
  the faster synchronous algorithm, including on misses.
* `python -B tools/PostTiming.py <take>` reports worker CPU time and
  staging time per post. The latter is already in the HUD total.
  `haLeadMs` is the mean interval from queuing to consumption for hits.
  It must not be added to render latency.

`HudScanTests --timing` checks 48 independent worker layouts and runs
an interleaved CPU test. At 2560 by 1440 on a synthetic scene, median
layout time was 2.261 ms ordinary and 0.974 ms for the vectorized scan.
Preparing a job took 0.046 ms. The worker finished within 1.239 ms at
the median, 1.607 ms at p95. This uses CPU arrays and includes neither
the speculative GPU maps nor a real distribution of HUD elements.

### The launch point matters

Two more sessions used the stationary character in The Wizard's Tower,
1,821 square per eye, 80 Hz simulated headset, `fixedpx actors copytime`
and a numbered pan. The verifier runs for the whole first take.
In the first session, preparing at world finish allowed 165 timely
comparisons with zero disagreements. A further 1,000 attempts finished
late. In the second session the first opportunity moved to the previous
layout's next opaque boundary. The decal, surface, world and window
notifications can retry without consuming data. 966 comparisons were
timely, all matched, and three attempts finished late. This is a check
of label and input data. It cannot establish perception in the headset.

The second session compared the earlier worker, a fast scan on misses
and [recycled pose storage](PoseStorage.md) together against the ordinary
path. Only the simulator has these controls. Per-post CPU measurements
and the fraction of timely results use seconds 10–26.

| Take | Changes | HUD ms | Layout on game thread ms | Prepared in time |
|---|---|---:|---:|---:|
| 02 | Control | 2.081 | 2.034 | — |
| 03 | Worker, scan, pool | 0.246 | 0.011 | 98.55% |
| 04 | Worker, scan, pool | 0.276 | 0.047 | 92.75% |
| 05 | Control | 2.092 | 2.050 | — |
| 06 | Pool only | 2.075 | 2.033 | — |

The worker used 0.77–0.78 ms per post on a separate thread, with
0.18 ms to prepare each post on average. It computed each ordered layout
from the same grids as the ordinary path. No names, icons or cursor masks
were delayed deliberately.

Using `CompareSceneTiming.py --start 10 --end 26 --tile-tolerance .15
--pose-points 10 --adjacent-points 5` with takes 03 and 04 each against
02 and 05 matched 30 of 32 seconds. Game frames rose from 34.53 to 35.54/s,
but stereo pairs dropped from 36.42 to 35.44/s and scenes from 28.46 to
26.77/s. Trial windows still averaged 954 draws against 910 and draw cost
11.95 against 10.77 ms. These comparisons show a real CPU saving and no
demonstrated improvement to stereo delivery. The worker stays experimental.
Do not equate an 80 Hz submission rate with 80 new pairs per second.

## Retest with the faster lighting and pair scheduling

Six 30-second runs in the Norn home instance used one stationary
character and the same simulation. The desktop was 2,560 × 1,440 at
native sampling, with 1,821 square pixels per eye, an 80 Hz display and
fixed worker resolution. Timing host 6864ee4 used parallel neutral
lighting and the sustained source test throughout. The order was
control, fast scan, scan plus worker, worker plus scan, fast scan,
control. No change to the character pose storage policy.

| Timing in seconds 10 to 26 | Control | Fast scan | Scan and worker |
|---|---:|---:|---:|
| HUD on the game thread, ms per post | 1.917 | 0.614 | 0.237 |
| Label layout on the game thread, ms per post | 1.872 | 0.569 | 0.031 |
| New scenes shown per second, full turns | 53.16 | 49.63 | 49.01 |
| Game updates per second, matched | 62.95 | 69.08 | 69.03 |
| New scenes shown per second, matched | 53.30 | 51.15 | 50.41 |
| Median scene age, ms, matched | 55.61 | 60.48 | 60.07 |
| 95th percentile scene age, ms, matched | 74.40 | 80.57 | 80.67 |

The first two rows average per-take PostTiming costs. The worker was
ready for 94.0–94.9% of usable requests. Each comparison paired a
trial with the nearest control, matching 28 of 32 seconds with
`CompareSceneTiming.py --start 10 --end 26 --tolerance .10
--pose-points 10 --adjacent-points 10`. Matched ages average the
one-second window statistics. All six takes had zero missed refreshes,
long display gaps, interior ray misses and split actor groups.

The faster layouts reduced CPU cost and increased game activity, but
fresh VR scenes came later. Extra competition for per-frame resources
is plausible. These runs cannot separate GPU contention from a change
in how often the game and stereo worker overlap. Keep the current player
path. Retest with a controlled source rate before assigning the savings
to either mode.

## Faster HUD collection and game timing

We tried to turn the saved CPU time into more evenly spaced game frames.
The test host could flush at the end of a post and, at most, give up 4 ms
of an early frame toward a 60 Hz interval. The display and stereo worker
kept running. The test did not change the game's graphics settings.

Two six-take comparisons used 1,821 pixels per eye dimension, the same
80 Hz simulated turn and the same position in Hunter's Hearth. Each row
combines two 16-second turns, seconds 10 through 26. The orders were
ACBBCA and CBAABC, with a different middle treatment in each set.

| Set and treatment | Fresh scenes/s | Pose advances/s | Median displayed age, ms | 4+ refresh holds | Redraws |
|---|---:|---:|---:|---:|---:|
| 77 A ordinary | 52.69 | 46.84 | 55.95 | 13 | 34 |
| 77 C faster HUD and paced | 53.34 | 49.56 | 50.69 | 17 | 41 |
| 78 A ordinary | 53.35 | 46.57 | 54.70 | 7 | 28 |
| 78 B paced only | 53.17 | 47.57 | 53.31 | 9 | 21 |
| 78 C faster HUD and paced | 52.52 | 48.67 | 52.14 | 10 | 44 |

Rates use whole turns. Age is the mean of one-second medians from
matched windows. The flush-only variant with faster HUD in set 77
averaged 51.58 new scenes/s and 45.70 pose advances/s. Pacing reduced
queue time and improved typical age in both sets. It did not consistently
increase the number of new scenes. A long hold here means one scene
persisted across at least four consecutive display submissions. These
counts are small and fluctuate between takes.

In set 78 the game supplied 64.7, 57.4 and 60.5 posts/s. Even the
60 Hz target can deliver less than 60 because a long game frame pushes
the next deadline back. The additional wait averaged 1.88 and 2.85 ms
per post. These runs measured submission times, not the delay between a
real mouse movement and the response on a headset. Neither the timing
change nor the new HUD path is enabled in the player build.

## Same-frame verification · December 30

The simulator-only `hudproof` plan runs the normal HUD shader and the
blank-cell shortcut on identical inputs with separate histories. Only
normal output is presented. An integer view compares the stored ink,
cell metadata, and every defined history lane on the card. Four frames
also record the cells taking the shortcut. Ignoring a lane is permitted
only where its zero summary makes it undefined to the consumer.
Disagreements, lost samples, clock reversal, missing history, altered
source extents or a fault bit invalidate the trial. Comparing two
programs and reading back counters makes this trial unsuitable for
performance inference. Never include these frames in a timing cohort.

In a live stationary map 1043 session, at 2560 × 1440 input and
1821 × 1821 per simulated eye, 128 pairs completed by 12.62 s.
The comparator visited 1,499,463,680 ink texels, 58,982,400 cell values
and 35,760,408 defined history values. All agreed. The shortcut fired
on 785,357 of the 921,600 separately witnessed cells. The counters
recorded 60,657 veil cells. Forty-five frames enabled name handling,
yet neither actual name cells nor separate window cells appeared.
These remain open coverage requirements, as do scaled and resume
paths on this live configuration. Synthetic cases include these
classes of input and deliberately unequal data.

Use `Bench.py plan --map 1043 --view frame:90:60 --strict --glance --variant hudproof`
to preview the layout. For a closed trial use
`Bench.py report <closed-run>`. The report validates the recorded host and source identifiers against
the closed receipt, plan, restoration, session suffix, dimensions,
exposures and totals. These checks detect mixing records. A local receipt
cannot attest to a binary that is no longer available for comparison. Preserve the
whole run privately. The aggregate counts are safe to compare publicly.
