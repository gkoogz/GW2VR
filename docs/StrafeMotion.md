# GW2 VR 0.9.46 · Steering in motion

[The 0.9.47 follow-up](CaptureTiming.md) repeats the sustained hold with the new scene delivery timing. The run details below describe 0.9.46.

Hold right over the world and use A or D to strafe. Move the mouse horizontally to turn the character. Turn your head to look independently. This requires Geometry, **Strafe with independent head look**, and the [matching arrow and strafe bindings](Desk.md#how-the-controls-work). The add-on leaves the bindings alone. Keyboard turn speed and the game's turn steps limit the response to very fast swipes and small corrections.

## Gendarran Fields · 19 December 2026

The Windows Steam client ran on foot in the live map with Nexus, Good Render and a temporary instrumented build. The game rendered at a 30 fps limit with a simulated OpenXR headset at 30 Hz and two 560 × 500 eye targets. The game camera, geometry, player coordinates, heading changes and eye renders came from the running game. No combat was involved.

An operator triggered each short strafe through the diagnostic build. It requested the actual GW2 movement bindings via Nexus and supplied an artificial right-button hold and horizontal mouse counts at the grip controller. GW2 received the ordinary character-turn commands. The simulated head moved independently. The release DLL contains neither this movement adapter nor a test hotkey. It starts VR manually. This run bypassed physical Windows button capture, so a missed hardware press is still possible. Steam Frame streaming, controller feel and PvP need a physical session.

| Input | What happened in the game |
| --- | --- |
| Strafe without steering | 1.64 m left, back to within 1 mm of the start, no measured body turn |
| Two separate holds | Both engaged. The game reported 13.6° of body movement inside each hold and a peak seat-to-body difference of 0.68° |
| One continuous hold | A and a 103-count left stroke, then D and the opposite stroke without releasing. 4.016 s, 120 game samples, 2.45 m maximum lateral displacement and 0.13 m final distance from start |
| Body steering during the continuous hold | 22.11° maximum turn, within 0.01° of starting heading at the end. The seat differed from the character by at most 0.70° and ended at 0.00° to two decimal places |
| Head movement during the continuous hold | −54.17° to +47.99° relative to the VR seat. The source camera reached 56.6° relative to the seat |

The character stayed turned between the two mouse strokes while the head continued to move. The headset pose affected the view without taking over the character's facing. Game and eye samples run on separate clocks. The hold included 118 stereo observations of 60 distinct scenes. Each saved left/right pair shared a scene ID and orientation, with different eye positions. The two GIFs show the overlapping central columns of the recorded eye textures at equal scale. The full uncropped pair files are in the evidence archive.

### Visibility and timing

The continuous-hold recording spans 13.216 s. It contains 388 stereo observations from 194 distinct scene IDs, about 14.7 new scenes per second. 189 of the distinct scenes entered the early import path. The game logged 196 captures with no capture errors or reported failures. A newer pose can reuse an older scene.

| Sample set | Median view-to-scene angle | 95th percentile | Peak | Median capture age |
| --- | ---: | ---: | ---: | ---: |
| 118 views during the right hold | 3.08° | 10.33° | 13.75° | 78 ms |
| 316 views in motion, 1.35 to 12.10 s | 3.16° | 10.21° | 17.64° | 79 ms |

The angle includes pitch and yaw. Each view uses the worse eye. The central 40° square at 20 m fit inside the source frustum in every recorded sample. Over the full moving view, median frustum overlap was only 24.3% at 5 m and 66.0% at 100 m. Frustum overlap describes possible coverage. It cannot tell us which objects GW2 submitted, which were occluded, or how much scenery the replay recovered. Peripheral gaps and nearby culling remain possible.

For 63 sampled steady captures, the median time from sealing the scene to the first successful GPU readiness check was 28.98 ms. The median game-thread read took 0.89 ms. Copying and preparation on the worker took another 5.01 ms. This includes scheduling time. It does not isolate GPU execution time or measure headset latency.

## Reproducible controller comparison

Run the [offline suite](Engineering.md) or start `StrafeTests.exe --display` in a scratch folder. Compare with the same test harness and 0.9.45 controller sources. Each trial replays the same mouse counts and alternating strafe keys twice. Only head movement changes. A trial differs if any sampled body heading differs, even if the final headings match. The suite includes 20 profiles, 12 phases, four head paths and three key delays. The moving runs contain 4,320 requested holds and 2,182,608 display samples.

| Measure | 0.9.45 | 0.9.46 |
| --- | ---: | ---: |
| Body path differed across paired trials | 644 of 2,880 | 0 of 2,880 |
| Moving trials with extra camera captures | 449 | 0 |
| 60 Hz game, 80 Hz display, regular timing, p95 angle | 11.88° | 9.77° |
| Recorded timing, p95 angle | 13.83° | 11.48° |
| Uneven updates with stalls, p95 angle | 18.58° | 13.20° |
| 30 Hz game, 80 Hz display, slow response, p95 angle | 33.81° | 24.21° |

These counts describe a fixed set of stress cases. Field failure rates are unknown. All 20 p95 angles improved. The worst isolated angle in the 72 Hz low-sensitivity test rose from 24.36° to 25.29°. The slow profile peaked at 55.62°. The 30 Hz field model still spent 2.29% of its samples below 95% central coverage. Real steering has discrete steps. Among 1,800 small back-and-forth turns in the coarse model, 1,562 returned to within 0.01° and the largest residual was 4.8°. All 1,200 rapid reversal tests produced an opposite turn.

### What changed

* While strafing, the camera can prepare for a right hold at 64 ms. Short taps retain the 120 ms decision window. Reversing the mouse clears stale excess movement and retains pending measured turns in each direction.
* The controller measures camera response against both game time and fresh headset timestamps. Reusing a pose can account for an outstanding movement once. Only a new pose can request another movement. A fitted slowdown can outlast the last four commands. A final adjustment after the field test accepts this residual only while the direction and magnitude match the confirmed model. The release includes tests for silence, opposing input and an excessive jump.
* While the runtime waits for a frame, the XR render thread can import one ready scene. Only a complete pair can change which geometry is displayed. In three software-rendered runs, packets delivered immediately after a frame appeared on the next pair 18 times out of 18 with early import and zero out of 18 with ordinary import. All 18 mid-wait deliveries also reached the following pair.

The deterministic checks include a simulated game, an in-memory input boundary, and separate software-rendered D3D11 tests. They do not establish the frame rate, tracking latency or mouse reliability of a physical headset. The live session used the instrumented controller immediately before the final slowdown adjustment.
