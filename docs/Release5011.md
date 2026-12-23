# True VR Mode 0.9.50.11

## Character animation during scenery updates

The headset can keep showing the world from a new angle while the character seems frozen. This build lets a complete character update on the meshes already in view. Both eyes use that update together.

**The measurements below use a simulated headset and the D3D11 software renderer. The new build still needs a live headset test.** GW2 determines which poses exist. Slow game frames or a slow GPU can still limit motion.

## Against the build used in the last Steam Frame session

The earlier [0.9.50.6 source](https://github.com/gkoogz/GW2VR/commit/057e747495ab0dd69ad80b992d7da33c3b762219) and 0.9.50.11 ran the same simulated head motion and linked character. With 68 ms added to scene availability and 31 ms to pose availability the 11-part character went from **4.97 to 20.36 pose changes per second**. With more draws in front of the player it went from **4.61 to 17.32**. With a deliberately slow 400 ms scene delay and a 60 ms pose delay it went from 1.97 to 25.00. These figures measure whole builds, including previous changes to view registration, lighting and timing.

Numbers below run from **0.9.50.6 → 0.9.50.11**. Each row has four runs per build, about 20 seconds measured per build after warmup.

| Test | Delay (ms) | Character/s | Stereo pairs/s | Producer posts/s | Scenes/s | Holds ≥100 ms | Holds ≥200 ms | Longest hold (ms) |
|---|---|---|---|---|---|---|---|---|
| 11 parts | 68 / 31 | 4.97 → 20.36 | 17.54 → 26.03 | 20.27 → 25.93 | 4.97 → 5.77 | 102 → 2 | 53 → 0 | 281.08 → 134.23 |
| Crowd | 68 / 31 | 4.61 → 17.32 | 17.34 → 18.17 | 16.00 → 26.38 | 4.46 → 6.07 | 88 → 13 | 59 → 0 | 363.51 → 128.62 |
| 18 parts | 68 / 31 | 5.07 → 19.53 | 17.48 → 26.16 | 19.32 → 24.12 | 4.92 → 5.63 | 101 → 9 | 53 → 0 | 341.9 → 129.53 |
| 11 parts | 400 / 60 | 1.97 → 25.00 | 26.28 → 29.89 | 30.51 → 29.54 | 1.97 → 2.00 | 37 → 1 | 37 → 0 | 565.66 → 117.57 |
| Crowd | 400 / 60 | 1.93 → 19.14 | 25.80 → 21.38 | 23.67 → 31.69 | 1.93 → 1.99 | 38 → 7 | 40 → 0 | 727.09 → 129.87 |
| 11 parts | 0 / 0 | 6.31 → 23.01 | 14.39 → 23.61 | 18.28 → 24.70 | 6.11 → 8.25 | 124 → 0 | 0 → 0 | 191.23 → 96.68 |

A post is one iteration of the simulated game thread. Both builds run that loop independently of the headset. The timing test uses the production capture and stereo paths, a simulated runtime with synchronous image sampling, and simple synthetic models. Wall time includes software rendering. A hold can cross a threshold in the warmup and another one after measurement starts. The rate of submitted pairs includes views with unchanged poses.

The crowded test adds 127 skinned bindings and 185 props before the 11 player parts. The 16 camera references bring it to 339 submitted bindings. These are individual draw workloads. Each simulated bystander uses a simple mesh. A separate saturation test attempts 400 extra skinned bindings. It requires a complete player and a large ordinary transfer, even when the total exceeds the normal 384-row and 6 MiB limits.

The archive was instrumented for this test. Its renderer and decision rules were kept intact. The fixture, simulated runtime, pose counters and delay controls were backported so both versions could expose comparable data. The [48 observations](PlayerTrace5011.csv) preserve 8 older runs where no independent animation reached the eyes and one older crowded run where the number of character changes did not exceed the scene count. These measured failures remain in the totals. Every one of the 2,916 new measured stereo pairs had every linked player part. There were no disagreements between eyes, mixed samples or changes in reverse.

The additional work has a cost. In the crowded test with a 400 ms delay, character motion improved substantially but the stereo rate decreased from 25.80 to 21.38 pairs per second. The 68 / 31 crowded case saw a smaller increase in stereo rate than in character rate. The simulator reads eye images synchronously and its frame times differ from those on a physical device.

The simulated screen uses 268 × 240 per eye. The character strafes under a rotating view. On two of every three intermediate posts the final camera moves up 8 cm relative to the camera used to draw the actor. A separate negative test supplies contradictory evidence. The simulation controls the point at which D3D11 queries become available. The shipped DLL contains no artificial delays.

## Three ways a character used to stall

1. **Starting a scene.** The very frame that began a scenery refresh lost its separate animation update. [AnimationCapture](../tests/AnimationCapture.h) can now take a small, independent copy from the same draws for the existing scene. This only runs on a directly consecutive capture with a known player and a reference older than 120 ms. It uses the existing staging ring and skips the copy if there is no room.
2. **Waiting for scene data.** The new torso and clothing could already be available while the renderer waited for unrelated depth or texture data. After 96 ms the add-on can verify the frame against the currently visible player group. It checks the camera, linked draw identities, streamed indices, sizes and player-relative bounds. Only matched nearby parts can go through this early path. An ambiguous or incomplete body cannot displace the last complete one.
3. **Changing scenes.** [AnimationFrame](../tests/AnimationFrame.h) keeps one verified early pose for the next scene. The incoming mesh table must confirm the same links before either eye can use it. A conflicting camera, changed attachment, invalid lens, invalid time or excessive travel rules out a pose. [AnimationPair](../tests/AnimationPair.h) uses both the new table and the preceding one to check the handoff.

The age of a mesh table and the age of an animation sample are independent. A directly verified live draw can use an older table for up to 1 second within the same scene or its immediate successor. It still needs a fresh pose. The normal limit is 120 ms and the first eligible late check can reach 160 ms. Unverified data never receives the extended time. See [animation safety checks](Animation.md).

## Choosing representative delays

The most recent available movement sample from a real Steam Frame session was on 0.9.50.6. Fifty intervals recorded movement. The median of their average waits from scene fence to readback was 67.775 ms. The old log did not record individual pose waits. A separate timing review found 72 older capture sets with aligned timestamps, 60,555 stereo pairs, 34,163 pose transfers and 4,832 measured scene transfers. The median of the individual recordings’ median pose waits was 31 ms. The corresponding scene fence delay was about 20 ms.

The 68 / 31 test combines those independent measurements. The 20 / 31 test represents the earlier timing. The longer delays explore how the software fails under pressure. Neither the source GPU load nor the exact movements of a particular session are reproduced. The logs and user images stay local.

In 27 of the 50 movement intervals, the average linked group rounded to 11 parts including four streamed parts. The upper end reached 18 and five. These are player-near draw counts. Another nearby object can contribute to a group. The benchmark uses these counts with original, simplified shapes.

## What is covered

* The Windows x64 Release build passed 84 selected CTest checks and 112 Python checks. The C++ checks use offline data or the D3D11 software device. Hardware stress tests were excluded.
* In 16 additional moving HUD runs, the label marker appeared in both eyes in all 3,089 measured pairs. The confirmation marker appeared in both eyes in 1,340 pairs with 346 transitions. The first pairs after 28 injected 260 ms delays retained the marker. These tests check presentation of synthetic markers. They do not exercise live WvW or inventory hit tests. In the separate crowded HUD profile, one 365 ms pause spanned an entire stereo submission with no repeated pose. This hitch is still under investigation.
* [MaterialTests](../tests/MaterialTests.cpp) compares eye images against independent rebuilds. Six cases specifically cover a new arrival during a repeated clock tick, including if the renderer has already rejected it. They test the 160 ms limit, a non-live frame, and invalid travel. A stale or previously rejected pose gets no extra chance from matching a timestamp.
* Short indexed draws can reference the far end of a dynamic vertex buffer. After detecting missing pieces in this case the renderer now inspects the rest of a small binding when it fits. The sparse fixtures cover both 11-part and 18-part groups. The extra inspection budget across the whole scene is 768 KiB within the existing 12 MiB limit. See [PlayerGeometry](../tests/PlayerGeometry.h).
* The ordinary log now records durations between Nexus PostRender callbacks in projected play. Compare the count per second on the game thread, pose changes and stereo pairs separately. The longest character hold includes its repeated-pair count and largest gap, even across adjacent reporting windows. See [how to read the measurements](Animation.md#checking-player-updates-in-a-game-session). Tests with an older session confirmed that absent measurements are reported as unknown.

## Repeating the checks

For a direct comparison to 0.9.50.10, build the Windows x64 Release test target **WorldTransitionTests** for each version separately. The original 0.9.50.10 test executable supports the two-part case. The two larger fixtures require the corresponding 0.9.50.11 test harness with the newer transfer counters and assertions removed from the control. The comparison script runs WARP only, saves both outputs and fails on missing or inconsistent stereo parts. It reports an old-build stall separately when both intervals completed but no pose could be animated. It fails if this happens on the new build. Use a fresh output directory for each comparison. The final command exports the warmed measurements and the startup maxima.

```powershell
python tools/ComparePlayerTiming.py .\motion-results --run .\before\WorldTransitionTests.exe .\after\WorldTransitionTests.exe
python tools/ComparePlayerTiming.py .\motion-results
python tools/ComparePlayerTiming.py .\motion-results --csv
```

To check the larger characters, repeat the comparison in fresh directories with `--outfit layered` or `--outfit heavy`. The 0.9.50.11 test executable can also be run on its own. The optional `--timeline` argument prints one line per measured pair after the graphics worker has stopped. It records elapsed milliseconds, a changed-pose flag, a fresh-scene flag, the number of linked parts and how many received independent animation.

```powershell
.\WorldTransitionTests.exe --warp --strafe-layered 68 31 --timeline
.\WorldTransitionTests.exe --warp --strafe-busy-hud 68 31 --timeline
.\WorldTransitionTests.exe --warp --strafe-saturated 400 60
.\WorldTransitionTests.exe --warp --strafe-hud 68 31
.\WorldTransitionTests.exe --warp --strafe-hud 400 60
```

## In the headset

Leave GPU tuning as it is. For the first comparison choose **Ctrl+Alt+V → Settings → Eye resolution → 60%** and apply. Leave **Adapt world resolution to GPU load** enabled. Installation preserves the saved size.

Compare a straight run with strafing while holding the right mouse button and turning the headset. Open and close the inventory, move the pointer across its edges, then open and cancel a confirmation. The previous [HUD and pointer changes](Release507.md) are included. GW2 decides the actual target of a click.

For a subsequent session run `python tools/MeasurePlayer.py <path-to-Nexus.log>`. Read the movement group separately from idle periods. The new player transfer counters list visible poses from the scene boundary, before scenery was ready, and beyond the ordinary mesh table limits. They can overlap. Detection uses nearby linked geometry. The add-on does not identify an avatar by account or character name.
