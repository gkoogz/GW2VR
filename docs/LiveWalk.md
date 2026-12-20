# Lion’s Arch · Rear geometry during a walk

**GW2 VR 0.9.3 experimental** · December 17, 2026 · Steam · GW2 build 211934 · Nexus and Good Render · 1120 × 1000 per simulated eye

A 37.73 m crossing of the plaza kept the game camera pointed toward the canopy. The simulated headset turned a full circle during movement. The arch behind the character appeared in both eyes before the first step, midway through the turn and after stopping. **The gate is back. Continuous world visibility remains incomplete.** Compare the open space above the gate with the cliff and buildings in the supplied reference.

## What changed

GW2 selects different geometry for the main camera and for shadows. In an earlier survey of this road, 707 depth-only mesh families were absent from the corresponding full-color pass. Across 5,524 observed posts and 583,383 D3D11 query completions, the immediate-context probe saw zero occlusion queries, occlusion predicates or bound predicates. This narrows the search to earlier visibility selection and the add-on’s own filters. It cannot distinguish CPU frustum culling, other visibility tests, level-of-detail selection or unobserved command paths. The add-on leaves GW2’s executable and camera behavior unchanged.

The experimental renderer reads indexed triangle draws that GW2 already sends to the shadow atlas. It matches immutable vertex and index buffer slices to the same frame’s camera pass, replays vertex shaders on a worker using D3D11 WARP and fits each shadow tile into camera space. The first two tiles had 60 of 65 and 68 of 78 matching groups supporting their transforms. These checks validate shared surfaces. They cannot guarantee that every recovered object is correct.

Earlier code ignored instanced shadow draws and could discard every copy of a repeated mesh when one copy was visible in the main view. The new path tests placements separately and checks additional vertex formats. The first capture recovered 455,402 triangles across 554 placements, including 353 instanced placements. It rejected 441 duplicates. In particular, it kept an extra placement of the 28,446-index mesh and rejected a duplicate of it. Observed index counts give selected families priority within a bounded capture. They do not establish object identity or authorize a transform.

The renderer projects the extra triangles independently for each eye with a small depth bias favoring coplanar textured geometry. Gray surfaces have no corresponding full material in this pass. No image from the supplied references was used to fill holes.

## Measurements

The simulator recorded a 64 mm eye separation, a 9° downward head tilt, an observer 2.8 m behind and 1.9 m above the character base, and a maximum game camera yaw change of 0°. GW2 had high shadows with three cascades at 2048, high LOD distance and all reflections. No preliminary camera pan was used.

| Rear sample | Travel | Main pass | With shadow meshes | Empty pixels filled | Gate region under 125 m |
| --- | ---: | ---: | ---: | ---: | ---: |
| Before moving | 0.00 m | 57.63% | 97.53% | 893,734 | 20.39% → 100.00% |
| During movement | 15.89 m | 58.32% | 92.33% | 761,809 | 27.39% → 100.00% rounded |
| After stopping | 37.73 m | 67.58% | 87.49% | 445,987 | 28.68% → 95.13% |

The middle columns count pixels that contain nonzero depth in both eye buffers pooled together, out of 2,240,000 pixels per pair. The simulator copied depth immediately before and after drawing the extra triangles at the same pose, before color fill. Sky is part of the denominator. The last column uses a fixed rectangle, x 360–759 and y 200–499, with an axial depth cutoff. Across all three samples, this rectangle rose from 25.49% to 98.38%. A filled pixel alone cannot establish which object was drawn, or how accurately. These figures do not measure the percentage of the world that is present.

The previous run with narrower capture filters reached 77.3% whole-frame depth at the rear mid-walk sample. The expanded run reached 92.3%. Those two walks had slightly different positions and actors. The within-frame comparison in the table is the controlled measurement.

**Road check.** In the central rear road rectangle, x 400–719 and y 510–819, all 595,200 pixels across six images had depth under 50 m before the extra triangles. None of their depth values changed when the new meshes were added. The largest relative step between neighboring depths in this region was below 0.86%. Streaks still appear in the composite. A missing ground plane does not explain those particular pixels. The check says nothing about the more distant road or areas outside the rectangle.

## Reading the GIFs and data

- **360-LR** shows all 13 sampled stereo pairs from the first turn at roughly 30° intervals. Each pair used a different primary scene. The headset turn ended at 31.77 m, before forward movement stopped. GIF timing is slowed to 400 ms per eye.
- **Depth-LR** plots the two depth buffers at three rear poses, alternating eyes. Teal marks pixels that went from empty to occupied. Dark blue is empty. The brighter gray tones represent nearer surfaces.
- **Gate-Compare** alternates eyes with the same held scene, sequence 214 at 180°, at the end of the walk. Compare the main geometry on the left with the extra geometry on the right. The rendered colors can change too. Use the depth plot to isolate the geometry.
- **Before-LR**, **Rear-LR** and **After-LR** show the three actual rear poses in the table. **Side-LR**, **Other-Side-LR** and **Front-LR** show the other directions. These are simulator outputs from the running game.
- In walk.csv, samples 26–30 are stationary, 100–112 cover the turn in motion, 120–132 cover the second turn after stopping, and 52 and 60 are the held comparison. The geometry age columns refer to the primary scene and its retained color draws. The shadow cache has separate timestamps.

## Timing and remaining work

The first five seconds produced 444 stereo pairs at 88.7 Hz and 63 distinct primary scenes, about 12.6 world updates per second. Median primary age was 112 ms. The 95th percentile pair interval was 17.23 ms with a 50.07 ms maximum. A headset can turn between world updates, but moving objects can lag. No physical headset or live OpenXR display was tested.

The first shadow layer took about 8.5 seconds to arrive during startup. Two background renewals reached the renderer approximately 1.97 s and 1.73 s after their source captures. The renderer requests another sample after 11 m or 90 seconds with a one-second minimum interval and one solve at a time. It keeps up to three layers within 3.6 million expanded vertices, 55 m and 240 seconds. The test retained two layers by the end. The oldest surfaces may be stale even when the main scene is current.

The cliff above the arch is missing, some roofs float, side structures are incomplete and some near surfaces show artifacts. The last renewal reached the 600,000-triangle limit. The initial capture staged 123 of 811 observed instanced calls. A useful next experiment is to classify missing cliff and facade draws against a real rear-facing reference, then separately count submissions absent from all observed passes, submissions rejected by calibration and submissions lost to the capture budget. More capacity alone cannot recover surfaces that GW2 never submits.

## Repeating the diagnostic

For headset use, follow the Material Lab guide under **Walk without panning**. Only the diagnostic build contains the movement buttons and eye recorder. For that build, configure CMake with BUILD_TESTING, GW2VR_SIM_WALK, GW2VR_SIM_FASTWALK and GW2VR_SIM_EYE_PAIRS enabled. Use the GW2VRSim target alone as the temporary VR add-on. Use a clear route and start the stationary capture. The walking cue allows one forward movement or manual movement. The recorder writes locally into the build’s eyes directory.

With the report and eyes directory in a new run folder, run the following from the source root. The two measurement tools use Python and NumPy. The GIF scripts use Node.js, FFmpeg with drawtext, ffprobe and Segoe UI on Windows.

```text
python tools/MeasureLiveWalk.py run/eyes run/report.txt run/walk.csv
python tools/MeasureRearLandmarks.py run/eyes
node tools/PlotRearDepth.cjs run run
node tools/EncodeWalk.cjs --input run/eyes --out run
```
