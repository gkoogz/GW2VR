# What GW2 draws behind the player

This report covers 0.9.4. The [0.9.5 follow-up](Tracking.md) tests steering in Lion’s Arch.

## The camera direction matters more than the shadow distance

When GW2 looked back in the [earlier four-direction capture](Visibility.md), it sent the renderer the cliff and the buildings. The two new walks kept the game camera facing forward and turned the simulated headset. The gate returned through shadow geometry. The cliff and most of the selected right building surfaces did not.

The best lead is to align the game’s free camera with the anticipated headset direction before the game selects geometry. Keep the VR viewpoint behind the avatar and rotate both eyes from the current tracked pose. A third-person game camera orbits the avatar when it turns. In the stationary test it travelled about 29.7 m, so copying its position directly would move the viewer across the plaza. The renderer must translate from the actual game camera to the VR observer each frame. Keep a short history for static edges and re-evaluate moving actors from fresh draws.

The [Good Render camera](https://github.com/HasKha/gw2-good-render#the-camera) describes a frame already drawn. Its camera is read-only. The bundled Nexus API has Free Camera and Reverse Camera binds but no direct yaw and pitch setter. [GW2’s Free Camera control](https://wiki.guildwars2.com/wiki/Options#Control_Options) is the first candidate for a controlled input test. It must preserve the character’s movement direction, avoid turning twice, and release control on tracking loss, focus changes, menus and chat.

## Matched live test

Steam GW2, Lion’s Arch, Nexus with Good Render, simulated OpenXR headset, 64 mm eye separation, 1120 × 1000 per eye. Both completed walks used the same simulator DLL and the same graphics settings apart from the shadow distance field. Both used Ultra, the larger geometry capture, an observer 2.8 m behind the character and 1.9 m above the character base, and a 3.30 s yaw sweep. The path measured 37.73 m each time. Maximum game camera yaw change was below 0.001°. The configuration files on exit retained the test values. The live measurements do not show that the engine honored them as distances.

An earlier attempt produced no stereo files. The scene was 2560 × 1400 while the swap chain was 2560 × 1440. The capture checked for a full-resolution draw at the wrong height. The new code uses the last reported world size when arming capture and falls back to the swap chain. Both successful runs used the corrected build. The original size mismatch was not deliberately reproduced.

### Same reference surfaces at the end of each walk

We fitted the left-eye gate from an older tagged rear view and checked the fit on the right eye. A match requires native depth within 2% or 0.8 m, whichever is greater, in a 3 × 3 pixel neighborhood. The 1.2% caster depth bias is removed. Both columns use exactly the same reference samples that survived projection in both runs. These percentages describe selected visible surfaces. They cannot measure the fraction of a building or of Tyria rendered correctly.

| Selected region | Common samples | 5012.5 match | 10000 match |
| --- | ---: | ---: | ---: |
| Gate control | 56,257 | 100.00% | 100.00% |
| Left buildings | 16,336 | 84.96% | 84.98% |
| Right buildings | 9,623 | 0.17% | 0.16% |
| Cliff | 27,377 | 0.00% | 0.00% |

At 10000, 53.58% of the shared right-building samples had a farther surface or empty depth. Most of the remainder had a nearer surface that could be an occluder. Every shared cliff sample lacked the expected depth. Mid-walk, the rear view at 10000 had native depth on 57.9% of eye pixels from the primary scene and 93.6% with additional geometry. High coverage can still include incorrect surfaces.

### Where the geometry goes missing

1. **Cliff.** Three light transforms passed independent calibration. Projecting the stopped reference back into the initial shadow views placed every sampled cliff point above the top edge of all three. The nearest point was about 7.9 m outside, the median about 16.3 m. This held at both settings. Two separate registrations agreed to within 0.20 m. A shadow draw may extend beyond a light’s edge, so this test alone cannot prove a specific culling decision.
2. **Right buildings.** About 57% of the selected reference points fell inside at least one fitted view. For the 10000 run, all 11,733 missing points in the full right-building mask lay outside every measured placement with the same index count. Some were inside the bounds of unrelated candidates. Calibrated candidate placements were measured before duplicate rejection and the triangle cap. None of the five targeted cliff or right-building count groups hit the output limit on the initial capture. Matching counts are a search aid only. Different levels of detail, materials, instance selection, occlusion or unmeasured passes could still account for gaps.
3. **Late depth pass.** The corrected sampler picked up a separate 2048 × 2048 pass with 183 draws following the linear depth marker. None of its 19 camera matches satisfied the orthographic shader test on the first capture. Its placements remain unverified and excluded. This is a concrete remaining blind spot. It is unsafe to assume this pass represents an additional directional shadow cascade.
4. **Direction test.** In the earlier merged capture at pose 79, all 82,277 tagged cliff samples came from the 182.565° game view. Of 57,552 tagged right-building samples, 47,442 came from that view and 10,110 from 276.941°. These counts refer to winning depth samples in a combined image. They do not prove the other views could never submit those objects. They show that the real game view is a usable source for the missing surfaces.

### Timing and steering

Configured distance 10000 yielded 448 stereo pairs over the first measured five-second window, about 89.6 pairs/s. Only 63 unique primary scenes were presented, about 12.6/s. Median scene age was 110 ms. There were 37 intervals above 16.67 ms. One additional shadow scene took 4.42 s to solve. Moving the headset can be much quicker than receiving fresh geometry.

The simulated horizontal lens was 84° across. The game reported 102.46°, leaving 9.24° on each side for a perfectly aligned direction at distance. At 109.09°/s this allows about 85 ms of horizontal lag. The vertical game view was narrower by about 3.77° per edge. Close objects, changing pitch and the camera orbit can reduce coverage further.

The source includes an offline CameraAim prototype and numerical tests. It estimates the next desired heading and pitch, compares against the observed game heading, caps look-ahead at 80 ms and drops prediction on reversal. The eye orientations stay independent. Under ideal constant-speed steering, the measured scene ages would exceed the horizontal margin at 16 of 24 sampled headings without prediction and 1 of 24 with the capped lead. The model excludes the initial pre-walk pose, assumes no additional input delay and cannot predict occlusion. The stage is not connected to game input. Neither live walk used automatic camera steering.

### Limits and checks

The replay uses a neutral material for recovered shadow geometry. The road still shows artifacts. The 360° GIF samples 13 poses alternating left and right every 400 ms. Its playback speed is for inspection. The paired controls compare the same held scene with and without supplemental geometry. The two Ultra columns come from separate walks with small differences in head angle and scene timing.

The Windows build passed 52 automated tests. The offline analysis passed eight numerical checks. The simulator was tested in game. The physical headset, Lab controls, camera input response, comfort and uninterrupted visibility remain unverified. The add-on does not modify GW2’s executable or disable its visibility checks.
