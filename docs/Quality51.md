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

## Live rehearsal in Lion's Arch

These measurements used GW2 itself with the separate OpenXR simulator. The initial per-eye size was 1822 square, with a 90 Hz clock and adaptive sizing. A pair counts one submission for both eyes. The number of distinct worlds and poses can be much lower. Streaming, compositor behaviour and physical comfort require a separate headset check.

* The image-order rehearsal ran through the full sixteen minutes. Of 194 timing windows, 11 were excluded. The eight comparable blocks all used 1822. The established order produced 87.23 pairs/s and the alternative 86.32. The median of paired differences was −1.12 pairs/s, with an estimated 95% interval from −2.14 to −0.09. Keep the established order. These results do not establish a benefit on a physical headset.
* During that run, opening the world map suspended geometry. The transition back to world was followed by the stereo resumption log 24 ms later. Images showed the world, then the curved map, then the world again. This check did not exercise a waypoint load.
* A second 9½-minute run exposed the distinction between world stability and animation. On a straight run, 32 of 178 matched body samples moved together by more than 10 cm and 31 visible-depth changes crossed the threshold. With simulated head motion there were 28 of 181 and 19 respectively. The optional motion smoothing reduced this to 2 of 176 and 4, with the cost of raising mean pose age from about 30 ms to 51 ms. Leave this opt-in. The settings menu in these early movement runs prevented simultaneous native camera steering. Treat those samples as avatar evidence only.
* The first joint-only experiment improved one straight run with head motion from 21 of 169 matched changes to 4 of 164. The depth measurement fell from 18 to 10. That missed the target of halving both counts. The two tests catch different problems and need separate reports.

## Running while the game camera follows the headset

The reported position can repeat while the pose moves, then jump ahead a second time. The player and the carried equipment have to move as one. Compare matched joint rows in several confirmed player draws and project the common translation on the horizontal direction of actual travel. Independently rotate the old camera arm into the new view and compare the remainder with the same pose change. Ignore zoom and wall motion without movement in the body. Apply one bounded offset to the body, including carried rows from the original game frame. The pose stays on its existing clock. No new frame is queued.

An attended in-game trial in Lion’s Arch used the same 14.8° simulated head sweep for each short movement. The game camera turned 15.7°–20.4° according to the recorded view matrices. The settings panel closed when the click was accepted, so this time the camera really did move. These are independent runs, with other players nearby. The second forward segment was farther along the road. “Draw” counts are synchronous shifts over 10 cm along the path in matched player parts. “Depth” requires agreement across the visible waist, chest and head in the left eye. Reported p95 is of the matched draw shifts. The two counts have different denominators.

| Input | Distance | Draws over 10 cm | Depth jumps over 10 cm | p95 | Mean pose age |
| --- | ---: | ---: | ---: | ---: | ---: |
| Forward, control | 11.92 m | 37/157 | 28/237 | 20.66 cm | 23.2 ms |
| Forward, corrected | 11.52 m | 2/162 | 1/225 | 4.30 cm | 23.8 ms |
| Right, control | 5.49 m | 8/163 | 1/244 | 10.74 cm | 22.9 ms |
| Right, corrected | 5.49 m | 0/164 | 0/244 | 2.11 cm | 26.3 ms |
| Left, control | 5.49 m | 6/155 | 0/217 | 10.05 cm | 22.0 ms |
| Left, corrected | 5.49 m | 0/158 | 0/244 | 2.20 cm | 22.1 ms |
| Back, control | 3.20 m | 0/162 | 0/244 | 6.32 cm | 23.5 ms |
| Back, corrected | 3.20 m | 0/163 | 0/244 | 2.30 cm | 24.3 ms |
| Standing, corrected, 31° sweep | 0.00 m | 0/159 | 0/244 | 0.11 cm | 22.9 ms |

A forward outlier occurred when a 79.4 cm advance arrived after the body had already moved. Both the camera and the median joint displacement showed over 43 cm of correction. The original bound rejected both. The next revision allows a larger repayment only on an existing lead, with corroboration, and centres decay across the interval. The 35 cm absolute cap still holds. Test this revision separately from the earlier live table. These runs did not include a simultaneous physical mouse drag or a physical headset.

## Independent pan while moving

The next test kept the 14.8° head swing and added a second, reversing movement of the seated view. The pan enters after the physical mouse is read. It goes through the view calculations and camera steering with a real moving character. It does not test grip engagement, button release or how the physical mouse feels. The game camera moved 17.0°–20.8°, and the independent pan measured from the player and observer spanned 32.5°–33.2°. One reference run without the pan reported 0.0° there. These trials used Fixed Mode, with the optional motion smoothing off.

| Input | Distance | Draws over 10 cm | Depth jumps over 10 cm | p95 | Mean pose age |
| --- | ---: | ---: | ---: | ---: | ---: |
| Forward, control | 11.91 m | 29/154 | 37/226 | 19.10 cm | 21.3 ms |
| Forward, corrected | 11.92 m | 0/169 | 0/215 | 4.23 cm | 25.1 ms |
| Back, control | 3.20 m | 0/156 | 0/244 | 6.49 cm | 20.8 ms |
| Back, corrected | 3.20 m | 0/159 | 0/244 | 2.32 cm | 22.2 ms |
| Right, control | 5.49 m | 11/167 | 0/238 | 11.69 cm | 22.8 ms |
| Left, corrected | 5.49 m | 1/166 | 0/220 | 4.49 cm | 23.1 ms |

The strafe comparison here reverses direction. See the previous table for same-direction trials. The threshold counts measure changes between samples. They cannot measure a constant offset or prove an absence of small judder. The left-eye depth probe omits uncertain matches. In particular, 215 samples in the second run is fewer than 226 in the first. Keep both denominators and the independent draw measurements.

## Where the GPU time went

`tools/measure/headset/session.py` matches the Card report to the stereo interval by serial number. The report excludes mixed ordering, missing pictures, unmatched sample durations or pair counts, missing clocks and incomplete totals. The tool separates background and foreground windows. The two GPU brackets can overlap, and CardLedger gives the overlap to the eyes. Time outside the brackets is neither a utilization reading nor a direct measurement of streaming cost.

| Plaza run | Comparable foreground windows | Game (ms/pair) | Eyes (ms/pair) | Outside both (ms/pair) |
| --- | ---: | ---: | ---: | ---: |
| 1 | 261/270 | 3.59 | 7.68 | 0.19 |
| 2 | 111/112 | 3.33 | 7.73 | 0.21 |
| 3 | 56/57 | 3.70 | 7.21 | 0.29 |
| 4 | 106/107 | 3.72 | 7.19 | 0.25 |
| 5 | 116/117 | 3.85 | 7.03 | 0.26 |

These are medians of each share normalized by the submission rate in the corresponding five-second window. Each run includes movement and some intentional diagnostic captures. They do not represent a controlled comparison between builds. The original 10–13 ms question remains open for the physical headset. The same division of time can be read from its next session with this instrumentation. The discrepancy did not occur at the same scale in these 60% simulator runs.

## Loading and transfer costs

The owner of a scene does not need to compile each material layout during play. Two initial scene builds spent 886 and 779 ms in layout preparation out of 988 and 839 ms overall. The builder runs asynchronously. Its duration alone does not measure the time the headset was stalled.

`BakeMaterials` asks the regular linker to compile geometry programs from synthetic vertex outputs during the build. Only common interface widths are specified. The compiler chooses register packing. Every hit requires the actual ordered semantic, type, slot, component mask and current/history use to match. Reflection verifies the complete material input, output and constant-buffer contract again. A new signature still uses the dynamic compiler. No game programs, textures or recordings are distributed.

The 119 entries matched all unique layouts observed in one plaza session. `MaterialBankTests --repeat` alternates measurement order and compares each byte of every program to an independently populated dynamic cache, on batch and direct paths, with extra unknown layouts in both modes. Six runs with other checks active took 3.14–4.06 ms for 119 built-in entries and 1493–1922 ms for dynamic compilation. This is an isolated preparation test, not a frame-rate prediction. The table contains 816,232 bytes of programs. Keep it bounded and check real fallback counts before expanding it.

The light transfer also has a smaller staging path. A BC1 block is already eight bytes. Carry those exact bits through a supported shared pair of 32-bit integers, preserving the old path when either device cannot share that format. At 2048 square this halves staging from 8 to 4 MiB. Software and hardware checks compare even non-finite bit patterns. A separate local transfer test measured about 350 to 271 µs. This does not change the original lighting compression or discard any pixels.

In a subsequent 47,840-interval session the first 167-draw build found all 19 requested signatures in the library. Preparation took 1.87 ms and that whole build took 66.74 ms. Other sessions had different draw lists. Over the run, 91 of 110 cache additions were built in. The five most expensive builds after the first spent 158–182 ms on programs. The rig counted 101 intervals over 22.22 ms, including deliberate diagnostic readbacks. The mean interval was 11.22 ms and the mean world age 47.4 ms. A higher submission rate than world rate is normal.

The 19 observed misses bring the next library to 138 synthetic signatures and 944,696 bytes of programs. Rechecking the full reflected keys of this run finds 113/113 in the new bank, versus 94/113 before expansion. Six alternating byte-equality checks took 3.62–5.20 ms for those 138 programs versus 1713–1823 ms when compiled dynamically. These figures cannot guarantee coverage of new content.

## Bright sky and unprepared materials

A paired sky recording gave us a small, bright crescent viewed when the game camera was looking up. After the camera lowered, the already observed crescent turned into a bright square in the uncovered part of the headset. The previous rule for reclaiming a broad patch of sky treated compact radiance as useful across an entire coarser texel. The fix carries brightness variance and its relationship to age in the existing sky history, so local detail and a stale exposure boundary receive different filtering. It does not use a celestial-object name, colour, shader ID or map ID.

In the archived two-view replay, the original shader kept 1,263 of 1,418 reference bright samples and lit 13,560 of 137,261 surrounding samples above the spill threshold. With the fix, 1,418 remained and 86 surrounding samples crossed that threshold. The replay starts from the two captured source views. The original continuous-session image was worse than the two-view baseline, so these numbers are specific to replay. Directional sky missing from all available views and a dark stamp introduced during transparent-layer separation are different problems.

During further sessions, the renderer sometimes needed to compile the same input layout for use in history when the bank already had its live program. The expanded library at `90fde89` bakes 160 signatures in both uses (320 programs, 2,902,288 bytes). It reserves capacity for unseen dynamic links separately. Four archived sets of distinct interfaces match 119/119, 113/113, 129/129 and 170/170, including the extra colour input. The isolated byte comparison for the 320 variants took 11.55 ms using the bank and 6,162 ms compiling on demand. Check actual first-use times on each new map. This test measures total preparation work for the library, not the frame time or a guaranteed saving on a particular map.

## HUD after a missed display deadline

A short display stall can age both the scene and its corresponding HUD before the next submission. Within the existing bounded, single-pair recovery window, use the packet ages to decide whether both have expired even when the previous display itself was late. A map, identity or generation change still invalidates the pair. Seven isolated software runs showed 897 of 897 stereo probes with 43 late recoveries. This covers a stall case, not all causes of nameplate motion.

## Validation and release checks

The simulator and headset builds at `63f370e` contain 46 identical shader programs totaling 2,660,672 bytes. Restart a fresh process before checking different DLLs. Run the package checks separately from gameplay.

```text
ctest --test-dir BUILD -j 1 --output-on-failure
python -B tools/measure/test_analysis.py
python -B tools/measure/team/check-shaders.py --same HEADSET_BUILD RIG_BUILD
```

The three failures in the incoming report passed together in a full run after the corrections. That run still had a timeout in the sky tests and one missed player readback deadline. The player check passed on retry. The sky issue led to the color work above. Keep both the first run and retries in the record. Do not use concurrent workloads to estimate game frame rates.

A subsequent complete run at `9b472c1` passed all **199 of 199** tests in 1843.56 seconds. This was before the built-in material library and the optional stride trials. Ten focused checks of the later desk build passed, including the material library, shader linker, pose interpolation, scene recorder, rig host and movement guards. The revised software sky checks retained all motion cases.

At `579354f` the complete Release run passed **200 of 200** in 1769.84 seconds. This includes the 138-entry material bank, the revised stride calculation, the standalone tests and the installer. The fifth plaza run used matching shaders. Its 117 foreground windows gave median rates of 89.98 pairs, 71.75 game frames, 34.18 world updates and 57.59 active pose updates per second. In the six turning windows these were 86.33, 47.29, 24.46 and 45.43. The rig does not include headset transport. New material interfaces still caused long scene builds and the night test revealed a blurred square where a bright sky feature was previously visible.

The full headset build at `90fde89` passed **200 of 200** tests in 1,778.16 s, including the software sky run and installer round trips. All 46 fixed shader binaries (2,669,012 bytes total) matched the rig byte for byte. The standalone payload SHA-256 starts with `3EDBEDEC0EA64205`. The separately compiled rig passed 13 checks including a D3D11 left and right depth test across resolution changes. Its recording and experimental switches are not in the standalone payload.

The normal headset build keeps the existing image order. A developer can request one comparison by putting an empty regular file named `image-order-0.9.51.6.once` beside the active settings **before startup**. The first eligible foreground world renames it to `image-order-0.9.51.6.used`. An existing used marker prevents another claim. The request does not enable screenshots. The rig uses its own control file and ignores this marker.

1. When changing acquisition or submission again, repeat the [nine-minute order comparison](handover/1-late-image-rehearsal.md) using the separate rig. Check both eye transitions, map recovery and pauses outside the foreground. Keep body sampling and copy accounting off during timing comparisons.
2. Record standing, a short straight run, a turn and a stop at the same location. Compare both the player geometry and visible silhouette. Report missing samples rather than assuming the body was steady.
3. Compare the real headset at the same resolution and location. Track game frame rate, eye submissions, visible pose age and stalls separately. Check mouse steering, head motion and strafing together. Verify the pointer before and after a drag and test a real ground cast.
4. Restore the previous DLL and user settings after each rehearsal. Keep experiments separate until they hold up in the game and on a physical headset.
