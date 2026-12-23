# True VR Mode 0.9.50.9

## Character motion and GPU load

In the last available Steam Frame recording on 0.9.50.6, 50 five-second intervals included movement. The median rates were 24.70 stereo pairs, 10.16 observed player pose changes and 7.54 full scenes per second. The slowest movement interval averaged 7.39 pose changes per second. That recording cannot resolve a brief drop to two steps per second or identify the avatar by name. It predates the [pose capture changes](Release507.md) and [sky optimization](Release508.md).

The [GPU sampling interval](../src/StereoGpuTime.h) still targets one query every four pairs. With adaptive rendering on, after 180 ms it takes the next available sample even if fewer pairs have been presented. Only one set of queries can be outstanding. The worker never waits for a result. [WorldBudget](../src/WorldBudget.h) distinguishes a stopped display from a display still submitting pairs between slow measurements. It needs two valid overload measurements for the same render size. A long CPU stall alone cannot lower the resolution.

The [timing test](../tests/EyeResolutionTests.cpp) ran at 2, 3, 4 and 5 simulated **stereo pairs** per second, with a 120 ms GPU result every fourth or seventh pair and two different reported display periods. The previous controller missed 12 of those 16 cases. This build responds at the second valid sample in all 16. Low rates of **character animation** can also occur at much higher stereo rates. The test isolates one failure mode.

## GPU measurements

The 60% test output on a 3,036-pixel recommendation is 1,821 × 1,821 per eye. Under overload the tested world size drops to 1,275 × 1,275 before upscaling. The HUD and pointer still draw at the requested output size. Fine world detail can soften.

[LightingCost](../tools/LightingCost.cpp) replayed the same 12 archived views from six capture folders at both sizes. Each size used two warmups and three timed draws per view. Test order alternated by folder. The hardware run used an RX 7900 XT, GPU timestamps, one eye at a time and two seconds between draws. The comparison includes lighting and the smaller image’s upscale. It excludes reference preparation, geometry, UI, streaming and presentation.

| Measurement | Result |
| --- | ---: |
| Median of 12 per-view medians at 1,821 | 3.51 ms |
| Median of 12 per-view medians at 1,275 | 2.23 ms |
| Median of paired time reductions | 35.6% |
| Range of paired time reductions | 21.3–42.1% |
| Longest draw at 1,821 | 4.08 ms |
| Longest draw at 1,275 | 20.78 ms |

The separate reference stage also had seven outliers above 10 ms in 72 timed samples. Clock changes and GPU scheduling can affect these isolated measurements. A separate single-thread WARP software run saved a median 45.0% in this same eye pass. Neither comparison measures sustained gameplay. No live GW2 or Steam Frame performance result is available for this build.

To reproduce the timing check, run the following in a local capture directory containing pose 00, pre-HUD color and depth. Original captures stay private. Omit `--gpu-spaced` for WARP.

```text
LightingCost.exe --gpu-spaced --scale 1821 1821 3 0
LightingCost.exe --gpu-spaced --scale 1275 1821 3 0
```

## Steering and interface continuity

[Bridge](../src/Bridge.cpp) now synchronizes only the textures each device copies. When steering hides the pointer and the same layout is already available, the camera advances without a keyed texture lock or a GPU flush. The producer and reader check their own destination, including after switching pending packets.

A display and game stall can leave one incomplete transition back into a scene. [HudDraw](../src/HudDraw.cpp) can show a complete decoded packet for just the first pair after a 180–400 ms interruption. It uses the packet’s own camera and requires the same device, dimensions and generation. This does not extend pointer targeting, allow repeated stale frames or preserve a panel across a map change.

Eight instrumented simulated runs included 56 deliberate 260 ms pauses and 166 confirmation changes. The test found the label in both eyes on 1,177 of 1,177 measured pairs, including the first pair after every pause. These tests use synthetic names and confirmations. A real inventory edge, a busy fight and the WvW confirmation still need a headset check.

## Release binary checks

Six more runs of each WARP scenario used the release test executables at 268 × 240 per eye with a simulated headset. The matched strafe case recorded 627 pose changes across 675 stereo pairs in 30.15 warmed seconds, or 20.80 changes per second. Both eyes agreed throughout. There were three holds of at least 100 ms and none reaching 200 ms after warmup. The longest warm hold was 119.53 ms. Startup was less smooth, with a hold as long as 743.27 ms. The previous build averaged 20.99 changes per second in this scenario. Allow for normal timing variation.

The additional interface runs found a label on both eyes in 886 of 886 pairs, 42 successful resumes and 133 synthetic confirmation changes. Warmed pose changes averaged 13.79 per second under the deliberate interruptions. The stall test includes a readback of both eyes.

## In the headset

Keep your GPU limit. Choose **Ctrl+Alt+V → Settings → Eye resolution → 60%**, apply, and leave **Adapt world resolution to GPU load** on for the first comparison. Installing the DLL preserves your saved settings. Compare the same scene while walking and strafing. The [timing reader](../tools/MeasurePlayer.py) separates movement from stationary periods and records holds reaching 100 ms and 200 ms in new logs.
