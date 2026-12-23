# True VR Mode 0.9.50.11

## Character animation during scenery updates

The headset can keep showing the world from a new angle while the character seems frozen. This build lets a complete character update on the meshes already in view. Both eyes use that update together.

**The measurements below use a simulated headset and the D3D11 software renderer. The new build still needs a live headset test.** GW2 determines which poses exist. Slow game frames or a slow GPU can still limit motion.

## Against the build used in the last Steam Frame session

The earlier [0.9.50.6 source](https://github.com/gkoogz/GW2VR/commit/057e747495ab0dd69ad80b992d7da33c3b762219) and 0.9.50.11 ran the same simulated head motion and linked character. With 68 ms added to scene availability and 31 ms to pose availability the 11-part character went from **4.97 to 20.36 pose changes per second**. With more draws in front of the player it went from **4.61 to 17.32**. With a deliberately slow 400 ms scene delay and a 60 ms pose delay it went from 1.97 to 25.00. These figures measure whole builds, including previous changes to view registration, lighting and timing. The second comparison isolates the change after 0.9.50.10.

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

## Comparing the change from 0.9.50.10

Each number runs from **0.9.50.10 → 0.9.50.11**. The first two columns give total part count and added scene / pose delay in milliseconds. The two builds used the same simulated post sequence, rotating head and strafing character. Delay injection applies to GPU query availability only in the test executable. The harness runs two WARP devices at 268 × 240 per eye. It draws independent camera references and one of three test characters. The smallest has a skinned torso and one streamed attachment. The larger two have seven skinned parts with four streamed pieces or thirteen skinned parts with five streamed pieces. Each attachment uses changing dynamic vertex and index buffers. No GW2 assets are used for these fixtures. Waiting for a scene can free time for rendering extra views in this fixture. Compare the builds within a row.

| Parts | Delay (ms) | Character/s | Stereo pairs/s | Scenes/s | Holds ≥100 ms | Holds ≥200 ms | Longest hold (ms) |
|---|---|---|---|---|---|---|---|
| 11 | 0 / 0 | 22.68 → 23.02 | 23.72 → 23.72 | 8.14 → 8.12 | 1 → 0 | 0 → 0 | 117 → 96 |
| 11 | 68 / 31 | 15.08 → 20.10 | 26.14 → 25.83 | 5.73 → 5.77 | 103 → 3 | 0 → 0 | 128 → 105 |
| 11 | 190 / 120 | 11.77 → 24.09 | 28.53 → 28.57 | 3.34 → 3.33 | 75 → 1 | 7 → 0 | 222 → 118 |
| 11 | 400 / 60 | 2.14 → 24.48 | 29.71 → 29.80 | 2.14 → 1.99 | 43 → 2 | 41 → 0 | 560 → 124 |
| 18 | 0 / 0 | 21.32 → 21.70 | 24.16 → 24.28 | 7.57 → 7.56 | 3 → 0 | 0 → 0 | 120 → 98 |
| 18 | 68 / 31 | 14.40 → 19.23 | 25.82 → 25.90 | 5.83 → 5.68 | 84 → 5 | 0 → 0 | 158 → 124 |
| 18 | 190 / 120 | 10.58 → 19.64 | 28.56 → 28.46 | 3.43 → 3.24 | 82 → 9 | 9 → 0 | 353 → 157 |
| 18 | 400 / 60 | 2.14 → 20.57 | 29.36 → 29.11 | 2.04 → 1.85 | 40 → 7 | 40 → 0 | 563 → 153 |
| 2 | 0 / 0 | 21.21 → 20.43 | 22.51 → 22.37 | 9.41 → 9.42 | 0 → 0 | 0 → 0 | 96 → 96 |
| 2 | 20 / 31 | 22.08 → 21.66 | 22.63 → 22.50 | 9.28 → 9.36 | 0 → 0 | 0 → 0 | 94 → 93 |
| 2 | 68 / 31 | 16.17 → 20.16 | 26.25 → 25.77 | 5.74 → 5.56 | 83 → 8 | 0 → 1 | 157 → 458 |
| 2 | 70 / 48 | 16.26 → 19.77 | 26.12 → 26.24 | 5.70 → 5.63 | 27 → 4 | 0 → 0 | 170 → 122 |
| 2 | 130 / 80 | 15.08 → 22.46 | 27.63 → 27.63 | 4.23 → 4.17 | 57 → 3 | 0 → 0 | 188 → 139 |
| 2 | 190 / 120 | 12.76 → 24.03 | 28.42 → 28.42 | 3.39 → 3.39 | 81 → 1 | 3 → 0 | 253 → 115 |
| 2 | 400 / 60 | 2.19 → 25.42 | 29.91 → 29.80 | 2.09 → 1.99 | 44 → 0 | 42 → 0 | 512 → 96 |
| 2 | 450 / 120 | 1.85 → 27.31 | 30.07 → 30.10 | 1.85 → 1.79 | 39 → 0 | 36 → 0 | 574 → 95 |

Four runs per setting and build alternate their execution order. Each starts with about five seconds of warmup, then measures about five seconds. Rates use total counts divided by total time. Each uninterrupted hold contributes once per threshold reached. The table lists the longest hold after warmup. The maximum startup hold for the new build was 737 ms. Its longest measured hold was 458 ms. Small speed differences, including at zero added delay, may reflect ordinary scheduling variation.

All 64 new-build trials passed. Across 8,606 measured pairs, all parts were present in both eyes, with zero mixed poses, eye disagreements or backward updates. 2 baseline trials failed the movement check after measurement. One recorded no independent animation. Another showed ordinary movement but missed every shifted camera sample. Both remain in the results. The [complete data](PlayerTiming5011.csv) distinguish them with the `stalled` and `missed_shift` columns.

The early path supplied 2,132 displayed poses in these 64 new-build windows. The dedicated copy on a scene boundary supplied 856. The counts come from presentation, so a copy that failed to reach either eye cannot improve them.

### Long pauses

63 of the 64 new runs stayed below 200 ms after warmup. The longest hold was 457.52 ms in the two-part test. It included 3 repeated stereo pairs and a 369.14 ms gap between submissions. The longest submission in that run took 321.24 ms. The software display reads the finished eye images back synchronously, which can include waiting for outstanding rendering. A separate follow-up used per-frame timings to distinguish that wait from delays in supplying poses.

One timed run in a separate crowded HUD probe recorded a median 31.59 ms in the simulated submission, of which a median 31.40 ms elapsed inside the two staging texture maps. This includes the time waiting for pending GPU work. A follow-up alternated the two versions in both orders, using the original 68 / 31 timing and briefly holding back new animation on selected fresh scenes. The first switch from a moving pose to the original scene's pose took 364 and 377 ms when switching the shader inputs on and off. One of those fell in warmup. Keeping matching inputs bound, but leaving the repair disabled when the pose is unchanged, reduced those first transitions to 73 and 82 ms. All four tests still had two large startup gaps. This isolates a software-renderer timing effect. It does not establish the same delay on SteamVR.

## What is covered

* The Windows x64 Release build passed 84 selected CTest checks and 113 Python checks. The C++ checks use offline data or the D3D11 software device. Hardware stress tests were excluded.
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
