# Measuring visibility through turns

## Reference

These measurements come from GW2 in Lion’s Arch with the desk headset. The simulator requested 90 Hz and 1822 pixels square per eye. The game used the seated Fixed Mode view, with the optional still catalog, second capture lane and smooth head thread off. The normal rolling scenery cache remained active. No character or mouse movement was requested in these turn comparisons. The rig drives the actual game camera. The turns are deliberately aggressive, about 340 degrees per second at the fastest point.

For each view, the reference is a separate slow turn from the same seat, pitch and zoom. Sample both eyes on a 224 by 24 grid over the middle part of the image. Require occupied depth on independent reference worlds and within nearby columns. A sample that is empty in the fast turn is a candidate gap. It is not evidence that every sampled object should still be there. This misses geometry that never appeared, transparent surfaces and many changes in lighting or detail. Moving players and foliage can raise the counts. An independent slow turn on the short arc gave 0.07% mean empty area and zero of 513 poses over 1% with over 2° of mismatch.

The tables use the local reader in the rig branch. Only synthetic tests and analysis code belong in Git. The original video and camera data remain local. Counts are descriptive. Observations within one turn are highly correlated.

## Experiment 14

* A uses the quality branch at `38ad64b`.
* H adds a small amount of extra game camera lead only on a sustained turn with evidence of a delayed world. No transform in the eye or movement controller changes directly.
* N reprices the retained resources after dropping dynamic draws. It charges exact shared resource owners once and prioritizes covering both ends of an arc under the existing limit. No historical player poses are added.
* Q combines H and N. All of these switches initially default off. No changes to the user's saved settings are necessary.

Sweep the headset 177° in a 1.64 s oscillation for eight cycles, then 352° in a 3.2 s oscillation for five cycles. Use a 14 s or 20 s slow reference. Start after 950 or 880 ms and analyze 11.85 or 14.8 s, excluding the first sudden movement and the stopped tail. Run A/H/H/A and N/Q/Q/N on the short sweep, then H/A/A/H and Q/N/N/Q on the long one.

| Arc | Group | Poses with over 1% gaps and over 2° mismatch | 95th percentile absolute yaw mismatch, runs 1 and 2 |
| --- | --- | ---: | ---: |
| 177° | A | 137 / 978 | 35.82°, 34.26° |
| 177° | H | 126 / 966 | 31.74°, 39.99° |
| 177° | N | 66 / 973 | 33.05°, 32.96° |
| 177° | Q | 88 / 941 | 32.86°, 41.97° |
| 352° | A | 139 / 1205 | 40.47°, 40.64° |
| 352° | H | 90 / 1205 | 31.98°, 30.58° |
| 352° | N | 79 / 1167 | 33.18°, 39.21° |
| 352° | Q | 57 / 1169 | 33.20°, 27.92° |

The second Q wide sweep averaged only 1649 pixels after adaptive resolution. Use `turn_match.py` to weight the common headings, turn direction and exact internal eye dimensions equally in both groups. At 10° sectors the comparable short sweeps A and N have weight 937 with 14.03% and 6.68% above threshold. The balanced comparisons count all poses over the 1% threshold, even at less than 2° of mismatch. The long ones have weight 1114 with 11.10% and 6.16%. After additionally controlling for signed camera lag in 5° intervals, the weights fall to 755 and 861. Rates are 11.86% vs 6.49% and 7.43% vs 4.33%. This supports a scenery benefit independent of the different camera motion. H on its own shows essentially no comparable improvement at fixed lag, as expected for a controller change.

Check both the amount of exposed sky and whether buildings return. In the moving right eye at yaw 120°, a tower was missing at the outside edge while the desktop camera lagged by about 41°. At rest at the same heading the tower and wall were present. There were two saved views, at about +177° and -17° in world coordinates. Neither provided good coverage in front of a viewer looking near -129°. The primary used 236 MiB, including 98 MiB of vertex streams and 62 MiB of lighting. The rolling data occupied another 266 MiB of the 512 MiB allowance. Fewer average gaps can coexist with very visible isolated faults.

A separate timing run skipped all depth-grid and picture recording. The game used the same 352° sweep. Each row is a 16.3 s window after 2 s of motion.

| Sequence | Stereo pairs/s | New worlds/s | Mean age, ms | Intervals over 22.22 ms |
| --- | ---: | ---: | ---: | ---: |
| A | 81.27 | 23.20 | 70.11 | 3.25% |
| H | 82.88 | 23.45 | 70.28 | 1.85% |
| N | 79.92 | 22.59 | 71.56 | 3.15% |
| Q | 79.22 | 21.72 | 74.53 | 3.80% |
| Q | 72.17 | 19.76 | 81.97 | 7.91% |
| N | 80.86 | 22.59 | 73.02 | 3.26% |
| H | 82.51 | 23.64 | 69.71 | 2.46% |
| A | 84.01 | 24.73 | 66.58 | 1.68% |

Keep the tests separate. The extra steering helps some wide turns but can trade error on approach for overshoot after a quick stop. The combination offers no consistent speed advantage. The scenery change improves coverage but also increases the draw count. Test its cost alongside faster scene preparation before promoting it.

## First-use stall

In experiment 11 scene five spent 506.34 ms preparing the selection outline. The step between consecutive eye images peaked at 515.19 ms in the first 100 pairs. With all nine programs baked and checked byte for byte, experiments 12, 13 and 14 spent 1.56, 1.22 and 1.52 ms in the same preparation stage. The corresponding maximum steps were 20.75, 14.99 and 18.10 ms. This is a first-use change. It does not imply a 500 ms saving every frame.

## Experiments 15 to 17

Repeat the same two turns. Use the separate rig at `74db991` for the first two experiments and `ddb09b8` for the third. The archive from 15 predates the additional placement fields. The additions to the first-use shader bank were on for the entire comparison. Resolution follows the ordinary adaptive policy. The placement change uses one page for compatible instance streams and compares the original bytes before identifying a previously seen group. In this section P means N plus placement pages. The capture lane experiment is named separately.

### Compare similar views

Match by 10° heading sector, direction of motion and exact active eye dimensions. Weight each group by the smaller count in each shared bin. The table shows the weighted share of views with over 1% mean gap across both eyes, with no additional camera-error cutoff. The effective count is a shared weight, not a number of independent trials. For the last column, also match by signed game-camera lag in 5° bins. The latter is a diagnostic for the scenery cache alone. It hides costs due to camera lag. These columns use a different definition from the unweighted counts in experiment 14.

| Run | Arc | Comparison | Shared weight | Over 1%, before → after | Shared with lag | Over 1% at similar lag |
| --- | --- | --- | ---: | ---: | ---: | ---: |
| 15 | 177° | A → N | 924 | 21.22 → 10.11% | 725 | 15.86 → 8.55% |
| 15 | 352° | A → N | 2035 | 17.26 → 9.07% | 1684 | 11.05 → 8.09% |
| 16 | 177° | A → P | 807 | 17.76 → 7.80% | 511 | 13.54 → 7.45% |
| 16 | 352° | A → P | 934 | 9.07 → 4.68% | 714 | 6.51 → 3.43% |
| 17 | 177° | A → P | 902 | 24.18 → 17.33% | 714 | 22.34 → 14.78% |
| 17 | 352° | A → P | 1188 | 11.78 → 6.50% | 913 | 9.38 → 5.85% |

Run 15 includes the unusually late turn. Across four long controls the 95th percentile camera error reached 41.48°, 67.16°, 32.65° and 31.41°. For N it reached 35.19°, 34.77°, 36.18° and 31.88°. During the worst interval the game camera reported four repeated ticks and the headset repeated one pose. Ten commands in 467 ms hit the 48-count limit. The world shown to the eye fell as much as 86.42° behind. A generated two-clock test at `0f28c0c` drives the actual controller in a feedback loop. With the same turn and smoothing but irregular sampling, peak predicted delivery error rose from 43.89° to 81.96° in both directions. It models the timing signature, not a replay of the measured camera response.

Using the second independent slow reference in experiment 16 gave 17.75 → 6.43% for the short turn and 8.89 → 5.28% for the long turn. A direct comparison of N and P at the same resolution had mixed results on both references. Most of the coverage gain comes from the resource accounting and angle selection.

### Work that paid off and work that did not

Measure preparation separately from image coverage. Run five cycles of the wide sweep without collecting eye grids and analyze 13.1 seconds starting 2 seconds in. Alternate control, change, change, control. Test the short and wide image sweeps independently.

* In experiment 15 the proposed index page packed over 300 draws and roughly 5 MiB into one allocation. Consecutive scenes never matched the full page. Only about 30 individual index buffers actually needed rebuilding in the control. The change took 14.28 and 14.62 ms in the builder against 12.97 and 14.01 ms. Keep this experiment off.
* In experiment 16 the placement page reduced individual instance uploads from 42–46 to about five. With the existing cache, CPU time on buffers averaged 6.35 and 6.98 ms in the two controls and 5.50 and 5.68 ms with the page. With N the same comparison was 7.85 and 8.31 ms against 6.52 and 6.57 ms. Measured at 1822, the latter change went from 79.90 and 81.19 to 82.88 and 82.43 pairs per second. Total scene cadence was similar. This is a small saving that can help pay for more retained geometry.
* Releasing some replaced lighting slots reduced charged memory but did not consistently improve speed or coverage. Keep the original owners for now. Objects outside the known texture and vertex-page accounting still pay their full original costs.

### Timing the second capture lane

Experiment 17 compared one lane with starting another capture after a single game frame. The test used the existing memory and map checks. In the wider cache comparison all four timed intervals used 1822 square per eye. The measurements below used the same no-image protocol as the buffer tests. All first deliveries after the opening pair in each interval had complete traces.

| Path with P | First deliveries | Worlds/s | Pairs/s | Mean world age (ms) | Wait after publishing (ms) | Capture to first submission (ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| One | 322 | 24.60 | 84.96 | 65.87 | 1.12 | 53.89 |
| Two | 391 | 29.88 | 75.34 | 73.30 | 7.91 | 66.62 |
| Two | 389 | 29.73 | 74.50 | 75.97 | 8.87 | 68.97 |
| One | 318 | 24.29 | 84.41 | 67.41 | 1.15 | 53.61 |

More unique worlds arrived, but they were older. In the separately sampled turns the second lane raised the weighted share over 1% from 17.52 to 26.35% on the short arc and 7.09 to 10.76% on the wide one. At similar signed lag the short pair was 19.63 and 19.53%. Keep single-lane capture as the default. Check queueing and actual stereo cadence before increasing throughput again.

Four timing checkpoints also showed that processing both world-end and the normal steering phase could increase opportunities for fresh feedback. The resulting decisions can be just a few milliseconds apart. No extra commands are sent at those checkpoints. Do not use their theoretical counts as a measurement of real steering improvement.
