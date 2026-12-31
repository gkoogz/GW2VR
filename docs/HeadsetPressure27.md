# Z27 in a headset and the limits of early recovery

2026-12-31 UTC · Follow-up to [Q-002, Q-005, Q-006 and Q-021](../reference/data/questions.psv) in reference 1.1.
Reader B496, player Z, proposed behavior **rejected**. The CPU experiment has no player entry point.
Use [the timing boundary](../reference/chapters/TIME.md), [the menu check](WindowStudy.md) and [the existing experiment plan](OrbitTiming.md) before any new game run.

## Observation P27A

An ordinary headset play session with the standalone, uninstrumented player
`195967c62a46985579fb16c442dddd4148ebe1e4` at 90 Hz. First capture stop only.
The owner changed mode and resolution and travelled during play. This is
evidence about the range within one launch. It cannot rank modes, maps,
graphics cards, resolutions or versions. In particular, the 11/s report
from another player build remains without a matched before/after sample.

Use `python -B tools/PlaytestTiming.py <add-on-folder> --segments`. Pair
only adjacent good counter snapshots. A change of settings, a break in
observations or a loading screen starts a new section. The table shows
three continuous sections, identified by zero-based index. Rates, age,
requested wait and timestamp span are **medians across intervals**.
The wait and span are samples at interval ends. The last two columns
count whole intervals at maximum easing and missed predicted display steps.

|Section|View, square eye pixels|Seconds|Projections/s|Fresh pairs/s|New scenes/s|Mean age ms|Wait / span ms|Full|Missed|
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
|5|Orbit 2428|500.218|89.50|15.40|15.30|221.76|63.84 / 31.20|46 of 50|298|
|7|Fixed 3036|100.015|88.75|12.10|12.10|292.40|80.63 / 40.14|7 of 10|142|
|9|Fixed 3036|350.094|89.16|13.80|13.80|258.03|74.43 / 36.63|32 of 35|380|

A displayed projection can reuse an earlier pair. A fresh pair can itself
use an earlier scene. The age belongs to sampled world content and cannot
establish head motion delay. An application-side timing gap does not tell
us exactly what the headset compositor displayed. In section 7 the slowest
approximately ten seconds reached 10.2 scenes/s with 25 missed steps.
In section 2 at 2428 px, 29.75 fresh pairs/s accompanied just 16.8 scenes/s.
Doubling a pair rate need not double the character or scenery update rate.

The installed counter reported relief on 9 of 10 and later 145 of 154
prepared HUDs classified as dimmed in two separate sections. A rectangle
can come from tiles or a frame. These are neither distinct dialog counts
nor evidence of pixel alignment or of the owner's perception. They omit
unrecognized dimming. Ordinary counters did not establish which action
was right-clicked. Keep diagnostics separate from placement.

From the optional `MeasureMenus.py --intervals` read, those differences
fell in reports ending at 32 (352 prepared HUDs over 10,250 ms) and 148
(525 over 10,022 ms), respectively. Neither interval tells us where
the flat samples occurred, or whether every rectangle was a dialog.

Private receipt P27A is a numeric digest of ten timing sections and 150
paired menu counter reports through the first stop, reader
`b49650a5453be7218914923b0667299e9b10a298`. It is tied to a prefix
verified byte for byte both before and after the host log rolled over.
No images or raw game logs are included in this repository.

## Decision P27B

Does prolonged easing after a stall, by itself, justify gradually starting
more pairs? The answer is **no**. In [HeadPace](../src/HeadPace.h) a late
fraction at or above 0.5% blocks recovery in a two-second window. A single
miss in every such window at 90 Hz suffices in the fixture. At 120 Hz it
does not. At maximum easing [WorldPace](../src/WorldPace.h) can charge
twice the timestamp span, subject to the existing floor and ceiling. The
span includes overlapping work. It is not exclusive GPU execution time.

Run `HeadPaceTests --pressure` or CTest `HeadPacePressure`. The test uses
the actual two pacing classes. All response curves are **invented** and
intentionally incompatible with one another. Their purpose is to find
counterexamples before attempting a player change. No real input, game
launch, display, GPU timing, or workload simulation is needed.

* Start with two 2-second overload windows, then score exactly 500 s.
  Follow an outstanding overload probe for up to two further windows for
  the retreat assertion alone. Count no throughput or misses from the tail.
* One model steps toward level one by 5% of level-two spacing after 20 s
  at no more than 1% loss and at least 96% distinct scenes. It backs off
  after overload or little gain. A second stops at the first failed trial.
  The comparison uses the shipping policy per case. Permanently staying at
  level two is a separate reference, never substituted for that comparison.
* Reject a loss of distinct scenes. With gains, allow at most one extra
  missed step per four extra scenes. With equal throughput allow at most
  five extra missed steps. Treat every case independently. Passing a
  hypothetical case cannot demonstrate safety on a real system.
* Compare 60, 72, 80, 90, 100, 120 and 144 Hz across constant loss,
  immediate saturation, a threshold, delayed saturation, a moving threshold,
  continuous overload and clean recovery. All 49 are deterministic fixtures,
  not random trials or estimates of prevalence.

### Counterexamples at 90 Hz

Baseline offer is 18 scenes/s, nominal measured span 31.2 ms and cost
fraction 0.44. The table gives changes from the player over 500 seconds
for the retry model. Higher missed counts are worse.

|Response|Extra distinct scenes|Extra missed steps|
|---|---:|---:|
|Independent of rate|856|0|
|Any faster start overloads|10|60|
|Same after a window of delay|17|50|
|Span divided by spacing above 0.58|839|50|
|Moving threshold and span|58|30|

The threshold is applied to scheduled pairs before limiting the supply of
distinct scenes. Recheck against thresholds 0.54 and 0.58 with supplies
of 18 and 60. All four crossed the threshold and caused five failed
visits at 90 Hz. A source capped at 14 never started a trial. A responsive
and an overloaded system present identical observations for the entire
first 20 seconds. Even retreating after the first response cost 10 extra
steps for two new scenes on the sensitive 90 Hz fixture. Retrying failed
23 of 49 comparisons. Halting at the first failure failed 25.

### Stop and next decision

Keep both models test-only. More tuning against the same seven curves
cannot tell us whether a real queue has spare capacity. A future decision
needs an independent observation of source readiness and work ahead of
the headset, with matching quality and no added display tails. First
reuse existing recordings. The limited `desktop22` comparison in
[OrbitTiming](OrbitTiming.md) is an option only when the conditions there
can separate remaining explanations. Do not turn the comparison into a
fixed delay in a headset build. No changes to user settings or rollback
of the player are necessary.
