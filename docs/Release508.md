# True VR Mode 0.9.50.8

## Why the character can freeze

The headset can show a new view of a stationary pose. In a recording on 0.9.50.6, movement intervals had a median of 24.70 stereo pairs and 10.16 observed pose changes per second. The five-second summaries can hide shorter freezes. [The previous revision](Release507.md) added direct measurements of unchanged poses and started using the earlier camera transform when it is a verified match for the character.

This revision removes work that blocked fresh character poses in the software simulator. The sky atlas has six 1,024 × 1,024 faces. Previously every new scene visited every texel regardless of where the camera pointed. [SkyTiles](../src/SkyTiles.h) tests 32 × 32 blocks against the four planes of the **source** lens. Each test includes the entire block and a small margin for rounding. A face seen earlier stays eligible until the last sample has expired and been cleared. A change of world clears both the observation and its color and age data. A missing command buffer keeps the full scan available.

[The sky shaders](../tests/LitStereo.h) still use the original resolution, foreground rejection, summed color and history weights. The first measured front-facing synthetic view scheduled 1,384 of 6,144 blocks. A recent full turn can leave many more blocks active. Neither this optimization nor the HUD coverage test changes the game's visibility cone.

## Measurements

This is an offline comparison on Microsoft's WARP software renderer using a simulated OpenXR display at 60% (268 × 240 per eye). One animated body has a streamed clothing mesh. The desktop view supplies new game frames as the synthetic headset turns. The software display is small and the synthetic scene is simple. **These rates do not predict a Steam Frame frame rate.**

Each condition ran six times. The table uses the second five-second window of each run, after startup, and divides the total counts by the total elapsed time. The three builds ran once in each of the six possible orders. The other comparisons alternated which build ran first.

| Case | Revision | Seconds | Poses/s | Pairs/s | Scenes/s | Holds ≥100 ms | Holds ≥200 ms | Longest hold |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Character | .6 | 30.16 | 7.06 | 15.95 | 6.20 | — | — | — |
| Character | .7 | 30.35 | 14.53 | 16.54 | 5.96 | 181 | 0 | 170 ms |
| Character | .8 | 30.17 | 20.82 | 22.67 | 9.28 | 3 | 0 | 124 ms |
| Strafe | .7 | 30.28 | 14.79 | 16.74 | 5.91 | 179 | 0 | 180 ms |
| Strafe | .8 | 30.15 | 20.99 | 22.52 | 9.39 | 0 | 0 | 96 ms |
| Deliberately stalled HUD | .7 | 30.36 | 8.92 | 10.67 | 5.17 | 161 | 24 | 503 ms |
| Deliberately stalled HUD | .8 | 30.14 | 13.70 | 15.56 | 7.17 | 52 | 24 | 362 ms |

The tests reported no reversed poses, mixed clothing or disagreements between eyes. The strafe test used a moving camera and deliberately displaced the final camera report. It offered a matching earlier report. A real game can supply two incompatible reports and a pose must still be withheld. Pose changes count coherent updates submitted to the eyes. They do not guarantee an identifiable, visible player on each pair.

The HUD test forces a 260 ms stall after every 19 labeled pairs. It also reads the presented eyes back to the CPU. Its rate cannot isolate ordinary HUD overhead. Including startup after the first label, the .8 test found a label on both eyes in 885 of 887 pairs. Labels appeared on all 42 first pairs after stalls. Both eyes agreed through 132 transitions of a synthetic confirmation. Two missed labels remain in the measurements. Open the inventory and cancel a real confirmation in a live test before relying on that path.

The [sky comparison](../tests/LitStereoTests.cpp) checked 108,003,276 texels across 15 captures. The two paths agreed byte for byte in the raw atlas, both filtered cubes, all their mip levels and the separate coverage counters. The cameras crossed face boundaries and timestamp wrap, looked almost vertically up and down, lost sight of the sky, turned filtering off and on, waited out history and changed worlds.

### How to reproduce

Use the Windows Release build with tests enabled. The selected tests use the software renderer.

```powershell
ctest --test-dir build -C Release --output-on-failure -R '^(SkyTilesSoftware|PlayerPipelineSoftware|PlayerHudSoftware|PlayerStrafeSoftware|PlayerStrafeControlSoftware)$'
python -B tools/MeasurePlayer.py "path/to/Nexus.log" --windows
```

Compare the movement group at the same location, eye settings and GPU limits. In **Ctrl+Alt+V → Settings → Eye resolution**, 60% is a useful starting point. Leave **Adapt world resolution to GPU load** enabled. Watch the longest unchanged pose, the counts over 100 and 200 ms, the world render size and the measured GPU time. The build leaves the saved eye size and GPU settings alone.
