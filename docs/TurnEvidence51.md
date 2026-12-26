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

## Experiment 18

Test the two small buffer changes in both orders in the same live GW2 session with a simulated headset. Use P with one capture lane and the original 512 MiB ceiling throughout. Record 13.1 s per condition after 2 s of warmup during the 352° turn. Do not sample images during these timings. All eight intervals used 1822 square per eye. Exclude the later image comparison after the foreground changed.

The **indices** switch allows a short return to exact immutable index data. The colder entries get up to 96 scene updates, 2,048 entries and 32 MiB inside the existing 4,096 entry, 64 MiB limit. The **scratch** switch reuses up to 8 MiB while assembling shader constants. The working allocation in this comparison was 6.42 MiB. These are separate from the rolling scene limit.

| Order | Indices created per scene | Prepare constants (ms) | Build scene (ms) | Worlds/s | Pairs/s | p95 pair interval (ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Control | 26.89 | 1.82 | 10.07 | 25.83 | 86.64 | 17.16 |
| Indices | 0.79 | 1.96 | 9.11 | 26.44 | 87.64 | 16.58 |
| Both | 0.61 | 0.81 | 8.12 | 26.06 | 86.66 | 16.48 |
| Scratch | 29.24 | 0.85 | 9.68 | 24.91 | 86.87 | 17.05 |
| Scratch | 29.58 | 0.83 | 9.52 | 25.69 | 86.92 | 16.96 |
| Both | 0.57 | 0.89 | 9.13 | 24.98 | 85.73 | 17.80 |
| Indices | 0.71 | 2.13 | 10.34 | 25.30 | 86.13 | 17.31 |
| Control | 30.66 | 2.17 | 11.96 | 24.31 | 84.07 | 18.38 |

Combining the changes saved 1.95 and 2.83 ms of CPU work per scene. Preparation overlaps other work. The changes to the delivered pair rate were +0.02 and +1.66 pairs per second. These are short samples of the same location. They do not measure transport or a physical headset.

## What the scenery limit can change

Use the 512 MiB recordings of P in experiments 16 and 17. On the rig branch, `history_pressure.py` joins each observed scene change to its adoption record. Count only a distinct, rejected wide view with a free slot, enough draw records and a recorded byte refusal. Add its charge to the actual retained set, allowing for KiB rounding. Credit only the resources known to be shared with the new primary. This is a conservative cost for a single addition. A different choice now can affect all later views.

| Experiment | Arc | Observed scene changes | Offers that fit 768 but exceeded 512 | Largest combined cost (MiB) |
| --- | --- | ---: | ---: | ---: |
| 16 | 177° | 536 | 132 | 673.16 |
| 16 | 352° | 637 | 250 | 670.98 |
| 17 | 177° | 538 | 106 | 653.26 |
| 17 | 352° | 729 | 216 | 688.16 |

There were **704 opportunities over 2,440 scene changes**. All 704 fit individually at 768 MiB. There was no further gain from 1,024 MiB on that test. Some adaptive targets were below the 1822 display size. It is possible for two or more expensive angles to compete for space in a different location. The recordings cannot establish how many pixels the new renderer will recover.

### Check for a surface worth retaining

The rig's `history_witness.py` pairs each observation with the last sample of the immediately preceding scene. Require a gap in the fast turn and occupied depth in neighbouring columns on two different scenes in each of two independent slow references. Check the earlier depth along the same direction. Limit the translation in each eye to 5 mm. Count only the middle sampling region of each eye, 224 columns by 24 rows. This can establish that something was visible previously. It cannot establish whether a static, eligible draw produced it.

For a return, require at least 15° of travel and a first reverse pass within 1.4° of the old view before 12 s. Count each return frame once. Check that adding the full standalone cost of the packet would still leave enough allowed space at every observed step. Check also the record count, a free wide slot, eligibility by camera displacement and gaps in observation time. Unrecorded scenes could change that conclusion.

| Check | Matched pairs | Empty samples confirmed by the references | Of those, previously solid | Both eyes over 0.1% of sampled area | Both eyes over 1% |
| --- | ---: | ---: | ---: | ---: | ---: |
| First scene after the offer | 480 | 8,307 | 467 | 0 | 0 |
| Return with space throughout | 148 | 4,577 | 4,003 | 31 | 0 |
| Return ignoring later limits | 359 | 9,901 | 8,983 | 60 | 4 |

The extra direction shows the most promise on a return. Even then the previously solid samples were only 0.25% of all samples in the 148 matched pairs. The four larger examples depended on ignoring subsequent limits. Investigate the choice of which direction to keep before increasing memory again. These counts describe the original recording at 512 MiB. No game run at a higher limit was substituted for the missing comparison.

### Independent D3D11 checks

* `StreamReplayTests --budget` exercises the actual acceptance, drop, shrink and expiry paths. A generated scene with a visible green surface in the previous view compares every colour and depth sample in the two eyes to a control. All 12 combinations passed. 440 MiB fit all choices, 600 fit 768 and 1,024, 860 fit only 1,024, and 1,040 fit none. The test uses shared padding to raise the accounted bytes without allocating that much unique physical memory.
* `StreamReplayTests --history-cost` draws 900 current groups in each 1822 square image. The prior angle adds 850,014 visible pixels per eye, split across 160 or 320 groups. Each invocation uses all six execution orders and 48 timed pairs per case. Three invocations measured median GPU brackets of 0.724–0.725 ms for the control, 0.829–0.830 with 160 and 0.928–0.929 with 320. For the last comparison, CPU recording grew by 0.067–0.097 ms. GPU and CPU can overlap. The shader is deliberately simple. The number of visible draws, their materials and rasterized area matter. It would be wrong to turn those numbers into a predicted GW2 frame rate.

The extra 256 MiB is an opportunity to reduce small gaps. It cannot generate a missing game draw, and it may increase the rendering cost. Keep the previous limit available.

### Moving stereo control with a known complete scene

The [rig at 83a95e0](https://github.com/gkoogz/GW2VR/blob/83a95e045fa9d40b4f0c042862f16fd867d4d52c/tests/rig/MEASURE.md#a-moving-stereo-test-with-a-known-complete-view) also accepts `StreamReplayTests --history-tour TAKE.txt`. It feeds the real game camera, both eye transforms and lens tangents, scene times and primary charges through three independent instances of the renderer. A fourth instance draws the complete reference from the same eye poses. Instead of GW2 art, the test uses 72 generated vertical panels surrounding the avatar. Only the panels facing into the original camera aperture are available in each new scene. The source aperture test is horizontal.

Use all eight recordings above, cold start and warmup included, for 2,891 observed scene changes. For each eye of each recording, divide missing wall pixels by reference wall pixels, then average the 16 percentages with equal weight. Each image is 160 square. This deliberately charges each saved page at the full observed primary size with no sharing between views. The number of draw groups is far lower than in GW2. The earlier single-offer calculation gives credit for actual sharing. The two experiments answer different questions.

| Ceiling | Short arc, mean missing | Wide arc, mean missing | All turns, mean missing |
| --- | ---: | ---: | ---: |
| 512 MiB | 3.85% | 3.04% | 3.45% |
| 768 MiB | 1.61% | 1.66% | 1.63% |
| 1,024 MiB | 1.04% | 1.64% | 1.34% |

Going to 768 improved 16 of 16 comparisons. Going from 768 to 1,024 improved 14. The other two were left-eye wide turns where a different mix of directions lost coverage. At the printed precision, excess coverage outside the reference reached 0.0001% and incorrect panel colours reached 0.0007%. This test verifies the renderer's ability to retain and transform extra scenery under pressure. These percentages cannot be applied directly to the game. It uses different content, visibility and sharing.

The rig passed 11 targeted CTest checks and 40 analysis tests. Its host switched requests from 768 to 512 to 1,024 and back to settings. It reported 1,024 allowed and 768 active at the end. All 55 fixed shader binaries matched the release build. The rig control file, test room and camera recordings are absent from the regular installer.
