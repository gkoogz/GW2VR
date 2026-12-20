# GW2 VR 0.6.0 · Live stereo and readback

**The largest improvement is time returned to GW2.** In the final live Steam run, we alternated where geometry and texture copies executed on 50 consecutive captures. Both groups had a median of 379 native draws. Game-thread readback fell by **5.73 ms per capture, or 80%**. The copies still took about 6 ms on the worker. End-to-end latency in this control changed little.

| Final alternating test | Samples | Median game read + unmap | P95 | Median capture to both eye commands |
| --- | ---: | ---: | ---: | ---: |
| Copy on game thread | 25 | 7.18 ms | 7.63 ms | 49.13 ms |
| Copy on worker | 25 | 1.45 ms | 1.54 ms | 48.71 ms |

The next table compares the short center-view refresh tests. Each row reports medians. A higher request rate was part of the throughput experiment. With the old limit, all four runs produced 50 new pairs.

| Build and window | Native draws | Game read + unmap | Private preparation | Capture to eye commands | New scenes / 4.7 s |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0.5 baseline, 80 ms minimum | 410 | 9.87 ms | 24.45 ms | 61.74 ms | 50 (10.6 Hz) |
| First pass, 80 ms minimum | 418 | 7.58 ms | 20.34 ms | 69.07 ms | 50 (10.6 Hz) |
| Second pass, 80 ms minimum | 317 | 1.22 ms | 7.96 ms | 48.39 ms | 50 (10.6 Hz) |
| Final pass, 80 ms minimum | 388 | 1.44 ms | 10.48 ms | 50.79 ms | 50 (10.6 Hz) |
| Second pass, no timer | 318 | 1.21 ms | 7.74 ms | 44.35 ms | 91 (19.4 Hz) |
| Final pass, no timer | 381 | 1.44 ms | 9.56 ms | 50.35 ms | 83 (17.7 Hz) |

The first pass packed geometry reads and shared lighting on the GPU but regressed capture latency. The second added worker copies, reused shared-resource imports and packed constant buffers. The final run exercised those changes with more draws and added the alternating test. It delivered 184 batches including calibration, 184 paired GPU imports and 184 light imports with no failed geometry maps or staging exceptions. All 183 refresh batches reported the lighting composite in both eyes. The XR simulator reported 3,625 projection frames and one mono quad over the full session. Those totals include the initial hold and repeated head renders of the same scene.

In the final uncapped interval, 874 geometry stream slices required 16 maps at the median. Constants and textures are separate. The median XR dispatch took 0.55 ms and the renderer created six private buffers. The first private preparation still took 1.35 seconds before the timed refresh windows. No immutable texture cache hits occurred. Normal mutable texture and geometry data still move through host memory. The last frame reported 35.0 MB of CPU-staged images. The 24 Hz slider is a ceiling, with automatic updates off by default and a starting value of 6.

## What the eyes saw

| Final recording | Left lit | Right lit | Comment |
| --- | ---: | ---: | --- |
| Forward, raw materials | 91.68% | 91.62% | Supported native draws only |
| Forward, same scene with lighting and fill | 99.92% | 99.90% | Includes depth reprojection and estimated sky |
| Up 35°, edge option off | 63.14% | 63.09% | Same pose and source as the next row |
| Up 35°, edge option on | 99.05% | 99.01% | Large sky gap filled with estimated color |
| Forward, scene 134 | 99.91% | 99.88% | First of five refreshed recordings |
| Turn 40°, scene 145 | 99.28% | 99.25% | Close wall, gate and courtyard |
| Turn 90°, scene 155 | 98.14% | 98.29% | Close masonry and bright decorations |
| Rear, scene 166 | 96.78% | 96.68% | Arch, vegetation and a gap at the horizon |
| Lean 15 cm, scene 177 | 99.73% | 99.63% | Forward view offset laterally |
| Turn 270°, initial scene | 91.50% | 91.53% | Large missing region below the sky |

The game supplied one camera view per observed post. It stayed fixed during the 897-post camera check. At 180°, 1,024,474 of 1,032,852 shared left-to-right native depth samples agreed within 2 cm or 2%, whichever was larger (99.19%). The opposite direction agreed on 1,021,964 of 1,030,361 samples. Near geometry showed more disparity than distant geometry. Returning to center after 360° changed just 16 left and 15 right pixels above threshold in the frozen native pass. These checks do not establish accurate lighting, complete hidden surfaces or a comfortable headset experience.

## What the build does

- The game thread packs index, vertex and instance streams into reusable staging pages. It maps them after the GPU event, reads constants and continues. A worker copies the mapped bytes, checks the index ranges, trims vertices and widens indices. The game thread unmaps the resources. All operations on the game device context stay on its owning thread. Keep hot loading disabled. Forcing an unload from another thread during an outstanding mapping can prevent the usual retirement step.
- The 2560 × 1440 BGRA lighting texture at slot 14 travels through a keyed GPU surface. Each successful transfer avoids a 14,745,600-byte trip through CPU memory. Unavailable or busy exports use ordinary staging. A failed import invalidates that light for the batch. The captured scene color and depth also travel over GPU surfaces. Cached imports still acquire a fresh key per publication.
- The private renderer groups eligible shader constants into aligned ranges and falls back to individual buffers on unsupported devices. It prepares the next scene in the background and swaps complete draw lists between stereo pairs. It can queue one more capture once the headset device owns all three images. No game camera steering is required to turn or lean in the captured geometry.
- **Soften view edges** blends lighting near the camera boundary. The renderer only samples the original scene where depths agree or a closer reconstructed foreground is supported. At open upper edges it estimates sky from far-depth samples. Beyond local support a broad tint requires at least five independent top strips with three of four far-depth samples. This only colors empty rays above the capture horizon. It cannot reveal a hidden building, tree or terrain. There is no change to the regular add-on’s rendering path.

## How to read the timings

The test used Steam, Nexus and Good Render 1.14.1 in Heart of the Mists. The character and game camera stayed still. The simulated headset used 64 mm IPD and two symmetric 1120 × 1000 targets. Each refresh window accepted requests for 4.7 seconds and allowed another 0.3 seconds to drain. The first two windows keep the simulated head centered. The third includes turns and a lean. First calibration, shader setup and the fixed-view checks are outside the refresh timings.

The tables use the upper middle sample for even counts and index floor(0.95 × count) for P95. **Game read and unmap** sums the initial read and later retirement for each individual batch. The copy job is included in that number only for the synchronous control. The regular worker copy and unpack times occur off the game thread. Staging is separate. **Capture to eye commands** starts at the first accepted capture attempt and ends after both eyes' drawing commands have been issued. It includes frame scheduling and time waiting for the next eye pair. It does not measure GPU completion, physical display latency or headset frame rate. Intervals include some test-only probes. Runs differ in the number of players, scene contents and draws.

The simulator records final eye buffers only when the build-time option is enabled. The supplied GIFs alternate the actual left and right eye from one scene every 400 ms. No interpolated viewpoints or artificial horizontal shifts are applied. The sky comparison uses the same original frozen packet and pose for both settings. The other refreshed views can use separate packets. Brightness uses the full uncompressed RGB images before GIF encoding, with a threshold above 8/255 in any channel. Brightness and differing pixels are not measures of scene completeness.

## Reproduce the analysis

From the source project run `python tools/MeasureCapture.py docs/Live060-third.txt`. The script also accepts the second report. The first report predates split timing. The [engineering guide](Engineering.md) covers building the simulator and the opt-in frame recorder. The test DLL is excluded from the two Windows packages.

All three live runs completed with simulator validation OK and a clean game shutdown. The temporary simulator and Good Render files were removed and the hashes of the original four Nexus configuration files and three installed add-on DLLs were verified. Live tests used the simulator version of the renderer. The physical headset, interactive OpenXR controls, actual player movement and manual multi-angle capture in GW2 remain unverified.

The next priorities are reducing remaining mutable texture transfers, measuring longer frame-time distributions, and collecting real scenery from additional camera directions. Brightness at the edges can improve without a single new surface being rendered. The headset still cannot recover every off-camera object, full dynamic lighting or postprocessing from one forward game view.
