# Smooth head motion in 0.9.51.25

True VR can turn the most recent stereo view while the game prepares the next one. This helps especially when you look past a stationary character and the scene feels as though it is sticking to your head.

## How to try it

1. In **True VR**, open **Advanced → True VR performance → Other experiments** and enable **Smooth head motion**. Stop and start VR once. You can go back the same way.
2. Look past a railing toward open sky. Turn gently in a circle. Then drag the mouse slowly in both directions. Check both Fixed and Orbit. Nearby objects should stay attached to the world, and the character should stay centered through the drag.
3. Watch **World** as well as the headset rate. A steady headset can still show slower animation, particles and moving scenery. Try **Prepare the next scene early** if the world updates slowly. It uses a second set of buffers when the GPU has room.

This .25 test had both options off by default. In [0.9.51.30](Control30.md) the recommended profile has Smooth head motion on and Prepare the next scene early off. Setup preserves the choices in an existing profile. This change does not resize the game, reduce the selected eye resolution, change stereo strength or change how Depth Mode builds its theater.

## Three clocks

| Clock | What counts as a new frame |
| --- | --- |
| Display | The headset receives a pair at the latest tracked pose. The HUD, labels, ray and windows update on this clock. |
| Stereo renderer | A new left and right view drawn from geometry. The same world can be drawn from several viewpoints. |
| World | A new set of draw calls, camera and materials accepted from GW2. The game can also provide poses between full scenes. |

Depth Mode can reuse the color and depth buffers GW2 already made. True VR still draws geometry for both eyes. Keeping the display responsive during that work was already possible in 0.9.51.24 with **Smooth head motion** enabled. The changes below address the age and quality of those intermediate views.

## What changed

- **Take the newest complete stereo pair after the OpenXR wait.** Both eyes come from one lease and stay alive through GPU completion. The renderer can now finish a pair during the wait and show it immediately. The prediction horizon tracks how long the pair really spends in the pipeline, including repeated refreshes. A pause, changed period or discontinuity invalidates old timing evidence. The final submitted pose always comes from OpenXR for that display time.
- **Move each eye using its own depth.** The shader searches along the ray in the source eye using inverse axial depth. A tile summary bounds the search. The proposed hit must project back onto the same surface. At a silhouette, the depth gather uses the same four texels as the color lookup. The sensor can rotate without moving the eye appreciably, so a difference in depth by itself cannot decide which colors to discard. Use the projected separation of the samples to fade the other surface out. A nearer tap loses its influence by 1.5 source pixels and a farther one by 2.5. The chosen depth stays intact for occlusion. On continuous surfaces, bound sharpening to the range of the four inner colors so that the outer taps cannot paint a halo along the edge. For a newly uncovered area, use the visible background where possible. Name visibility still uses the solid depth behind clear water and glass. The display pass does not sample the desktop, a previous map or the other eye. The underlying game lighting pass still uses GW2's camera and scene information.
- **Keep Orbit on its pivot.** At a 14 m radius a seven-degree turn moves the camera about 1.7 m. The prior 1.5 m tracking-jump guard could drop the entire translation and retain only rotation. A verified movement of the same virtual arm gets a separate, bounded correction. It tapers above 2 m toward 2.7 m. A headset position jump cannot authorize that wider range. Physical orientation, eye spacing and lean stay independent.
- **Sample a mouse turn between finished pairs.** Center the render on the existing camera trajectory, up to 32 ms and 4.5° into the same bounded segment. At presentation use the newest sample of that trajectory. Turn the seat, both eyes and pointing direction together about the avatar in the displayed scene. The residual adjustment gets at most 4° and 1 m, subject to the room remaining after head motion. Each picture has an 80 ms steering window. A new game input packet during a continuous drag can extend it for one more window. Repeated headset samples alone cannot. Keep the last eligible heading through a slow render. If the next picture arrives late, it can use that measured heading only if its own time window also includes it. Recompute the movement from each picture so a late frame cannot apply the same delta twice. Head tracking still updates independently. A camera cut, clock break, held view, detected wall contact or map change blocks the adjustment. This adds no input to the game.
- **Keep instanced scenery in stereo.** A railing or tree repeated hundreds of times was charged as hundreds of index uploads. After calibration, account for the single input stream and the repeated GPU work separately. Keep the original 10.5 million stream limit, allow up to 21 million repeated elements and enforce independent draw and byte limits. Only verified topology from immutable vertex and index buffers may be reused. The renderer reads instance placement and animation from the game again. Calibration retains the smaller envelope.
- **Fit new scenes into available time.** Weight each measured stage by how often it ran. Allow a ready scene to start a little sooner within the existing GPU allowance. When the second buffer is already enabled, permit adjacent captures only after a stable reporting window. The permission drops on a stall, missed display budget, low game rate, loss of focus or a view change. The existing memory and ownership checks still apply. A fast GPU can be limited by CPU scene preparation too.

## Evidence

Measurements used a stationary character in a live GW2 map with a **simulated** OpenXR display, real D3D11 rendering, 80 or 90 Hz refresh and a 60% target of 1821 × 1821 per eye. Both eyes completed on the GPU. The desktop window compositor was excluded from the timing host. Unless specified, timing covers seconds 4 through 30, after the initial load, at 90 Hz. Captures that read back image data were kept separate from timing. These are observations on one system with changing game content. Physical headset delivery, full-resolution performance, network latency and motion-to-photon time remain unmeasured.

### Display and world timing

In 0.9.51.24 with the original direct path, the two Fixed samples delivered 75.91 and 79.88 submissions/s. Their 99th percentile gaps were 28.41 and 27.31 ms. Orbit delivered 82.67/s with a 27.65 ms gap. Depth and both existing smooth paths reached 90/s. Isolating the later handoff reduced median pair age from 40.24 to 32.10 ms in Fixed and 38.28 to 29.57 ms in Orbit. Those early comparisons preceded the geometry changes.

The following comparison used the same map in 0.9.51.25. A gap is more than 1.5 refresh periods (16.67 ms here). The worker renders a new stereo pair even when the game has no new scene. A scene's age includes the time spent capturing and preparing it. This is different from head pose age.

| Output | Display/s | 99th percentile gap | Long gaps | Game frames/s | New stereo pairs/s | New scenes/s | Median scene age |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Depth | 90.00 | 13.63 ms | 0 | 51.29 | — | — | — |
| Fixed, direct | 69.04 | 31.59 ms | 618 | 38.16 | — | 18.85 | 78 ms |
| Fixed, smooth, ordinary scene spacing | 90.00 | 13.66 ms | 0 | 38.25 | 39.86 | 19.70 | 106 ms |
| Fixed, smooth, adaptive spacing | 90.00 | 13.95 ms | 0 | 33.17 | 37.40 | 23.36 | 114 ms |
| Orbit, smooth, adaptive spacing | 90.00 | 13.96 ms | 0 | 34.54 | 37.12 | 27.65 | 99 ms |
| Orbit, smooth, fast turn | 90.00 | 13.91 ms | 1 | 34.36 | 40.52 | 26.40 | 95 ms |

During the 18 seconds of head movement in Fixed, adaptive spacing increased fresh scenes from 20.2 to 24.0/s. It also cost about 5 game frames/s. The median scene age increased by 11 ms and the 95th percentile rose from 147 to 177 ms. The option is a tradeoff for moving content. To keep the ordinary spacing and use the smooth display, turn off **Prepare the next scene early**. That also turns off the second capture buffer.

At **80 Hz**, in a separate session with the same build, the simulator ran the same head path in all three modes. True VR also processed a simulated camera sweep, described below. Depth Mode ran with the smooth setting enabled so the secondary device was available for a mode switch. The gap threshold was 18.75 ms.

| Output | Display/s | 99th percentile gap | Long gaps | Game frames/s | New stereo pairs/s | New scenes/s | Median scene age |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Depth | 80.00 | 14.84 ms | 0 | 49.41 | — | — | — |
| Fixed, smooth | 80.00 | 15.00 ms | 0 | 36.29 | 36.52 | 26.44 | 101 ms |
| Orbit, smooth | 80.00 | 14.78 ms | 0 | 35.90 | 36.63 | 26.97 | 101 ms |

All three runs submitted 2,080 stereo pairs during the 26 seconds. Each used the same 1821 × 1821 pixel target. Median nonzero GPU timing samples for a new stereo render were 20.65 ms in Fixed and 20.95 ms in Orbit. The display pass, which updates the view and draws the interface, reported a median of 0.58 ms in both. The display measurement is smoothed. Both measurements can include contention with other GPU work and the two streams overlap. Adding those numbers together would misstate the frame interval.

An 80 Hz refresh gives 12.5 ms between images. The display can meet that interval when a full render takes longer. The underlying animation, desktop windows and headset streaming can still affect how the result feels.

### Geometry and freshness

In a dense view, 1,008 eligible calls represented about 4.44 million input elements and 22.36 million expanded elements. In two nearby samples the number of primary calls reaching both eyes went from 378 of 1,017 to 720 of 1,014. The number of eye pixels filled by the scene recovery pass fell from 117,248 to 53,944. The game frames were different. The counts measure how much work reached the geometry pass. Exact image comparisons follow below.

Drawing more real geometry costs time. In two comparisons, sharing verified topology while refreshing placements saved about 3–4 ms of median CPU decode plus preparation time per scene. In another session, allowing adjacent captures raised new world updates from 22.3 and 22.7/s to 30.6 and 31.8/s during motion. The game supplied fewer new source frames, about 39/s compared with 43/s. The display held 90/s in all four trials. That tradeoff is why the renderer checks the actual game and display clocks. Raising GPU priority showed no clear benefit and was dropped.

### Checking projection independently

The quality probe saves the renderer's private stereo inputs before UI. The test moves the first view to the second view's actual camera, checks against the independently drawn second view, then reverses the comparison. Only rays inside the reference overlap count. For the production warp each eye always uses its own source.

| Matched set | Pixels compared | Color error over 32 | Depth error over 5% | Foreground over reference sky | Color error over 32 at edges |
| --- | ---: | ---: | ---: | ---: | ---: |
| 12 pairs | 64,556,621 | 2.378 → 2.072% | 3.401 → 3.175% | 1.263 → 1.162% | 16.654 → 14.767% |
| 6 pairs | 32,281,386 | 2.103 → 1.870% | 3.840 → 3.609% | 2.724 → 2.518% | 13.253 → 11.818% |
| 6 pairs | 32,269,420 | 2.057 → 1.840% | 3.895 → 3.653% | 2.781 → 2.623% | 12.995 → 11.653% |

Each arrow compares the previous display shader to the new one on identical saved inputs. Color uses the largest difference among three 8-bit channels. Edge pixels have a neighboring depth change greater than 10% plus a small tolerance. The sky metric counts false near samples among reference pixels with zero reversed depth. It includes newly uncovered parts and subpixel edges. Different viewpoints can legitimately differ in brightness. In the largest of these three sets, color errors over 32 on locally uniform depth fell from 0.337% to 0.319% of the compared area. A thin-pole test and the larger pivot test exercise separate failure cases.

A fourth set held the scene constant and moved the second camera around a 14 m pivot. At 1.88 m of lateral travel, compare full movement to the old behavior of keeping just the new angle after the 1.5 m cutoff. Using the same filter for both, color errors over 32 fell from 49.28% to 5.58%, depth errors over 5% fell from 34.47% to 7.05%, and foreground over sky fell from 23.40% to 2.56%. This deliberately stresses a large shift. A regular seated turn usually needs a much smaller correction.

In a separate set of six matched views at the same radius, the camera traveled from 8 cm to 1 m. Across those offsets, color errors over 32 ranged from 1.93% to 4.16%, and depth errors over 5% ranged from 3.26% to 6.28%. At the 1 m offset, foreground over sky was 4.86% with movement and 31.38% with just the new angle. This is why steering gets its own limited allowance after head motion. Further motion could reveal more of a surface that was hidden.

### Checking every direction

Across 54 saved pairs (36 ordinary stereo pairs and 18 pairs with deliberately different camera positions), the fraction of samples differing by over 32 levels decreased in **108 of 108** directions. Depth differences over 5% decreased in 106 of 108. The largest increase in the other two was 0.0003 percentage points. These tests used the same scene from two viewpoints, including surface disocclusion and view-dependent shading. The percentages cannot identify exactly how many pixels a player will perceive as an artifact.

The 36 ordinary pairs covered 193,674,132 samples. Color errors over 32 fell from 2.518% to 2.212% of those samples, errors over 64 fell from 0.728% to 0.662%, and depth errors fell from 3.736% to 3.490%. Near surfaces over reference sky fell from 2.081% to 1.920% of sky samples. Near samples outside the entire reference 5 × 5 depth range fell from 0.0015% to 0.0012% of the compared area.

A remaining weakness is contrast at the sky boundary. The fraction of sky samples with a color difference over 64 **increased** from 0.831% to 1.037%. This increase occurred in all 72 directions. Another weakness was the separate 8 cm to 1 m pivot set, where near samples outside the surrounding depth range increased from 0.0054% to 0.0075%. Inspect thin branches against bright sky and moving railings in the headset.

For a closer look at long projections, the 36 ordinary pairs provided 19,581,408 reference sky samples. Of those, 401 in the previous version and 407 in the revised version had all three properties below.

1. The output placed a foreground surface at that point.
2. A color channel differed by over 64 levels and the total RGB value was darker.
3. The entire 5 × 5 reference neighborhood contained only sky.

The extra high-contrast errors were concentrated at boundaries. This check can miss a projection already present in both source views, a translucent surface without its own depth, or a change with a smaller color difference.

### Changes from one refresh to the next

A separate [moving scene test](../tests/EyeWarpTests.cpp) renders the correct view at every refresh for a circle with yaw, pitch, roll and translation. The display must reuse each stereo source for three refreshes. For a pixel with a change of at most four levels per channel in the reference, count a false flash if the reproduced change in any channel differs from the reference by more than 32 levels. This catches edges that snap into position when the source changes. The test uses a synthetic scene with two narrow poles, a sphere, a wall, ground and sky, at 640 × 640.

| Camera | Previous display shader | New depth checks alone | With local color bounds and motion-aware edges |
| --- | ---: | ---: | ---: |
| Fixed | 0.947% | 0.645% | 0.495% |
| Orbit | 1.015% | 0.680% | 0.363% |

These percentages describe steady pixels over 72 intervals. A pixel can flash even if every frame arrives on time.

### Subpixel motion

The lens sweep in [EyeWarpTests](../tests/EyeWarpTests.cpp) moves an unmoving scene by one pixel in eight steps, horizontally and vertically. A preliminary filter that always rejected the other surface at a depth break caused jumps of more than 64 levels at 2,758 of 2,760 strong horizontal sites and 689 of 692 vertical sites. Using the projected separation of the surfaces brought those counts to zero while preserving the endpoints.

For 48 saved pairs, the same sweep covered a 576 × 576 region of each view, comparing both axes and both source eyes. These included the ordinary stereo views, six smaller camera offsets and six steering offsets. The six extreme pivot pairs were excluded. There were 63,700,992 sampled sites per condition. For the last column, the denominator is 24,484,803 sites where the two reference endpoints differed by at most four levels per channel.

| Position of new eye | Largest step over 32 | Largest step over 64 | Excess variation over 64 | Step over 64 on steady endpoints |
| --- | ---: | ---: | ---: | ---: |
| Original lens, previous | 0.0820% | 0.00063% | 0.06642% | 0% |
| Original lens, revised | 0.0173% | 0.00003% | 0.00006% | 0% |
| Displaced, previous | 1.9566% | 0.3900% | 0.3385% | 0.1749% |
| Displaced, revised | 2.7730% | 0.4959% | 0.4333% | 0.1556% |

The displaced view still shows jumps. The more moderate threshold on steady endpoints rose from 0.8919% to 0.9756%. The endpoints are actual reference pixels, but no independent render exists at each of the seven intermediate offsets. This is a check on continuity. It cannot determine the correct visibility at each step. In two repeats of the revised GPU sweep, one row out of 384 differed by one count at the 32-level threshold. The sum of the peak changes in that row differed by 67. All other counters matched.

### Mouse steering during turns

GW2 continued to run in the same area while the simulator moved the head. A private copy of the camera track received a mouse sweep at the game's actual update rate. It swept ±22° at 0.5 Hz, then ±19° at 1 Hz, rounded to 0.22° increments. The test did not send mouse events to the player or drive the character. The control still used the independent display and tracked the head. It took its desk heading from the last stereo render.

During seconds 9–27, count a moving interval when the requested heading changed by more than 0.1°. Count a hold when the displayed heading moved by less than 0.02° during one of those intervals. Step error is the absolute difference between the two changes. Angle error compares the actual and requested headings at each refresh. The last column samples rays beyond the reference view. These rays indicate where the image may run out. The count cannot tell how many black pixels appear.

| Camera | Target Hz | Display/s | 99th percentile gap | Long gaps | Holds / moving intervals | Mean step error | Mean angle error | Directions outside |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Fixed, hold | 90 | 90.00 | 13.47 ms | 2 | 898 / 1497 | 0.821° | 2.285° | 0.0116% |
| Fixed | 90 | 90.00 | 13.67 ms | 1 | 0 / 1491 | 0.003° | 0.001° | 0.0755% |
| Orbit | 90 | 90.00 | 13.61 ms | 2 | 0 / 1486 | 0.003° | 0.001° | 0.0625% |
| Fixed | 80 | 80.00 | 14.93 ms | 0 | 0 / 1342 | 0.005° | 0.002° | 0.0938% |
| Orbit | 80 | 80.00 | 14.92 ms | 0 | 0 / 1338 | 0.002° | 0.001° | 0.0923% |

In these four corrected samples the largest observed steering correction was 3.45°. The largest single step error was 0.76°. More of the outer view can fall outside the old image during a rapid turn than when the display waits for the next pair. The averages are small, but up to 9.91% of the direction samples fell outside on a single refresh. One frame in each of three runs reached the inner grid. The headset's visible lens area can differ from this grid. The largest measured shift in Fixed was 0.84 m. Orbit reached 1.77 m, above the previous 1.5 m cutoff. The separate, faster Orbit stress test reached 2.70 m.

During development, one late frame briefly reversed the heading when the previous correction expired. Another pair was already 105 ms old on arrival. The [camera tests](../tests/WalkAnchorTests.cpp) reproduce both cases and check for lost input, a new clock, a released button and the spatial limits. Real mouse capture, key input, moving avatars and headset streaming require a separate play test.

### Repeat after the last edge change

The earlier timing tables preceded the revision to how the filter handles very small movements at depth boundaries. This second session used the revised filter. The scene, resolution and camera paths were the same. Live players, load and lighting can vary. The control run came last. In each True VR run the character stood still while the display combined head and steering input. The Depth run included head motion only.

| Output | Display/s | 99th percentile gap | Long gaps | Game frames/s | New stereo pairs/s | New scenes/s | Median scene age |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Depth, 80 Hz | 80.00 | 15.28 ms | 1 | 54.14 | — | — | — |
| Fixed, 80 Hz | 80.00 | 15.11 ms | 0 | 35.67 | 33.55 | 24.86 | 117.5 ms |
| Orbit, 80 Hz | 80.00 | 15.04 ms | 0 | 33.04 | 35.23 | 23.65 | 116 ms |
| Orbit, 90 Hz | 90.00 | 14.08 ms | 1 | 33.86 | 34.94 | 24.43 | 115 ms |
| Fixed, 90 Hz | 90.00 | 13.73 ms | 4 | 35.59 | 35.25 | 23.32 | 114 ms |
| Fixed, hold, 90 Hz | 90.00 | 13.87 ms | 0 | 34.98 | 35.36 | 24.32 | 113 ms |

All six takes completed on the GPU. Times in the table are intervals between submissions. The simulator blocked when its two display buffers were both in flight. One 76.7 ms wait for the GPU in Orbit occurred during startup, outside the measured window. The longest in-window gap between submissions at 80 Hz was 22.32 ms in Depth, 17.07 ms in Fixed and 17.43 ms in Orbit.

During seconds 9–27 the held control had 906 holds in 1,496 moving intervals. The four corrected runs had none in 5,658 moving intervals. The same four runs placed 0.0903–0.1508% of the sampled directions outside the previous view. The held control placed 0.0182% outside. Near the edge of the view, responding sooner can expose areas that the last stereo render did not cover.

The display can still fall short of the requested turn. During the eight corrected head and steering runs, 62 of 12,244 samples differed by more than 0.15°. The largest error was 2.05° in Fixed at 80 Hz, when the stereo request preceded the predicted display time by 87.5 ms. The next refresh caught up. Extending prediction beyond 32 ms helped continuous sweeps in a separate timing replay but introduced holds on quick reversals with other input timing.

In 26 timing runs, 10,962 scene changes had a recorded pose on both sides. Twice, the newest qualifying pose went back 31 ms for one stereo pair. Both happened during the later 90 Hz runs, once in each camera mode. [The counter](../tests/PlayerPresentation.h) can also include a nearby actor. These samples do not identify whose animation changed.

### How much of the scene really updated?

A fresh stereo render can reuse a world capture and still include a newer animation pose. In the second 80 Hz Fixed sample, 226 of the 871 transitions between fresh renders kept the same scene. In 171 of those 226 the newest qualifying actor timestamp changed. The display showed about 29 advances per second of this clock, including 6.6 that arrived between scene captures. The camera and effect rates can differ from both counts.

At 90 Hz the earlier 0.9.51.24 Fixed direct tests showed 20.97 and 20.70 fresh scenes per second, with a median scene age of 63 ms. Its smooth path delivered 24.36 scenes per second and 42.71 new stereo pairs per second, with a median scene age of 96 ms. The corresponding Orbit figures were 24.55 scenes per second, 43.21 pairs per second and 95 ms. The new version carries more geometry. The later tests do not establish a gain in world update speed over the previous optional smooth renderer. Scene age increased. These were separate sessions in a live map.

### Where the desktop view ends

The motion recorder can also inspect the original stereo rendering, before the display shader runs. In three early left-eye frames, the strongest horizontal jumps in depth involved 651, 734 and 667 pixels out of 1,821. Respectively 650, 696 and 666 of them were absent from the mesh pass and had a recovery sample on the near side. In two later samples of that area, the largest horizontal jumps were 98 and 105 pixels, both all present in the mesh pass. Even after the geometry budget change, some other saved views still show a cutoff. A smooth display alone cannot close a gap at the edge of a flat source image.

A second filter experiment tracked partly covered surfaces along the depth search. It reduced the rate of steps over 64 levels from 0.496% to 0.299% on the displaced lens sweep, but increased the false flash rate during Orbit scene changes from 0.363% to 0.495%. The moving test failed, so the experiment is excluded from the player build.

### What remains

[The source projection experiment](SourceProjection.md) reconstructs an eye directly from GW2's flat depth and checks what disappears, stretches or lands in front of the real geometry.

A single colored surface and depth cannot reveal what was completely hidden behind it. A glow, a particle or a reflection may have no independent depth. A very fast turn can reach beyond the edge of the last view. Additional widening in a timing replay improved the extreme turns but spread the same pixels over up to 17% more area. The normal lens margin is unchanged. SteamVR, headset streaming, desktop panes, other maps and combat can give different results.

## Reproducing the check

Build the opt-in `GW2VRMotionHost` and `MotionCompare` targets in a separate Release build configured with the guarded [recording storage](RecordingStorage.md). Neither target ships with setup. Back up the installed player DLL, verify the storage reservation and start the test host only with GW2 closed. Keep game images and logs private.

The host requires a fresh `run.once` with a Unix timestamp in the configured `frame-audit` directory. It claims each request once and allows six separately armed runs per game process. Set `worker` for the independent renderer, `orbit` for Orbit and `depth` for Depth. Combine `worker` and `depth` to test Depth Mode with the independent renderer enabled. The default is direct Fixed. A normal take logs timing without saving pictures. The simulated camera rests, traces four circles with yaw, pitch, roll and lean, then turns through approximately ±72°. To keep the test causal, the renderer predicts from the previous 11 ms of head movement. It has no access to the future path. Files with a two-digit take suffix can request specific checks.

| Marker for take 02 | Check |
| --- | --- |
| `spaced-02` | Keep the ordinary spacing between captures. |
| `fast-02` | Increase the speed of the wide turns. |
| `camera-02` | Measure the [desktop camera and the replay eyes](CameraControl.md) through a series of head turns. Requires `worker` in True VR. Leave `fast`, `pan`, `sight` and `depth` tests off for this take. |
| `eighty-02` | Request an 80 Hz display period instead of 90 Hz. The timing file records the requested rate. |
| `pan-02` | Rehearse a mouse trajectory in the presentation copy only. Add `plain-02` to keep the heading locked to each native pair. |
| `sight-02` | Save at most six pairs of pre-HUD eye colors and depths. Exclude this take from timing. |
| `reference-02` with `sight-02` | Draw the second camera at known offsets from the first. Add `wide-02` for large displacements on a 14 m orbit, or `swivel-02` for smaller mouse corrections on that arm. |
| `depth-02` | Record selected depth stages and draw coverage once. This is separate from the `depth` mode marker. |

After the last take, exit GW2, restore the player package, verify the installed hashes and account for all retained files. The host disables preference saves and never captures the Windows desktop.

Run the following against the corresponding takes. The angle check samples 32 × 32 directions per eye at infinity and a 28 × 28 inner region. It measures angular coverage only. It cannot identify holes in nearby surfaces or account for the lens mask.

```text
python tools/MotionTiming.py pace-01.tsv pace-02.tsv
python tools/MotionTiming.py --coverage --start 19 --end 27 pace-02.tsv
python tools/MotionTiming.py --pan --start 9 --end 27 pace-02.tsv
MotionCompare.exe sight-02-04.bin
MotionCompare.exe --turn-only sight-02-04.bin
MotionCompare.exe --by-eye sight-02-01.bin sight-02-02.bin
MotionCompare.exe --steps sight-02-01.bin sight-02-02.bin
```

Use `--by-eye` to inspect each direction separately before accepting a change. The table identifies pairs by their position in the command, starting at 1. Each row gives raw counts from one source eye toward the independently drawn reference eye. Eye 0 is the left view in a normal stereo sample. For a synthetic offset, the second view is the displaced camera. File names and timestamps stay out of the table.

- Compare `color32` and `color64` with `pixels`, `edge32` and `edge64` with `edges`, and `sky64` and `nearOverSky` with `sky`. The color thresholds use the largest absolute channel difference.
- `flat32` and `flat64` count color differences over the threshold on locally uniform depth. The check uses a 5 × 5 neighborhood. A bright reflection can change with the eye even on a correctly positioned surface.
- `depth5` counts depth mismatches over 5% plus a small tolerance. `near` and `holes` count a surface too close or too far at the center pixel. `leaks` and `eroded` compare against the full depth range of the neighborhood. `unknown` counts missing depth results inside the overlap.
- Check that both directions have the same reference counts across builds. Sum the raw counts before computing an overall percentage. Divide `sumChannelErrors` by three times `pixels` to recover mean absolute color error.

To locate straight cutoffs, run `python tools/MotionEdges.py depth-02-mesh.bin sight-02-01.bin` (NumPy required). Keep the mesh, lit, final and filled files together. The tool reads each depth image and skips the color data. It compares adjacent rows and columns of reversed depth, counting jumps greater than twice the farther value plus 0.0002 in each direction separately. It reports the largest count, the zero-based index of the nearer line and the line length. The final three columns count the same jumps present in mesh depth, pixels with a recovery winner on the near side, and those with a winner but no corresponding mesh jump. Natural architecture can produce long lines too. Use this as a lead for comparing passes. A stereo file contains the input to the display shader only and has no recovery identifiers.

Run `--steps` on its own. It reports one row per input pair, source eye, displacement and axis. A displacement of 0 keeps the source lens. A value of 1 uses the second camera as the reference. The readback region is up to 576 pixels square. For each site, inspect the largest change on any channel across the eight steps. `step32` and `step64` count sites over those thresholds. `sumPeak` accumulates the peaks. `excess64` counts sites where a channel travels more than 64 levels beyond its net change. `contrast64` counts strong differences between the reference endpoints. Divide `flash32` and `flash64` by `steady` to look just at similar endpoints. `startError4` compares the first step's starting image with the reference.