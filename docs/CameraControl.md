# Can the desktop camera become one eye?

**We can steer GW2's camera. Making the game render an OpenXR eye requires additional control over where that camera is, its lens and when the game uses it.** At the zoom used here the difference is measured in metres even with the character standing still. Orbit is the better candidate for reusing the center of the image. Neither mode can simply drop a stereo render.

## What is under our control?

- GW2VR already controls both replay eyes. [WalkObserver](../tests/WalkAnchor.h) places the viewer and [HeadView](../src/HeadView.h) places the eyes again for the latest pose. This works with the geometry GW2 submitted. [Earlier visibility tests](Visibility.md) found whole meshes absent from the draw stream when the native camera faced away.
- [CameraDrive](../src/CameraDrive.h) steers the native game camera through the existing input path. [StereoFraming](../src/StereoFraming.h) biases its direction in Fixed Mode to help keep nearby scenery available. The extra turn in the table is partly intentional. The player still sees the requested head direction.
- [ArenaNet's camera options](https://www.guildwars2.com/en/news/get-ready-camera-changes-are-coming/) adjust zoom, height, shoulder offset and field of view. The [Nexus header](https://github.com/RaidcoreGG/Nexus-API/blob/main/Nexus.h) includes free look, zoom and reverse game bindings. Its hook utility does not define a camera contract. [Good Render](https://github.com/HasKha/gw2-good-render/blob/main/include/good_render.h) provides a read-only camera. Its first documented world event follows opaque geometry. I found no documented setter in either API for an arbitrary eye pose and asymmetric lens before GW2 chooses the visible scene.
- A [historical camera tool](https://github.com/noggaholic/machinima-studio#license-and-terms-of-use) warns against use on official servers. These measurements used the existing GW2VR input and rendering paths. No free-camera utility or game memory edits were used. [ArenaNet's policy](https://help.guildwars2.com/hc/en-us/articles/360013625034-Policy-Third-Party-Programs) applies to third-party programs.

## Two live camera runs

One stationary character in the same location. One 30-second trajectory per mode. Live Steam GW2, True VR with Smooth head motion, simulated Steam Frame at 60% and 1,821 × 1,821 per eye. The simulator requested 80 Hz. The numbers below come from the game camera associated with the stereo scene and the eye transforms used for its presentation. They do not measure headset comfort or motion-to-photon latency.

| Turn held | Game turn in Fixed | Fixed gap | Orbit gap | Smallest possible Fixed left-eye gap using only orbit controls |
| --- | ---: | ---: | ---: | ---: |
| Forward | 0.00° | 0.017 m | 0.019 m | 0.032 m |
| 30° | 30.15° | 7.342 m | 0.042 m | 7.090 m |
| 75° | 83.04° | 18.712 m | 0.039 m | 13.666 m |
| 120° | 128.02° | 25.375 m | 0.037 m | 14.143 m |
| Look up 24° | 0.00° yaw | 3.810 m | 0.026 m | 0.032 m |

The first two gap columns measure the distance from the source camera to the midpoint between the eyes. The last column is a calculated lower bound to **one eye**, assuming exact aim, unlimited height, any nonnegative zoom and the observed shoulder offset. Medians use the last part of each hold. The two runs had different initial game pitches. Both used an orbit radius of about 14.14 m during horizontal holds. A different radius changes the gaps.

An overhead view shows why zoom alone fails in Fixed Mode. Relative to the player, a camera aimed along horizontal direction **d** can run backwards along a line with a fixed sideways offset. If the eye is at **e**, the perpendicular error is its distance from that line. If the eye is ahead of the pivot, there is also a forward error because the game cannot zoom through the pivot. The minimum is the hypotenuse of those errors. During the 120° hold, even a freely adjustable sideways offset would still leave about 7.06 m of forward error. An independent camera provider could move beyond that orbit.

| During movement | Fixed median / 95th percentile | Orbit median / 95th percentile |
| --- | ---: | ---: |
| Distance to midpoint | 8.05 / 24.87 m | 0.40 / 1.51 m |
| Distance to left eye | 8.08 / 24.89 m | 0.40 / 1.50 m |
| Angle between source and eye directions | 5.87° / 10.54° | 1.65° / 6.13° |
| Captured scene age | 102 / 152 ms | 97 / 147 ms |
| Time since stereo render started | 37.8 / 60.2 ms | 35.8 / 56.2 ms |

Each run had 907 samples with yaw or pitch rate over 5°/s. A 20 cm lean with 9° of roll also moved the eyes while GW2 kept its native pose. A controller that only turns the camera has no way to represent that independently.

The analyzer also asks what an exact left-eye camera would miss if frozen for the measured age of each scene. With no prediction, the median direction error would still be 3.04° in Fixed and 2.90° in Orbit. This exercise replays the measured ages. A different renderer could have different timings. Keep late head updates even with better camera access.

The simulator recorded 2,400 and 2,401 projected samples, 1,064 and 1,135 distinct stereo pairs, and 671 and 676 distinct scenes in Fixed and Orbit respectively. These are three different clocks. The experiment made no changes to the player renderer and establishes no frame-rate gain.

## What if we could fill in the camera ourselves?

[CameraControl.py](../tools/CameraControl.py) builds an avatar-relative world-to-image transform for a proposed left eye. It takes translation, rotation including roll, and all four lens tangents. A second calculation uses the programmed head movement and the level desk to generate rays through the center and four corners at 1 m and 20 m. Across both runs the largest disagreement was below 0.000004 in normalized image coordinates. This is an offline consistency check. It does not cause GW2 to adopt the transform.

At identical eye position and orientation, the observed 102.46° × 70.02° desktop projection covers **40.55% of the left eye's submitted rectangle**, or **63.26% by solid angle**. The requested left eye spans 109.49° × 109.47° with an asymmetric center. These quantities describe different ways to measure a projection. Neither measures the fraction a person sees through the physical lens. The checker also clips planes at several depths to the source frustum during the turn. Containment alone says nothing about occlusion, texture agreement or missing draws.

To check how much of the rectangle actually contains geometry, the separate `--eye-camera` test in [SourceProjection](../tests/SourceProjection.cpp) places the desktop camera at the exact pose of each saved left eye. It keeps the original desktop lens and directly counts nonempty reference samples inside it. The calculation changes neither renderer nor recorded data.

| Saved views | Count | Nonempty pixels in lens | Depth edges in lens |
| --- | ---: | ---: | ---: |
| Field | 8 | 38.8% | 56.4% |
| Water | 4 | 42.2% | 59.9% |
| Visibility | 13 | 70.4% | 80.5% |
| Earlier gameplay | 43 | 43.7% | 58.8% |
| All, median per view | 68 | 43.7% | 62.2% |

The recordings include different eye lenses. Across the 68 views the test counted 175,505,967 of 394,695,690 nonempty pixels and 8,825,950 of 13,890,476 depth edges in the desktop lens. **All 69,758,097 nonempty samples within ±30° on both axes were inside**. These are potential rays in a hypothetical exact camera. [Moving a real desktop depth image](SourceProjection.md) tests a different question. A camera farther behind a surface can fit more of that surface into a narrower image and still fail to see around foreground objects.

## What to build next

1. Keep native steering for visibility and keep both replay eyes. Preserve the independent Fixed pivot. Tying it to the moving native camera would turn it into an orbit.
2. An upstream provider would need to accept a predicted pose and asymmetric lens **before visibility**, report the accepted camera and frame identifier, and preserve collision, aiming, UI and cinematic ownership. Visibility needs room for both eyes, even if the game draws just the left. Every consumer of a camera-dependent image must know which camera produced it.
3. A smaller experiment can use Orbit to benchmark just the safely reusable opaque center. Measure paths that remove actual work, including the cost of surface validation and filling gaps. Keep geometry on both sides of depth edges, in transparent passes and wherever the source is missing or late. Reject the experiment if the eyes disagree on silhouettes, particles or lighting, if the fallback flashes, or if full-scene throughput does not improve. The coverage numbers alone do not justify enabling a shortcut.

## Repeat the tests

The numeric probe is compiled into the developer `GW2VRMotionHost` only. Follow [capture storage](RecordingStorage.md) and the [motion host instructions](SmoothHeadMotion.md) first. Each take uses the existing guarded session, unique output files and a fresh claim. The extra numeric file reserves at most 4,097 KiB. It records positions relative to the stationary avatar, camera axes, lens and movement data. Keep recordings private.

Use the `worker`, `camera-01` and `eighty-01` markers for the first take. For the second take in the same process, add `orbit`, `camera-02` and `eighty-02` before arming again. Use a safe stationary spot. The simulated head drives the existing camera controller. Do not mix with Depth, sight, pan or fast motion experiments. After the session restore the normal headset build. The following commands run offline.

```text
python tools/TestCameraControl.py
python tools/CameraControl.py camera-01.tsv camera-02.tsv
SourceProjection.exe --test
SourceProjection.exe --eye-camera 01-0-native-depth.f32
```

The analyzer needs NumPy and the matching `pace-NN.tsv` next to each camera trace. It rejects incomplete, mixed or mismatched submissions. The last command accepts multiple captures in [the existing frame format](SourceProjection.md). The lens-only test reads the reference depth, the matching image dimensions and the camera record. Each output row counts valid surfaces, edges and center samples with their respective in-view numerators. Divide within each view before taking a median.
