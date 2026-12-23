# True VR Mode 0.9.50.7

The headset can show a new view of the mountains while a character appears to take only a few steps per second. This build measures and schedules three things separately. The headset turns, the character moves, and the game supplies new scenery.

## What to try

Open **Ctrl+Alt+V → Settings → Eye resolution**. Start at **60%**, apply the size and leave **Adapt world resolution to GPU load** checked. Existing choices still load. The checkbox adjusts the 3D world. The HUD, player names and gold pointer keep the chosen eye resolution. See [Steam Frame sizing](SteamFrame.md#choose-the-eye-image-size) for the tradeoff.

In a safe spot near a visible name, walk, strafe, hold the right mouse button and turn your head. Watch for pauses in the character's stride, missing clothing and flashing labels. Move the mouse across the edge of the inventory. The ring should meet the panel where you see its edge. Open an ordinary confirmation and **cancel**. The HUD should stay visible.

## How the player gets more updates

* [Pose capture](../tests/AnimationCapture.h) filters impossible draw ranges before querying the graphics pipeline. A GPU marker after decals can release a complete character earlier. Any later part of the character still requires the final marker.
* [Readback pages](../tests/ConstantReadback.h) turn hundreds of small constant buffer reads into a few nonblocking maps. A busy page can resume on another poll. The transfer uses whole original buffers and preserves draw order. See [Direct3D copy constraints](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-copysubresourceregion).
* [Animation admission](Animation.md#how-a-pose-reaches-the-eyes) protects a complete sample from an unrelated bystander. Verified player groups can update on an older terrain mesh. One late display check has a separate, bounded allowance. Both eyes use the same pose.
* [Scene import](../src/ImportWindow.h) can start a measured, inexpensive upload before a regularly blocking display submission. It backs off when uploads get expensive. The [shared frame reader](../src/Bridge.cpp) can keep an active view turning while the game thread publishes the next frame.

## GPU cost

[WorldBudget](../src/WorldBudget.h) reads asynchronous stereo GPU timings. Repeated overload reduces both world dimensions together. The controller requires sustained spare capacity before increasing detail. It ignores measurements from a previous size. The output eye size and field of view stay fixed. A smaller working image can soften fine detail. If the smaller surface cannot be allocated, drawing goes directly to the eye image.

Runtimes supporting [OpenXR visibility masks](https://github.com/KhronosGroup/OpenXR-Docs/blob/main/specification/sources/chapters/extensions/khr/khr_visibility_mask.adoc) can supply a mesh for each eye. [LensBands](../src/LensBands.h) expands the visible region conservatively. The renderer skips some lighting and effect pixels outside it. A missing or unusable mesh restores the full rectangle. [HUD coverage](../src/HudTiles.h) separately skips empty interface regions while retaining the original curved triangles and texture filtering.

## Names, windows and the pointer

The [handoff](../src/HudHandoff.h) tries the newest complete layout first. If its texture is busy, the older complete packet can still be used once. A full queue can replace its older entry when its newer entry approaches expiry. At most one extra shared surface set is allocated, on demand, with a 64 MiB limit on its UI texture. The private headset views are reused. The reader drops old packets across map changes.

The [interface guide](Interface.md) covers the shared label lifetime and confirmation dimmer. The original gold wedge now sits below the eye midpoint and points into the scene. The beam fades before the aiming ring. The world ray uses the curved HUD geometry, eye midpoint and head lean through the transition to a panel. GW2 still chooses the clicked target. Transparent layers, game hitboxes, missing depth and the limits of the game camera can affect the result. The desktop aspect ratio stays unchanged.

## Evidence and limits

These controlled Windows software-renderer results cannot predict an individual headset's frame rate.

### Moving character

Twelve WARP runs alternated six runs of the 0.9.50.6 renderer with six of the candidate. Both used the same synthetic moving torso, separately streamed clothing, simulated head motion and 60% scale on a small fake OpenXR display. The comparison excludes the first reporting window of each run. This exercise isolates motion with the interface absent.

| Warm measurement | 0.9.50.6 | 0.9.50.7 candidate |
| --- | ---: | ---: |
| Time sampled | 30.27 s | 30.39 s |
| Stereo pairs | 493 | 512 |
| Distinct displayed player samples | 222 | 441 |
| Player sample changes per second | 7.33 | 14.51 |
| Stereo pairs per second | 16.29 | 16.85 |
| Full scenes per second | 6.21 | 5.96 |

The player changed pose on 86% of the candidate pairs. The full-scene rate was slightly lower. No measured pair split the pieces, reversed the sample or disagreed between eyes. Five of six warmed candidate runs had no holds reaching 200 ms. One had two, with a longest hold of 242 ms. The baseline lacks continuous hold counters.

A separate test compared both eyes against fresh full-scene renders pixel for pixel. Five verified player updates advanced on 220–320 ms old terrain. The first eligible 125 ms and 160 ms deliveries also matched. Invalid camera, movement, missing-part and expiry cases kept the prior character. These controls check one skinned and one streamed piece together. Real characters can have more complex or unidentified parts.

### Strafing and camera disagreement

The animation renderer can reject a pose when the view reported at the end of the frame disagrees with the transforms that drew the character. The new path also checks a copy of the camera from the opaque pass. It requires agreement with independently measured world transforms before using that camera.

The [strafe checks](../tests/WorldTransitionTests.cpp) move the avatar sideways under a turning simulated headset. The final camera report rises 8 cm on two of every three animation posts between scene captures. In the control, the earlier report has the same error. In the second case, the earlier report matches the body draw.

| Six warmed WARP runs per condition on 0.9.50.7 | Both reports displaced | Matching earlier report |
| --- | ---: | ---: |
| Time sampled | 30.34 s | 30.30 s |
| Pose changes per second | 8.67 | 15.08 |
| Stereo pairs per second | 16.02 | 16.83 |
| Rejected animation packets | 221 | 0 |
| Earlier camera matches used | 0 | 192 |
| Holds reaching 100 ms | 176 | 178 |
| Holds reaching 200 ms | 13 | 1 |
| Longest unchanged pose | 303 ms | 241 ms |

The earlier report reduced long freezes in this specific test. Short interruptions remained common. Both cases used the same renderer and test input pattern. Their timing and packet counts varied. In GW2, either report may be wrong and some poses still have to be withheld. Compare the movement group in a new headset recording before drawing conclusions about playability.

### Interface

* A test paused the simulated headset for 260 ms every 19 measured pairs while the synthetic game kept sending frames. With two slots and no refresh, labels were missing on the first pair after all five pauses. With refresh, both eyes showed the label on all 15 such pairs in three repeats. Across those runs the label was present on 301 of 302 sampled pairs. On one startup frame the game had supplied no new UI for 328 ms and the label expired. An actual game stall can still cause a flash.
* The test uses color markers for a name and a dimmed confirmation. Separate shader tests exercise HUD extraction, modal buttons and a plain fade. GW2 inventory and WvW dialogs still need a live comparison.
* One shader test reduced measured panel pixel work by about 63% for an ordinary synthetic interface and 51% for a modal. Those percentages apply only to the panels. The full and sparse outputs matched in the curvature checks.
* The pointer test swept curved and flat layouts, scale, head motion and leaning. It checks projection consistency before rasterization. It cannot establish the correct target for every in-game click.

### How to repeat

Use a Windows Release build with tests enabled. The following checks run without a game login or a connected headset.

```powershell
ctest --test-dir build -C Release --output-on-failure -R '^(PlayerPipelineSoftware|PlayerHudSoftware|PlayerStrafeSoftware|PlayerStrafeControlSoftware|Material|BridgeSoftware|HudSoftware|EyeResolution|LitStereo)$'
python -B tools/MeasurePlayer.py "path/to/Nexus.log" --windows
```

The log reader reports rates for each target size, measured GPU time, longest unchanged pose and holds reaching 100 and 200 ms. Player rates in each performance group use windows with a recognized group on at least 90% of measured pairs. The slow tenth is the tenth percentile of those window rates. The target size is sampled when the window is reported. It can change during a window. Older logs lack some fields. A blank measurement does not establish zero stalls.

Look at `by_motion.movement` first when diagnosing a stuttering character. A window qualifies if the add-on recorded an avatar step in a scene or pose. A window with an explicit travel report and no step goes into `no_movement_recorded`. This can include an unfocused game. The reader leaves windows without a travel report out of both groups. It skips an adjacent exact repeat of a completed window after the first serial. The `withheld` field counts conflicting animation packets. Several packets may arrive during one stereo pair.

Real headset motion, GPU time and driver stability on this build still need a live comparison. This version leaves hardware power and thermal settings alone.
