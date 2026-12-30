# True VR performance experiment, 0.9.51.26

For the final player choices and how to review a session, see the
[0.9.51.26 playtest guide](Playtest5126.md). The comparisons below
cover earlier stages of the work.

The [independent review and regression checks](RendererAudit5126.md) cover input, stereo scheduling, restarts and release packaging.

See [the 2× and 3× performance investigation](PerformanceCeiling.md) for the per-stage limits, independent review, stereo image comparison and next architecture to test.

## What changed

* **Use spare game frames in True VR.** Start ready stereo work sooner when the game and headset can keep up. Carry a small fraction of a late capture into the next deadline. In the [quiet hall comparison](PairOverlap.md#scheduling-complete-work-in-a-quiet-scene), new stereo pairs increased from 43.21 to 50.33 per second during turns. Game source frames fell from 71.72 to 66.64 per second. The test used simulated head motion at 60% resolution.

* **Steer beside a wall in Fixed Mode.** A wall can still push the camera closer. When the existing depth samples show enough room on both sides, the camera can keep turning between stereo pairs. The [private-instance comparison](PairOverlap.md#separating-a-held-turn-from-a-slow-pair) measures the change in turn smoothness separately from rendering speed.

* **Keep frequently used geometry.** Two pages of immutable meshes now expire after disuse or replacement pressure. Previously the main page was dropped on a timer even when it was still visible. The game must submit the matching draw again. Reusing vertices and verified indices leaves visibility, transforms, instances, uniforms and animation under the control of the current frame. A discontinuity drops the lookup tables. An eye that is still drawing keeps its own reference.
* **Reuse storage for changing textures.** A transferred texture with the same format, dimensions and mip layout can use an empty allocation after the last consumer releases it. Every mip still gets fresh bytes. Private textures now age from the last use, including long leases. Free slots of the same type form one list. Displacement fields keep their separate allowance.
* **Use spare memory automatically.** The regular resource check compares process video budget, system commit headroom and available physical memory. If all three have at least 5 GiB free, each of two lanes can retain 288 MiB of texture payload instead of 160 MiB. The old ceilings return below 4 GiB or on missing readings. Growth is on demand. The extra 256 MiB is a payload limit, and driver allocations and images already in use can consume more. The scenery slider and its history caps are unchanged.
* **Prepare each draw once.** Hold the first staging page separately when a surface and its normal alternate. Validate the extrema of signed-base triangle lists in their original index space, then widen and rebase together. Strips and non-indexed draws keep their normalization path. Compare full constant blocks after lookup. Reuse program identities only within the current preparation. Send the changed parts of sparse bindings, including explicit removals, and restore full bindings after a break and at the start of each eye.
* **Wake the world worker promptly.** Check for new work with the publisher's mutex held, then upload outside the lock and recheck the GPU immediately. During an early rendering window the worker can wake on completion of the current builder. The original deadlines, GPU allowance and single in-flight pair still apply. The display thread never waits on this builder.
* **Receive GPU completion notifications.** The world worker uses [Direct3D Flush1](https://learn.microsoft.com/en-us/windows/win32/api/d3d11_3/nf-d3d11_3-id3d11devicecontext3-flush1) when available. It replaces an idle poll of up to one millisecond with a wait on the event. The renderer releases the publisher's lock first. A late event only causes another check. Both eyes are still published together after their original completion query succeeds. Unsupported contexts fall back to ordinary flushing.

There are no new user controls, no added frame interpolation, no change in requested eye resolution and no changes to visibility or detail rules. The generated fixed stereo shader header matched the control byte for byte.

## What was measured

The live game ran in the Wizard’s Tower on a stationary character. The timing host drew both eyes on the GPU with simulated head circles, wide turns, lean and steering at 60% resolution (1821 × 1821 per eye). Each group followed the same order, Fixed at 90 Hz, Orbit at 90 Hz, Orbit at 80 Hz and Fixed at 80 Hz. Measurements cover seconds 4–30 of each 30-second take. All groups used the independent world renderer. The two controls used the 0.9.51.25 source at `9ffd9d5`.

A new game frame, a new world capture, a new stereo render and a new headset submission are different events. One scene can supply several renders with newer poses. The display can then use a rendered pair several times with updated head tracking. Scene age includes time spent reusing a scene. These measurements exclude headset streaming and do not measure physical motion-to-photon time.

## Results across launches

Each row combines four takes. Age is measured in milliseconds. The last column counts samples with eligible meshes and zero reuse. The number of draws includes the retained scene. A larger number does not necessarily mean more objects were visible.

| In order of launch | Draws | Game frames/s | Stereo renders/s | Fresh scenes/s | Median pair age | Median scene age | P95 scene age | Zero reuse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Original | 759 | 33.60 | 39.19 | 24.33 | 35.96 | 101.62 | 152.50 | 22 |
| CPU, mesh and worker changes | 803 | 36.06 | 36.78 | 26.63 | 39.54 | 100.50 | 140.01 | 0 |
| Plus texture pool changes | 991 | 35.52 | 33.90 | 24.42 | 43.69 | 113.25 | 159.75 | 0 |
| Original repeated | 755 | 36.88 | 38.28 | 26.88 | 37.64 | 98.00 | 137.50 | 18 |

The original varied by 2.55 fresh scenes/s between launches. The candidate removed the periodic loss of all reuse in these samples, but the mean mesh hit rate remained around 92–94%. There is no basis here for claiming an overall frame-rate increase. The added texture pool dropped new allocations from 21.4 of 483 textures to 11.3 of 589 per sampled scene. Neither candidate reported a failed texture transfer. The controls predate the texture counters.

For a secondary comparison, divide each take into one-second windows starting at seconds 4 through 29. Compare each window with the same second, mode and refresh rate from either control. Accept mean draw counts within 10% of the candidate, averaging controls when both qualify. This matches 97 of 104 windows in the first candidate and only 21 of 104 with the expanded pool. In those first 97 windows, mean decode fell from 6.65 to 5.84 ms and builder time from 9.55 to 7.92 ms. Stereo renders still fell from 38.24 to 36.61 per second. The number of draws alone cannot control for the effects, lighting or players in view.

## Alternating GPU notifications

For the fifth launch the timing host alternated polling and notifications in the same process. All six takes used the expanded storage policy. This reduces the time between alternatives. Other players and GPU load can still change. The gap count includes intervals above 1.5 display periods during the timed window.

| Mode and target | Wake method | Draws | Stereo renders/s | Fresh scenes/s | Median pair age (ms) | P95 scene age (ms) | Long gaps |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Fixed 90 Hz | Poll | 926 | 36.25 | 26.20 | 40.91 | 149 | 0 |
| Fixed 90 Hz | Event | 826 | 39.94 | 24.47 | 35.72 | 144 | 3 |
| Orbit 90 Hz | Event | 812 | 38.86 | 27.82 | 36.78 | 134 | 0 |
| Orbit 90 Hz | Poll | 806 | 37.59 | 27.24 | 39.32 | 133 | 1 |
| Fixed 80 Hz | Poll | 803 | 38.06 | 26.47 | 37.75 | 136 | 0 |
| Fixed 80 Hz | Event | 798 | 36.90 | 27.21 | 38.74 | 147 | 1 |

At 90 Hz notifications helped pair delivery in both tests. At 80 Hz they cost 1.16 renders/s and the median pair was 0.99 ms older. The worker counted 3,406 event wake-ups on 3,491 event-enabled flushes over the three complete takes. The candidate remains a test build pending a longer physical headset check.

### Final candidate versus the original

For an equal mix of modes, compare the three event-enabled takes with both original groups, using only Fixed 90 Hz, Orbit 90 Hz and Fixed 80 Hz. Each full take has equal weight. The extra rows below compare equal seconds within those same paths, applying the tolerances to the **candidate** draw count. These comparisons reuse the same data. They are sensitivity checks and not additional trials.

| Comparison | Seconds matched | Fresh scenes/s, original → candidate | Stereo renders/s, original → candidate | Median scene age in ms, original → candidate |
| --- | ---: | ---: | ---: | ---: |
| All three paths | All 78 | 25.63 → 26.50 | 38.91 → 38.57 | 100.42 → 99.67 |
| Within 5% | 41 | 24.04 → 27.10 | 38.51 → 38.70 | 105.94 → 98.46 |
| Within 10% | 61 | 24.38 → 26.94 | 38.71 → 38.72 | 103.72 → 98.25 |
| Within 15% | 71 | 25.03 → 26.61 | 38.72 → 38.89 | 103.31 → 99.67 |
| Within 20% | 77 | 25.23 → 26.50 | 38.88 → 38.62 | 102.35 → 100.60 |

In the 10% comparison, mean upload time fell from 4.11 to 3.61 ms and building the stereo draw list fell from 9.45 to 8.52 ms. These stages can overlap. Fixed 80 Hz alone matched 17 of 26 seconds and delivered 27.89 versus 27.92 fresh scenes/s, and 37.62 versus 37.63 stereo renders/s. This is effectively flat. No claim of a general FPS gain follows from the matched subset.

Across all 22 takes, including warm-up, the simulator reported 61,128 GPU completions for 61,128 submitted display frames. The 48,879 measured display samples had no unprojected frames and 17 long intervals. The motion test detected no held steering steps. Rotation-only lens checks still missed some edge directions during rapid turns. At 80 Hz Fixed with notifications, 3 frames also missed an interior sample. The check measures angular overlap, not every disocclusion or missing pixel.

## Isolated checks

The final run passed all 51 selected renderer, device and installer checks. The timing and stereo analysis tools passed 12 unit tests. The standalone installer passed its local verification. The regular 0.9.51.25 installation and saved settings were verified after all live runs. The new installer is a separate candidate.

* In the alternating constant-page fixture, 512 pairs required 3 maps instead of 641. In a stress case with 1,300 almost-identical constant buffers, packing fell from 10.8–13.5 ms to 0.21–0.22 ms. Both cases deliberately target bad input patterns.
* Sparse binding tests touched 86% fewer texture and sampler slots but issued more calls. Submission plus flush measured 0.83–0.85 ms versus 0.90–0.99 ms in that fixture. Dense cases varied. Hardware comparisons of the test geometry checked color and depth for both eyes.
* Two shader experiments matched test pixels but did not earn a place in this build. Gathering depth took 0.8–5.1% longer. Skipping empty lighting masks helped some grids and hurt others. Neither edit is active.
* The first 51-check run ended with an abnormal exit in the software GPU timing fixture. It passed immediately in isolation. The fixture now joins its simulated headset thread on exceptions, checks both fence calls and flushes its progress output. This makes a repeat diagnosable. The original exit had no diagnostic output, so its cause remains uncertain. These changes only affect the test executable.

## Reproducing the comparison

Use the [guarded motion host](SmoothHeadMotion.md#reproducing-the-check) in a separate build. See [storage requirements](RecordingStorage.md). Use `worker`, a numbered `pan` marker for each take, `orbit` for the middle two, and numbered `eighty` markers for the last two. Keep the game, resolution, map, character, zoom and graphics settings the same. Save each group privately before starting another. The normal player installer excludes the motion host.

```powershell
python -B tools/SceneTiming.py --summary (Get-ChildItem .\pace-*.tsv).FullName
python -B tools/MotionTiming.py --pan --coverage (Get-ChildItem .\pace-*.tsv).FullName
python -B -m unittest discover -s tools -p TestSceneTiming.py
```

The summary takes equal-weight means across runs, including the mean of the individual percentiles. It totals long intervals, cold samples and reversals and takes the worst reported tile loss. Missing counters stay unavailable. Reuse counts sample recent work and are not an independent tally of every GPU operation. An actor clock may be absent during a turn, so pose advances should only be compared with similar coverage.

For the six-take experiment, set `worker`, `pan-01` through `pan-06`, `eighty-05`, `eighty-06`, `poll-01`, `poll-04`, and `poll-05`. Use `orbit` only for takes 03 and 04. Polling controls are available only in the measurement host. Check the `eventPairs` and `eventWakes` columns before treating a run as event-enabled.

From the source root, set `$trial`, `$first` and `$last` to the directories containing the six-take experiment and the two original groups. The caller must match the mode and camera path. The tool checks the renderer, eye size and refresh rate.

```powershell
python -B tools/CompareSceneTiming.py --tolerance .10 `
    --pair "$trial/pace-02.tsv" "$first/pace-01.tsv" "$last/pace-01.tsv" `
    --pair "$trial/pace-03.tsv" "$first/pace-02.tsv" "$last/pace-02.tsv" `
    --pair "$trial/pace-06.tsv" "$first/pace-04.tsv" "$last/pace-04.tsv"
```

## Game resolution

The [Native and Subsample comparison](DisplayCompatibility.md#true-vr-measurement)
uses the same scheduling changes for every take. Cutting GW2's world image
to 49% of the pixels improved new stereo delivery by 4.3% during turns in
the hall. It also reduces detail available for lighting and effects. The
player build leaves Render Sampling unchanged.

## Next checks

1. Repeat Fixed 80 Hz with the physical headset while moving and steering. Measure delivery gaps, player pose coverage, rapid reversals and the age of new scenes separately. Use a longer route and alternate the build order.
2. Compare identical, privately recorded draw lists. Live draws varied by more than the CPU savings. Check color and depth at both eyes around foliage, transparent effects, and moving characters.
3. Trace the cost of lighting, effects, and GPU contention when frame delivery slows. Keep the current shader output and scene boundaries as the reference.
