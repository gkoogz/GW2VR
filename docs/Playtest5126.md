# GW2VR 0.9.51.26 playtest

The last player change in this build is `1851bc7`. Multiple local test
packages share this version number. Check the installer and core SHA-256
in the local build receipt to identify the package.

For controlled developer comparisons, see [the local testing workflow](Iteration.md).
It uses a separate simulator and restores the original player after the test.

## What to try

Select **True VR Fixed** on the Start tab. Keep the usual graphics, zoom
and headset settings for the first comparison. Try a gentle head turn in
both directions near a wall, then a strafe while steering with the right
mouse button. Watch your character's shoulders, the edges of nearby
objects and the first instant you reverse direction. In a busier area, try
the same movement, a mount change and a short ground effect. The most
useful feedback is where a pause, uneven animation or a lighting error
appears and what was moving at the time.

**Headset** counts how often the display receives a picture. **New stereo
views** counts fresh stereo draws. A fresh draw can reuse a scene from a
newer angle. Neither number directly measures character animation.

## What is in the build

* [Camera near obstacles](PairOverlap.md#separating-a-held-turn-from-a-slow-pair).
  A short camera arm can keep turning between stereo pairs when depth
  samples show room on both sides. Close obstructions keep their guard.
* [Scenery cadence](PairOverlap.md#head-turns-and-unfinished-builds).
  In a mode that slows updates while still, the renderer waits half a
  second before treating a pause as stillness. This keeps short reversals
  from reducing updates in the middle of a head turn.
* [Lighting](LightingStorage.md#output-binding-check-for-the-playtest).
  Parallel work replaces one expensive measurement on eligible surfaces.
  Other sizes, missing resources and failed shader creation retain the
  original path. The new lighting shader uses the same samples in the same order.
* [Early stereo work](PairOverlap.md#refresh-rate-and-ready-scenes).
  A ready scene can start sooner if game frames, display timing and GPU
  budget all allow it. Higher supported refresh rates now account for
  the scene capture limit. This change adds no wait
  for a scene still being built.
* [Player animation](SceneIntake.md#on-demand-comparison-in-the-hall).
  The renderer checks which joints the current draw uses. It can keep a
  valid interpolated pose when an unused transform changes. A different
  outfit piece still needs its own verified data.
* [Previous review fixes](RendererAudit5126.md). The build protects saved
  scale settings, menu input, desktop pane ownership, stereo resource
  cleanup and fallback after a worker failure.

No change to the game's sampling setting, the user's eye scale or the
default HUD. Tests of extra waits for the next scene, paced game frames
and a different HUD scan stay in the simulator. The test driver, captures
and offline tools are separate from the installed player.

## What was measured

These figures come from separate comparisons in a private instance.
They do not add up to an expected gain in any other location.

| Comparison | Before | After | Scope |
|---|---:|---:|---|
| Distinct scenes/s | 49.18 | 52.80 | [80 Hz combined lighting and scheduling](LightingStorage.md#player-candidate-and-reversed-confirmation), 46 matched seconds |
| Typical displayed scene age | 62.73 ms | 55.14 ms | Same comparison, mean of one-second medians |
| Typical age at first submission | 54.48 ms | 52.86 ms | [90 Hz scheduling only](PairOverlap.md#refresh-rate-and-ready-scenes), mean of three turn medians |
| Unchanged pose times | 274 | 139 | Two animation solvers on the same 4,845 inputs |
| Mean animation delay | 26.39 ms | 27.99 ms | Same paired observation |

GW2 ran at 2,560 × 1,440 with simulated headset motion and 1,821 × 1,821
per eye at 60%. The 90 Hz scene rates overlapped. Holding a scene for
four or more refreshes still happened 44 times in the control and 45 in
the trial over 48 seconds each. A caster effect can start and end between
scenes. Animation clocks cannot prove a costume looks right in motion.
The 3,036-square check compared one lighting stage offline. Performance
at full eye size, streaming, physical motion and crowded combat still
require a headset playtest.

## Reviewing a session privately

Run `python -B tools/PlaytestTiming.py <add-on-folder>` after playing.
The command reads the normal GW2VR logs. It prints relative times and
known numerical fields. It records no pictures or input. The default
is the latest launch. Use `--all` to keep separate results for earlier
launches, including sessions marked as simulated. Include the rotated
logs when using individual files, oldest first.

* **XR** reports submissions per second, projections per second and an
  adapter memory sample if available. Check the eye size and thread
  status. A reused picture can count as another submission.
* **Serial** is the change in the capture sequence per second between
  two geometry reports. It can include scenes superseded before display.
  The draw counts describe the sample at the end of that interval.
  Depth mode and loading do not provide this metric.
* Mode, map, startup and size changes separate the samples. A missing
  launch record, decreasing counters, a long gap or unexpected combined
  eye size can make a comparison unavailable. A short pause can reduce
  the measured rate. Neither a slower game thread nor GPU contention
  can be identified from these counters alone.

For detailed frame histories, keep using the separate timing host.
The player does not have the per-frame tracing hooks.

### Segmenting later playtests

`python tools/PlaytestTiming.py --segments <log>` emits a JSON object
for the latest launch. Add `--all` for one object per launch. The usual
human-readable output remains available without `--segments`.

* Each record in `segments` pairs two valid cumulative snapshots using
  a shared XR and world clock. Map or render-state transitions, size
  and period changes and missing intervals cut continuity. Eye sizes
  are kept separately for the runtime and world. An interval spanning
  changed worker dimensions or a small period change is omitted from
  the rollup and included in `mixedIntervals`. Serial-only rows and
  Depth submissions cannot supply world rates.
* Each triple gives the minimum, median and maximum across intervals.
  These are ordinary observations of one run. Adjacent intervals are
  correlated. This is not a randomized comparison. In particular,
  loading a new area at a different scale changes two things at once.
* `fullyEased` counts intervals where every reported world view was
  at level two. `missedSteps` counts gaps in predicted display time.
  Neither number identifies the workload causing a miss. The time
  between stereo starts and the GPU timestamp span are sampled at the
  end of each interval. `intervalToSpan` summarizes paired positive
  observations and `ratios` counts them. A median around two alongside
  sustained level two is consistent with [the pacing rule](../src/WorldPace.h).
  The span includes other work. A shorter timer alone does not guarantee
  delivery of a fresher scene or a comfortable display.

See [display recovery](DisplayRecovery.md) for the distinction between
relieving a continuing overload and recovering from one.
