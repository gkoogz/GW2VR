# GW2VR 0.9.51.6 candidate review

The [original handover](../HANDOVER.md) describes the build at `0009df1`. These notes cover the subsequent quality branch. The real headset, the game with a simulated headset and the synthetic rendering tests are different sources of evidence. Results from one do not establish how the others feel.

## Release boundaries

* `work/vr51-quality` contains the headset candidate, installation tools, automated checks and readers for local recordings.
* `work/vr51-rig` combines that source with the test headset. Its DLL is for supervised development only. Never package it or leave it installed between tests.
* `work/vr51-controls` is a separate steering experiment. The candidate retains the existing steering until the reversal cases and in-game behavior are understood.
* The installed 0.9.51.5 build uses the standalone loader. Keep a verified copy of its DLL and settings. Do not add another copy as a Nexus add-on.

## Original test failures

I built both handover snapshots with the same SDK, Release settings and fresh shaders. The software D3D11 device is WARP. The original 0.9.51.5 Lab check did not exercise the new picture order. Its head-thread test could also fail during material preparation. Its head-thread world test passed in isolation. The order failure in the original 0.9.51.6 test was reproducible.

| Area | What changed | What constitutes a pass |
| --- | --- | --- |
| Image acquisition | Exercise the comparison independently after an actual, graded scene is visible. Account for the world fade. | Both orders hand over real images. Compare both eyes byte for byte and reject a comparison with zero late handovers. |
| Smooth head motion | Start the GPU deadline when commands have actually been issued. Use one WARP worker per paired device. Finish pending pairs before reading the report. | A slow CPU submission does not consume the GPU wait budget. The GPU still has its original two-second limit. |
| Return to the world | Retire the old renderer without cancelling the user's True VR request. Keep an explicit Depth Mode selection. | Return from Depth Mode, the map and a rebuild with a fresh scene. |
| Player readback | Record ring occupancy and the recovery milestones if the next pose cannot arrive on time. | The existing 120 ms expiry rule still applies. No stale pose receives a new timestamp. |
| Sky | Run full-length motion, edges, exposure and occlusion checks independently on hardware. The original full command remains available. | Each group keeps its image comparisons and 60-second limit. The two exposure runs each include 160 pictures per variant. |

## Reading performance correctly

The saved 0.9.51.5 Steam Frame session contained 121 full foreground intervals. In those intervals the log shows about 41.4 stereo pairs, 37.6 game frames, 30.2 distinct player poses and 12.2 new complete worlds per second. Windows that lost focus or crossed focus boundaries are reported separately. These are observations of the old version under one workload.

The old player CPU and part counts were divided by the number of pairs that moved. One report listed 34.71 ms on three moving pairs, with 204 shown pairs in the same interval. That corresponds to roughly 0.51 ms per shown pair. The new counter tracks the actual number of pose setups and eye submissions independently. Held pictures and replays contribute no new measurements. A mixed moving and stationary regression case checks both denominators.

The player log describes data submitted to the renderer. Even when both eyes get a single coherent pose, it can be offset from the moving camera. Keep frame cadence, game captures, character poses, image acquisition and the headset's display refresh separate.

## Measuring movement

The earlier test rig wrote the last completed scene ID during the current left-eye rendering pass. The new format ties the ID and the camera fit to the scene actually being drawn. For an older recording, the reader uses the next consecutive record to recover the ID. Missing frames, long pauses and the end of a take remain unknown. Across 27 archived clips with 1,137 pairs, all 321 observable source-camera changes agreed with the recovered scene boundary. This checks labeling only.

A stationary-headset regression reproduces a recorded camera jump beside a wall. The view correction uses the consensus of scene draws and leaves the avatar in place. This is separate from the unresolved movement of the player's body during a run.

* `tools/measure/light/visibility.py` tracks the observed surface of an earlier frame in the new eye. Inspect suspected losses against real occluders, recording edges and changes of scene.
* `tools/measure/hop/body.py` measures the visible depth of three height bands. Check for nearby scenery or moving clothing in the crop.
* `tools/measure/hop/patches.py` checks whether separate parts of the actual submitted player move together. It uses only optional measurements from the rig. Never compare draw tags across a new scene. Occluded parts can move without being visible.
* The rig's `tests/rig/MEASURE.md` describes the recording format, boundary captures, copy census and limitations. Keep recordings, chat, game logs and local installation files private.

## Color and image stability

A full-length Radeon exposure test showed a two-code change in a sky region that should stay still. The software renderer stayed within one code. Increasing intermediate precision removed the change but increased memory use. The candidate keeps the existing textures and render passes. The display curve reconstructs source codes only for an unfiltered, 8-bit sRGB read. It preserves interpolation when scaling, accepts continuous floating-point input and rounds the result at the 8-bit target.

In the hardware check the largest step in the finished sky fell to one code at night and zero by day. The independent color check covers both RGBA and BGRA, every 8-bit channel value, half-float input, scaling and unchanged target alpha. The largest deviation from the expected code before final rounding was 0.00003 on hardware and 0.00004 on WARP. A real skyline, foreground foliage, alpha effects and rapidly turning heads still require visual review.

## Validation and release checks

The simulator and headset builds at `63f370e` contain 46 identical shader programs totaling 2,660,672 bytes. Restart a fresh process before checking different DLLs. Run the package checks separately from gameplay.

```text
ctest --test-dir BUILD -j 1 --output-on-failure
python -B tools/measure/test_analysis.py
python -B tools/measure/team/check-shaders.py --same HEADSET_BUILD RIG_BUILD
```

The three failures in the incoming report passed together in a full run after the corrections. That run still had a timeout in the sky tests and one missed player readback deadline. The player check passed on retry. The sky issue led to the color work above. Keep both the first run and retries in the record. Do not use concurrent workloads to estimate game frame rates.

The normal headset build keeps the existing image order. A developer can request one comparison by putting an empty regular file named `image-order-0.9.51.6.once` beside the active settings **before startup**. The first eligible foreground world renames it to `image-order-0.9.51.6.used`. An existing used marker prevents another claim. The request does not enable screenshots. The rig uses its own control file and ignores this marker.

1. Rehearse the [nine-minute order comparison](handover/1-late-image-rehearsal.md) using the separate rig. Check both eye transitions, map recovery and pauses outside the foreground. Keep body sampling and copy accounting off during timing comparisons.
2. Record standing, a short straight run, a turn and a stop at the same location. Compare both the player geometry and visible silhouette. Report missing samples rather than assuming the body was steady.
3. Compare the real headset at the same resolution and location. Track game frame rate, eye submissions, visible pose age and stalls separately. Check mouse steering, head motion and strafing together. Verify the pointer before and after a drag and test a real ground cast.
4. Restore the previous DLL and user settings after each rehearsal. Keep experiments separate until they hold up in the game and on a physical headset.
