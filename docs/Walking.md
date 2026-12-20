# Walking in Heart of the Mists · 0.9.0 alpha

[Start the walking test](MaterialLab.md#walk-without-panning) · Stationary control · First walk · Second walk

## What the headset can see

In this build you can turn your head independently and look back at some of the scenery you just passed. The game camera can stay pointed ahead. The renderer uses the geometry GW2 submitted recently plus depth-matched lighting. A single direction still leaves blind spots. A head turn cannot request a new view from the game.

The two walking tests used the Steam client, Nexus, Good Render 1.14.1 and a simulated 90 Hz headset. The game rendered at 2560 × 1440. Each simulated eye received a separate 1120 × 1000 projection. During each test the player walked manually. The simulator rotated the virtual head twice and then held the last complete world snapshot for comparison. It never sent a movement, pan or zoom command.

## First walk

The initial stationary control captured 709 scenes with no travel and ended with zero active history draws. In the next run the camera travelled 32.6494 m with maximum yaw change under 0.001°. This is displacement from the initial camera position. Scene 423 combined 538 latest draws and 592 historical draws from three earlier positions. There were four color views including the primary. Retained geometry accounted for about 292 MiB. Depth calibration accepted neither of the two extra rear candidates from the current frame.

At 90° and 8 m closer, the most visible change was the lit stonework and steps. Exact black pixels went from 0.789% to 0.768% even as 34.4% of pixels changed. At 180° and the original distance, the exact black fraction stayed at 36.45%. At the closer position it went from 9.49% to 9.42%. Moving the observer accounted for most of the change in that rear view. The raw left and right images each matched their respective starting images byte for byte after one rotation.

## Second walk

The last run exercised two further changes. The observer uses newer camera positions during the timed sweeps and the sky fade follows world vertical even when the game camera looks down. The player moved 19.5611 m with under 0.001° of camera yaw. Across 899 stereo pairs in ten seconds including the stationary finish, 169 pairs used newer camera positions from 104 distinct timestamps. The largest correction was 0.85 m. The position adjustment stops before the still comparisons. Scene 427 had 460 current draws and 309 historical draws from two positions, with four color views in all.

The closer forward view went from 1.44% to 0.16% black with history. The gift boxes and ornaments at 90° and the waterfall at 270° are particularly easy to compare at the original distance. At 180° with the closer observer, the ground changed visibly and a distant gap persisted. 21.49% of pixels changed while the black fraction stayed around 7.17%. Each eye again returned to its exact starting image at 360°. The game locations differ across walks, so they cannot isolate the effect of the sky change. The sky fallback supplies color above the horizon, without buildings or clouds.

### Timing in the live simulator

| Five-second simulated turn | Stereo pairs/s | Distinct scenes | Median scene age | 95th percentile pair interval | Intervals over 16.67 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Walk 1, first turn | 89.96 | 83 | 68.2 ms | 17.23 ms | 34 |
| Walk 1, second turn | 90.00 | 95 | 60.4 ms | 14.23 ms | 3 |
| Walk 2, first turn | 89.97 | 91 | 63.2 ms | 14.72 ms | 4 |
| Walk 2, second turn | 89.80 | 94 | 60.9 ms | 14.24 ms | 2 |

The simulator repeatedly renders the same geometry with fresh poses. Most actual walking happened during the first turn. In the second walk the two sweeps saw roughly 18–19 distinct scenes per second. The game, scene capture and headset run at different rates. Timing fluctuates with the scene and the second walk was shorter. A causal speedup cannot be inferred. The Lab button requests up to 18 updates per second, while the live simulator requested new scenes as soon as the previous one was ready. The simulator included supported transparent surfaces. The Lab defaults to opaque captures. Neither physical headset nor the interactive OpenXR Lab controls have been tested in the game.

## Reading the images

The tour advances 30° after each left and right pair, with 400 ms per eye. It shows the view at the end of the walk. This sequence cannot demonstrate walking smoothness. The GIFs use a reduced palette. The offline viewer embeds JPEG versions and lets you switch walk, eye, distance and history. Compare **Latest** with **History** at the same angle and distance within one walk. Both include scene lighting, depth fill and an estimated sky color. The history switch adds prior geometry and prior lighting together.

| Images | Poses | Meaning |
| --- | --- | --- |
| Compare | 42–45 vs 46–49 | Latest frame on the left and history on the right at the original camera distance |
| CompareClose | 50–53 vs 54, 57, 60, 63 | Same comparison with a shift of 8 m forward and 1.6 m down in camera coordinates |
| Start | 46–49 | History at original distance, four directions |
| Orbit | 54–65 | History at the closer position, twelve directions |
| Repeat | 66 | Same pose as 54, reserved for the wraparound check |

In the raw PPM comparisons a pixel counts as changed if any RGB channel differs by more than 8 out of 255. Black means exactly (0, 0, 0). Results pool both eyes. Neither measure proves that the scene is complete. An estimated sky color, a mistaken surface or a stale actor can all produce nonblack pixels.

## How it works

- The XR worker retains up to three earlier sets of textured draws. A new keyframe usually needs 7 m of travel or a turn of 35°. At least 1 m of travel or a substantial turn makes a saved capture visible. The renderer transforms the retained vertices into the current camera frame and uses a common depth test in each eye.
- In 0.9.2, previous views exclude recognized skinning and blended overlays. The renderer can keep a limited number of repeated instances with matching index and instance bytes across packets. [Walk with saved scenery](Visibility.md) also accepts recent rigid geometry from a stationary sweep. Some rigid props may move, duplicate or linger. The renderer limits total geometry to 3,840 draws and 512 MiB of accounted payload. This excludes the game's allocations, temporary uploads and additional GPU resources.
- Lighting retains up to four earlier color and depth pairs within a 32-million-pixel total. Rays can find a floor previously in front of the camera and now behind the eye. The depth checks reject many hidden wall backs. A recent sky sample can supply an approximate backdrop. It contains no unseen terrain.
- Old positions expire on new captures after 12 seconds or beyond 25 m. A jump can reset the history earlier. If you stand still, missing side and rear geometry can return as the old views expire. A frozen diagnostic view deliberately holds this state for comparison.
- The optional **Follow position between updates** moves both eyes together using newer timestamps from the normal game feed. It accepts at most 1.5 m of displacement within 200 ms, with checks on age, travel speed, lens and camera direction. This cannot make actors animate faster. The setting starts off.

## Controls and reproduction

The original courtyard fixture takes twenty half-metre steps with a fixed camera heading. It restricts submissions to triangles passing a simple frustum check, then renders the complete geometry as a reference. Across 12 angles and both eyes, 44.51% of reference foreground pixels had a nonblank sample with a single submission and 85.34% had one with history. Among newly covered reference pixels, 98.73% were within 8 of 255 in every channel. This synthetic test measures a scene where the reference geometry is known. No equivalent full-scene reference was available in GW2.

The 0.9.0 build used `-DGW2VR_SIM_WALK=ON -DGW2VR_SIM_EYE_PAIRS=ON`. The simulator and Lab share the material replay path. Only the simulator records final eye images. After the walking cue it waits up to ten minutes for movement. The ordinary user packages omit that diagnostic DLL. The original stationary test used a shorter timeout. The current [Lion’s Arch test](LiveWalk.md) changes the controls, observer placement and pose numbers.

- For the synthetic scene run `WalkingTests.exe`, then `python tools/MeasureWalk.py build/court`.
- After a simulator recording run `python tools/MeasureTyria.py build/eyes`. Both pixel scripts need NumPy. Use `python tools/MeasureCapture.py docs/Live090-third.txt` to inspect capture timings.
- The Lab session test compares a newer 13 cm camera translation against the equivalent headset lean and checks that switching it off restores the previous stereo pair. The lighting tests cover level and pitched cameras. The GPU stream test rejects a 1 MiB pool size that produced data mismatches on restart. The current [48 MiB stream](Transfers.md#what-stays-on-the-gpu) passed four restarts with small transfers. A separate hardware check compared a full 48 MiB payload byte for byte and verified that the next 2 MiB survived CPU staging.

## Remaining limitation

The capture layer sees the draws the client sends to Direct3D. Replaying them with a different eye transform can reveal hidden parts of submitted meshes. An entire structure culled by GW2 before submission has no triangles available for that frame. Long-lived, fresh scenery in every direction still needs another source of scene data, such as an engine-provided additional world view. Extending the history window alone would also extend the lifetime of stale actors and lighting.

Both test add-ons were removed after the client exited. The original Nexus settings, key bindings, add-on configuration, ImGui state file and three pre-existing add-on binaries matched their saved hashes.
