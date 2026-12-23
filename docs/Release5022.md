# 0.9.50.22 · Movement and ground targeting

This experimental headset build keeps the existing controls and settings. The main goal is a steady view when you turn your head, steer with the mouse and move with WASD at the same time.

## Quick playtest

1. In **True VR Mode → Fixed Mode**, face open ground with room behind the camera. Start with a stationary turn of the head. Then walk, strafe and make small head circles. Watch a nearby character and a distant landmark for sideways jumps.
2. Repeat while dragging right, then left. Release and re-grip several times. Check that steering stays responsive and the hand stays away from the screen edges unless you move it there.
3. Aim the ring at reachable ground with no selected target. Press your instant ground skill (E in the test setup) while still, then while strafing, then during a held turn. Compare the landing point to the ring **at keypress**. Repeat in **Orbit mode**. GW2 still enforces range, collision and targeting options.

## How the pieces fit

- **Position and heading.** `FootTrack` and `CameraTrack` sample independent motion segments on one clock. Repeated game reports used to interrupt continuous travel. The new path spreads measured travel across display updates and stops at the measured position. It accepts an earlier avatar sample only within the same world and mount context. `DeskTurn` separates the visible turn from the heading GW2 has acknowledged.
- **One view per pair.** After preparing scene resources, the renderer samples travel, hand and heading once for both eyes. The headset pose stays independent. Brief missing game updates can preserve the view without extending permission to aim from an expired pose.
- **Depth and camera.** A depth readback carries the same `DrawCamera` ticket as its world frame. Matrix evidence can arrive later. The renderer keeps the original avatar reference, polls without blocking the GPU and can use an older ready sample. At staging pressure or 60 ms it can use the original reported view. Samples expire after 90 ms. A fixed frame delay would be unreliable because game camera reports sometimes repeat and then jump.
- **The shot.** `PresentedPick` records the finite world contact the two eyes agreed on after a successful OpenXR submission. Hover, click and instant keys share one resolver. Controls take priority. An unchanged hand can reuse that point for up to 100 ms, projected into the latest game camera. A different hand, view, session, map, window size or off-screen projection invalidates reuse. The resolver can then use a fresh ray. No skill input waits for GPU work.

## Evidence and limits

| Check | Result |
| --- | --- |
| Same recorded Lion’s Arch strafe replayed with both versions | Mid-stride stops fell from 5 to 0. Peak displayed travel speed fell from 16.54 to 5.61 m/s. The cost was more delay relative to measured game positions, about 38 ms versus 14 ms on this recording. |
| Live GW2 with a simulated headset at 60% and simulated pans | Three moving runs of 4.39–4.57 m had zero mid-stride stops across 1,646 stereo pairs. Median pair time was about 22 ms. The 95th percentile was 45–46 ms. Runs without movement were excluded. |
| Fast turns with recorded frame intervals and simulated input | The 95th percentile change in angular speed dropped from 44.25 to 12.32°/s for right drag and 37.76 to 8.42°/s for left drag. |
| GPU HUD and pointer sweep | 120 eye renders, 48 panel picks and 12 skill picks passed. Peak centre error was 0.458 pixels on the test surfaces. |
| 8,448 synthetic shots on a sloped plane | Reprojecting the submitted ring reduced mean error from 37.1 cm to 1.05 cm. The largest remaining error was 5.16 cm. This measures the mathematical projection only. |

Live runs preceded the final depth-to-camera pairing change. The final pairing has automated readback tests. A real Steam Frame playtest and actual moving E casts remain open. An isolated simulated turn hit a 168 ms frame gap, and right steering can still settle a few degrees from the intended heading. This build makes no guarantee of headset refresh rate.

## Next work, in order

1. Compare actual moving casts with the submitted ring in Fixed and Orbit. Check the pointer depth matched, corrected and fallback counts alongside the submitted ring count. Include slopes, nearby walls, foliage and rapid UI transitions.
2. Reproduce the long frame gap. Check for lost turns and delayed corrections when input resumes. Preserve the rule against replaying stale mouse movement. Tune travel delay against the same recording and measure the slowest frames.
3. Recheck turns after map changes and focus changes, and measure both eyes under sustained load before increasing resolution.

The regular Nexus log reports `Pointer actions` and `3D pointer depth`. The submitted ring count measures reuse of a submitted contact. Matched and corrected describe depth frames, with corrected a subset of matched. None of these counters measure where a game skill actually landed.

For regression checks run `Locomotion`, `MovingPan`, `ActionAim` and `BridgeSoftware` with CTest. For local diagnostics only, the frame audit build supports motion source and view timing traces. Use `ReplayMotion <run-directory>` and `ReplayPress --casts <run-directory> <take> ...` on saved captures. Keep recordings local. The headset package uses `GW2VRLab.dll`.

On the development PC, close GW2 before rolling back. Move the active DLL out of the add-ons directory and copy `addons/GW2VRLab.5021.previous` to `addons/GW2VRLab.dll`. The previous file is a copy of 0.9.50.21.
