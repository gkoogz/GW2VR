# True VR Mode 0.9.50.12

## Why the character stopped moving

The headset could receive a new view while the character waited for a complete update of the scenery. The recent [motion changes](Release5011.md) let a verified torso, clothing and equipment advance together from the latest game draws. A new scene can start loading without blocking that transfer. The add-on still rejects incompatible cameras and incomplete bodies. It cannot create a missing animation frame from GW2.

The measurements below use the D3D11 software renderer and a simulated OpenXR headset. **A live Steam Frame test of this build is still outstanding.** The old Steam Frame recording used 0.9.50.6 at 3,036 × 3,036 per eye. Fifty windows recorded movement, with a median of 24.70 stereo pairs and 10.16 observed character changes per second. The slowest movement window averaged 7.39 changes per second and recorded 38 pose packets withheld because of camera conflicts. That version did not measure the longest individual hold. A five-second average can hide a brief freeze.

## What changed in this build

* [Lighting](../tests/LitStereo.h) keeps the validated depth and part tags available when switching between a new moving pose and the original pose from a scene. The mask enables repairs only when a part has moved. This avoids switching to an unbound resource layout on an otherwise unchanged pass. The bindings are cleared afterward.
* [Walk sampling](../tests/WalkAnchor.h) recognizes plausible movement when game updates are more than 85 ms apart, up to 500 ms. It protects a calibrated world scale while walking. Old positions still cannot steer camera correction. The 85 ms and 60 cm limits for that correction are unchanged.
* The new [pixel test](../tests/VisiblePlayer.inl) follows the projected edges of an upper attachment and torso in both eyes. The [timing reader](../tools/MeasurePlayer.py) can now compare the slowest movement window with the longest individual hold. Neither feature adds image recording to the installed DLL.

## Matched comparison against 0.9.50.6

The character went from **5.08 to 20.30 changes per second** for the 11-part model and from **4.67 to 16.82** in a crowd. Every one of the 2,918 measured pairs on the new build submitted all linked parts in both eyes. There were no mixed, reversed or mismatched samples. Holds reaching 200 ms fell from 250 to 0 after warmup. 41 holds still reached 100 ms.

Each row combines four trials per version. The values run from **0.9.50.6 → 0.9.50.12**. A post is one iteration of the game-side test loop. An observed character change is a new timestamp on a complete group. Repeated poses can still yield a new stereo pair. A hold can cross 100 ms during warmup and 200 ms during measurement.

| Scenario | Delays in ms | Character/s | Stereo pairs/s | Posts/s | Scenes/s | ≥100 ms | ≥200 ms | Peak hold in ms |
|---|---|---|---|---|---|---|---|---|
| 11 parts | 68 / 31 | 5.08 → 20.30 | 17.35 → 26.16 | 19.97 → 25.86 | 4.93 → 5.61 | 101 → 2 | 56 → 0 | 421.74 → 125.24 |
| Crowded | 68 / 31 | 4.67 → 16.82 | 17.40 → 18.11 | 16.11 → 25.63 | 4.38 → 5.77 | 96 → 16 | 53 → 0 | 315.58 → 160.77 |
| 18 parts | 68 / 31 | 4.83 → 19.57 | 17.68 → 25.93 | 19.25 → 24.44 | 4.78 → 5.71 | 98 → 7 | 63 → 0 | 426.82 → 137.48 |
| Slow scenery | 400 / 60 | 1.84 → 23.89 | 26.90 → 29.76 | 30.33 → 29.36 | 1.84 → 2.04 | 37 → 4 | 38 → 0 | 562.93 → 134.94 |
| Crowded + slow | 400 / 60 | 1.95 → 18.84 | 26.14 → 21.48 | 22.95 → 32.00 | 1.95 → 1.89 | 37 → 11 | 38 → 0 | 758.68 → 137.73 |
| No delay | 0 / 0 | 6.31 → 23.25 | 14.01 → 23.70 | 18.40 → 23.84 | 6.17 → 7.96 | 124 → 1 | 2 → 0 | 310.04 → 150.47 |

**Cost in the most delayed crowd.** The character advanced 1.95 → 18.84 times per second. Stereo output dropped 26.14 → 21.48 pairs per second. The older renderer did very little independent animation in that case. The fake headset can reuse a readback for an unchanged tracking token. It also reads the images synchronously when the token changes, so presenter costs can differ from SteamVR.

The [48 observations](PlayerTrace5012.csv) retain all ten measured stalls in the old control that failed a movement check. Nine received no independent animation and one gained no changes beyond the scenery updates. The fixture backports delay controls and observations to the [old renderer](https://github.com/gkoogz/GW2VR/commit/057e747495ab0dd69ad80b992d7da33c3b762219). This measures the combined effect of changes since that build. [The earlier report](Release5011.md) describes a separate comparison against 0.9.50.10.

The fixtures use 268 × 240 software-rendered pixels per eye, camera turns, lateral movement and linked skinned and streamed parts. On two out of three pose posts the reported camera shifts up by 8 cm after the draw. The crowd adds 127 skinned draws and 185 other props before the player. The first delay applies to the scenery query and the second to the pose query. The [68 / 31 delays](Release5011.md#choosing-representative-delays) come from different recordings. The 400 / 60 case deliberately stresses scene delivery. Only the test executable uses these delays.

**Startup still hitches.** Each trial has a warmup and about five seconds of measurement. In the new build's 24 warmups the longest character hold lasted 478.07 ms, with a 430.58 ms peak stereo interval. Six holds crossed 200 ms during warmup.

## Slower game frames

Here the simulated game loop itself was capped. Each row combines the regular and crowded versions of both delay settings, one run each. Rates use the measured wall time for the window. The game can miss its ceiling. The pose arriving at a window boundary may have come from a previous post. [All 12 intervals](PlayerSource5012.csv) are included.

| Game ceiling | Posts/s | Character/s | Stereo pairs/s | Scenes/s | Holds ≥200 ms | Peak hold in ms |
|---|---|---|---|---|---|---|
| 10 Hz | 9.62 | 9.47 | 31.44 | 2.34 | 3 | 256.22 |
| 15 Hz | 13.91 | 13.66 | 28.38 | 2.79 | 0 | 165.16 |
| 20 Hz | 17.75 | 15.31 | 25.60 | 3.18 | 0 | 183.19 |

At 10 Hz a single game interval already lasts at least 100 ms. The extra stereo submissions change the view between available poses. They cannot provide an animation the source never rendered.

## Image and timing checks

The fixed-camera pixel test uses two-pixel steps in both directions, a 15 Hz game ceiling and a 400 / 60 delay. Across two software runs all 302 measured pairs matched the expected source displacement. Each run starts with a reference frame. All eight edges moved together on 143 transitions and held steady on 157 repeats. The [unchanged pose tests](../tests/PoseRecoveryTests.inl) also matched all 900,000 pixels in both eyes over three paths.

A separate RX 7900 XT hardware check used the same synthetic 11-part actor, two D3D11 devices and a simulated headset. All 96 measured stereo pairs matched the expected displacement. Both eyes and both sets of edges moved together on 74 transitions and stayed fixed on 21 repeats after the initial reference pair. The test used a 320 × 240 source, 268 × 240 per eye and a 40 ms wait for each display frame. Its rate is intentionally limited. The check exercises the device path without running GW2 or SteamVR.

The [transition timing experiment](Release5011.md) forced a switch back to the unmodified scene pose. The first such switch took 364 and 377 ms using the previous resource layout and 73 and 82 ms using the retained inputs. All four software runs had startup stalls. These timings include software rendering and readback. They cannot predict driver behavior on a headset.

Two experimental lighting shaders were left out. The Radeon comparison used 12 saved views, three timing rounds in rotating order and a 1,821 × 1,821 target. For each view the pixel checks used the same source and lighting history. The specialized shader changed 18 of 39,792,492 pixels by at most one color step. Its median relative savings were 6.06% on the lighting pass alone and one view was slower. The separate sky and geometry passes changed 4,928 pixels, with a peak difference of 80 levels. Neither experiment established a meaningful whole-frame gain.

A separate comparison tested skipping older queued readbacks once a newer complete pose was available. In 16 software runs across four workloads, the experiment skipped an average of 23–134 MB per run depending on the workload. The measured gain ranged from zero to 0.76 character changes per second. Stereo throughput fell in two workloads, so this build keeps the existing completion order.

## Check a session

The add-on writes numeric counters to the normal Nexus log. To examine a session offline, run

```powershell
python tools/MeasurePlayer.py "path/to/addons/Nexus/Nexus.log" --stalls
```

The slowest moving window and the longest individual hold are independent. Repeated stereo pairs during a hold mean the display received an unchanged character. Long gaps between pairs can also contribute. A slow desktop callback in the same interval is only a clue. Missing timing on older builds appears as `null`. The [sampling notes](Animation.md) explain coverage and quality checks.

To rerun the synthetic cases, build the Release `WorldTransitionTests` target for Windows x64 with testing enabled. Examples follow.

```powershell
.\WorldTransitionTests.exe --warp --visible-player
.\WorldTransitionTests.exe --warp --strafe-layered 400 60 --game-hz 10 --timeline
.\WorldTransitionTests.exe --warp --strafe-busy 68 31 --timeline
```

The release checks covered 86 selected Windows tests and 115 Python tests. The software HUD checks use synthetic name and dialog markers. They do not establish live inventory hit accuracy, real dialog coverage or the absence of nameplate flicker during gameplay.
