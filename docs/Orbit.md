# Heart of the Mists · Stationary 360° experiment

We ran the Steam client three times on December 17 with Nexus, Good Render 1.14.1, a Radeon RX 7900 XT and a simulated OpenXR headset. The player turned the in-game camera with a horizontal right-drag while standing still. Each time, the simulator held the original view, then took three more observations at quarter turns. The client kept running while the simulator rendered and timed head turns. We tested the simulator with real game draws. The real OpenXR Lab DLL, its controls in GW2, headset transport and comfort still need a headset test.

## What a head turn shows

A draw hook can only record what GW2 actually submits. A single front capture includes some geometry beyond the visible image. It misses entire objects behind the camera. The Lab now accepts additional geometry as the user turns the camera. The zoomed-out camera traveled almost 30 metres between the front and back observations. Each capture needs a rigid camera translation as well as a rotation. We replay the textured draws in a common coordinate system with one depth buffer per eye. Where depth agrees, Good Render supplies the game's world color. Several saved color and depth views also fill some missing surfaces. The result mixes native rendering and reconstruction. The soft sky and haze are estimates.

The **Level horizon** option removes the game's downward pitch from the reference for head yaw. Head pitch, roll, lean and eye spacing still apply. **Move closer** estimates the orbit radius from opposing views. At 63%, it advances toward the character along the starting camera direction and lowers the eyes by an additional fifth of that distance. This can move the observer out from under a nearby arch. It can also expose gaps and clip through scenery.

## Three runs

1. First report · 354 front draws became 2,172 per eye. Reusing graphics state cut mean CPU submission from 2.915 to 1.452 ms per pair. There were no optimized pair intervals above 16.67 ms in this five-second window. This run kept the merged set frozen.
2. Second report · 395 front draws became 2,398. Moving the observer forward 9.56 m revealed the far side of the arch. The first front refresh lost all 2,003 saved draws, even though the lighting remained. The original diagnostic did not record which check failed. This run cannot support a performance claim for simultaneous four-angle geometry and live updates.
3. Final report · 352 front draws became 2,054 per eye. The extra 1,702 draws and their lighting survived all 132 front updates. We saw 28.09 new front scenes per second during the 4.7-second request window. The last four recordings still used 1,702 supplementary draws plus 401 fresh front draws each. The initial camera was too close to a stone arch for a useful view behind it. The 9.59 m advance exposed the gate and the courtyard. The return from 360° matched the initial closer image within eight digital levels per channel at more than 99.98% of pixels in each eye.

The final build validates the refreshed camera, color, depth and draw budgets before replacing the previous panorama. A failed update keeps the previous scene. A combined refresh has a 512 MiB resource payload limit, up from 448 MiB for initial angle collection. The final run used 323,634,944 bytes for side payloads and 86,107,512 bytes for the first fresh front. The second run did not have these counters, so its exact rejection cause remains unknown. The Lab also checks for an off-axis refresh and keeps the prior pair during pauses.

The three supplementary captures came from 90.69°, 180.43° and 271.13°. At 270° the left eye's exact black area fell from 7.02% to 5.96% at the original viewpoint after all views were added. At the closer viewpoint the same direction had 1.64% exact black. Advancing made other headings worse. In the forward view the same measure rose from 0.20% to 2.66%. The metric does not count flat sky extensions, near-black holes, stale meshes or incorrect lighting. After the live refresh the upper part of the 270° view has a particularly large gap.

## What the timing measures

The simulator now schedules against a fixed 90 Hz clock instead of sleeping a fixed interval after rendering. Direct comparisons between builds with different schedulers would be misleading. The full and optimized measurements in each report use the same frozen scene and clock. Only the D3D11 state and transform reuse policy changes. The separate moving-front measurement runs on a changing scene. All sweeps last about five seconds. The request window is 4.7 seconds, with 300 ms for completion. Repeated pairs use a new pose even if the scene is unchanged.

| Final run | Pairs/s | CPU mean per pair | GPU median / p95 | Pair gap p95 / max | Gaps over 16.67 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Updating one view | 89.81 | 0.23 ms | 1.42 / 2.29 ms | 13.19 / 22.53 ms | 1 |
| Four views, full binding calls | 90.02 | 2.99 ms | 5.33 / 6.21 ms | 12.57 / 25.30 ms | 2 |
| Four views, reuse | 89.81 | 1.36 ms | 5.29 / 6.10 ms | 12.08 / 30.73 ms | 5 |
| Updating front with frozen sides | 89.80 | 1.75 ms | 5.37 / 14.67 ms | 16.40 / 23.56 ms | 17 |

The optimized fixed-scene run used 8 transform uploads instead of 4,108 per pair and reduced binding calls from 41,080 to 23,798. This saved about 54% of native CPU submission time. It did little for the median GPU cost, and some long intervals remained. With simultaneous updates, 17 gaps exceeded 16.67 ms in 449 pairs. The front scene was a median of 51.35 ms old. The other three views were much older.

CPU time covers native submission for two eyes. GPU queries include the eye passes and composite, read back later without a flush. Intervals measure simulator submissions. They do not include a physical compositor, encoding, streaming, decoding or display scanout. The tests used 1120 × 1000 images per eye. A higher headset resolution can raise GPU time significantly.

## Inspecting the evidence

The separate stereo archive contains two-frame GIFs made from the final captured eye buffers. Each frame lasts 400 ms. The tour steps through twelve headings in 30° increments. Its playback speed illustrates disparity and missing scenery. Use the timing table for performance. At a fixed original observer position, the Compare GIFs show the single-view control on the left and all available views on the right. The Orbit GIFs use a closer position. The Refresh GIFs were captured after the front update test. Pixel motion between eyes can also come from imperfect lighting or visibility.

For the raw reports, run `python tools/MeasureCapture.py docs/Live080-third.txt` from the source tree. The simulator build switches are in [Engineering.md](Engineering.md). Angle collection is manual and temporary. The source archive contains no game textures, geometry dumps or shader binaries.

## Remaining limits

The in-game camera still determines what can be observed. Previously captured directions can contain frozen or duplicate players, incompatible lighting, missing terrain and black holes. Glass, particles and other transparent objects can render out of order. Entirely unseen surfaces cannot be recovered by a different eye matrix. For continuous exploration the renderer still needs fresh world data outside the current frustum, a way to invalidate moving objects, and reliable low-latency pose delivery. Avoid combat with this experimental build. [Setup and controls](MaterialLab.md)
