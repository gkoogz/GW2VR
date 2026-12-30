# What the material collector and driver cost

The guarded motion host exposes three independent experiments. Neither the
new probes nor their run markers are part of the player build. Use a real
game at a stationary location, the same simulated turn, fixed pixel size
and a control at both ends. Keep all raw captures local.

## Measures

* `mattime` partitions whole and nested material calls into two disjoint
  samples, each averaging one invocation in 32. Empty clock pairs estimate
  the per-read cost. `python -B tools/MaterialCost.py <take>` estimates the
  cost per game post from the whole calls. Nested estimates are diagnostic.
  The fresh path sits inside Stage. Never sum those two. The residual can
  be negative when rare expensive events or probe overhead affect one sample
  more strongly than the other.
* `inputbatch` attempts to gather rows while staging them on the game thread.
  MapInputs plus Gather is the relevant clock. Check cancellations, misses,
  busy resources and retries. Never compare just one side of a moved call.
* `splitstage` and `spliteye` change the frequency of explicit driver flushes.
  They keep timestamp marks, command order, the final signal and the two
  per-eye handoffs. Unknown parts and display pressure keep normal flushes.
  `python -B tools/DriverCost.py <directory>` compares CPU time inside
  those calls with time to the last submission and subsequent GPU completion.
  The CPU time inside a flush is already part of submission.
* Do not interpret presentation rate as new world rendering rate. Compare
  visible new pairs, new source scenes, display gaps and source age. Check
  matched seconds with `CompareSceneTiming.py` as scene cost changes even
  if the character stays put.

## Six live runs, December 29 (delta21)

The Wizard's Tower, stationary, True VR Fixed, 1,821 pixels per eye, 80 Hz
simulated display. All runs used the same fast HUD and intake settings.
Table uses seconds 10 through 26, excluding 26. Times in ms per submitted
pair. The last two columns count displayed changes per second.

| Run | Flushes | In flush | Submit | In flight | Cycle | New pairs/s | New scenes/s |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| First control | 33.9 | 5.20 | 10.45 | 15.87 | 27.52 | 36.34 | 28.46 |
| Material probe | 34.0 | 5.32 | 10.17 | 15.95 | 27.35 | 36.49 | 29.17 |
| Group by stage | 15.7 | 4.44 | 9.15 | 18.14 | 28.47 | 35.09 | 29.96 |
| Group by eye | 2.0 | 2.92 | 7.00 | 17.65 | 26.61 | 37.43 | 31.67 |
| Gather at stage | 34.2 | 4.96 | 8.77 | 16.19 | 26.63 | 37.50 | 31.42 |
| Final control | 34.3 | 4.99 | 9.18 | 17.76 | 28.06 | 35.59 | 30.52 |

The material estimate was 1.59 ms/post across 530 posts. At roughly 527
calls/post the samples charged ~0.15 ms to allocation, 1.29 ms to Stage,
including 0.97 ms to fresh entries. Nested totals overshot by 0.25 ms.
Check rare outliers before acting on the breakdown.

The gather trial fused 473 imports (371,228 rows) without a busy input,
retry or cancellation. Input time was 1.026 ms/post against 1.018 and
1.028, insufficient to justify changing the production path.

Grouping by eye lowered submission time, but the mean CPU reduction did
not carry through to the full cycle. There were two long display intervals
in the measured window and seven in the longer 26-second analysis. Seven
of sixteen seconds matched a control to within the comparison tolerances
(10% draws, 15% tiles, five points adjacent, ten points poses).
Visible pairs were 38.11 vs 38.55, scenes 31.04 vs 29.35, p95 source
age 133 vs 151 ms. The shorter queue warrants another look. **Keep ordinary
handoffs** pending stronger evidence on frame delivery and variance.

Next, isolate time spent waiting for a previous GPU completion. Bound the
number of outstanding pairs and keep the source, command and output
lifetimes independent. A GPU timing improvement alone cannot establish
that the player saw fresher pictures.

## Before the color pass

`CollectionTiming.py` reports `ViewportN` and `ViewportMs` for newer
recordings. This is the subset of already timed prelight calls that
returned at the viewport check. It includes the early tests, getter,
comparison and some timer overhead. It excludes the more expensive
matching after the check. Treat it as a ceiling on the cost of rejecting
those draws. Keep the original prelight totals when adding scopes.
No viewport state is cached and no new D3D entry points are intercepted.
