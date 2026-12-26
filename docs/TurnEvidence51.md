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
