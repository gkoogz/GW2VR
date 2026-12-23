# 0.9.50.17 · Mouse clicks, gentler HUD and Fixed Mode distance

This preview changes True VR Mode. It uses the existing game and headset resolutions. The measurements below come from input replays, offscreen stereo renders and reconstructed camera poses. A live headset playtest is still needed.

## What changes on launch

On a 16:9 desktop the default HUD runs from **20° above** the seated horizon to **51.5° below** it, measured along the center. The middle of the skill icons is about **48° down**. The gold pointer travels on a smaller copy of that surface. The beam remains visible closer to the ring.

The previous default combination of 100% size, 58.5° down and 100% curvature receives the new layout. Custom combinations stay intact. To try the preset manually, use **Ctrl+Alt+V → Settings → True VR interface → Reset HUD position**. Set **HUD curvature** to 0% for a plane or 100% to face the seat along the full surface.

In Fixed Mode, scroll away from your character to use the extra space behind them. The zoom still controls height as before. At a given zoom the additional distance is horizontal. Orbit mode continues to follow the game camera.

## Where the cursor could jump

The add-on uses a temporary game-camera drag to request scenery near the headset direction. A tap can interrupt the drag while the game still wants to restore a previous cursor position. The earlier filter recognized the exact entry point of the last camera drag for 48–90 ms. A second camera turn or a late restore to another location could get through. The short tap lock then expired and the next physical movement began at the wrong spot.

[PointerHand](../src/PointerHand.h) keeps the unprojected hand separate from a projected world hover. [The input hook](../src/DragAxis.h) uses the same hand for the queued click, the gold ring and the near wedge. It recognizes a physical press before or after the window message. The hand can survive an expired depth sample without allowing the renderer to use the expired projection to pick a target.

* For a registered tap the add-on can ignore a game request to move the cursor to another point inside the active game window. It never calls Windows to move the cursor back.
* The first real motion normally returns immediately to Windows pointer speed. If the operating system is already at a distant point inconsistent with the packet, the game can count relative movement from the held spot until the positions meet again or the hand resets. Mouse speed in that recovery path can differ from desktop acceleration.
* A confirmed short right tap can keep the menu position. A deliberate turn, a mouse chord, absolute-device input, leaving the window, a focus change or a new tracking origin releases the guard. The add-on still relies on GW2 for the actual hit test.

[MouseHandoffTests](../tests/MouseHandoffTests.cpp) injected 96 late resets with two restore requests per tap into a hidden Windows test window. Version 0.9.50.16 failed all 192 position checks and all 96 first movements. This build passed all of them. Another 32 sequences exercised reordered input, button chatter, expired depth, repeat clicks, focus, recentering and drag takeover. Both right-tap packet orders passed. These specific failures are reproducible in the fixture. Their frequency in a live session is unknown.

The headset log counts rejected restores and position corrections. [PointerPress](../src/PointerPress.h) checks the submitted hand for one second after a paired press. It distinguishes a shift without device movement from a large first movement. The latter can also be a deliberate flick. The log contains totals, without cursor coordinates or button traces.

## Surface measurements

[HudPlacement](../src/HudPlacement.h) and [the HUD shader](../src/HudDraw.hlsl) map each row along a latitude on a sphere. At 40% curvature the sphere center is behind the viewer. This gives a gentle bend on both axes, preserves local icon proportions and keeps the physical height of the columns constant. Perspective still makes distant edges look a little smaller. The default skill row tilts about 29° from vertical.

| 16:9 preset | 0.9.50.16 | 0.9.50.17 |
| --- | ---: | ---: |
| Center height in view | 88.5° | 71.5° |
| Apparent height of outer column | 38.8° | 54.2° |
| Outer column relative to center | 44% | 76% |
| Skill center below level | 53.6° | 48.0° |
| HUD grid in both eyes at level gaze | 65% | 78% |
| HUD grid in either eye at level gaze | 86% | 96% |

The [reach test](../tests/HudTests.cpp) used 20,301 points in the measured Steam Frame projection rectangles. The central skills stayed visible to both eyes at level gaze. Each point was visible in both eyes in at least one tested pose within 30° of level and forward. Actual lens visibility and comfort vary.

[GoldRay](../src/GoldRay.hlsli) now tapers from 26% to 91% along its strip, previously 6% to 66%. [The pointer test](../tests/LitStereoTests.cpp) checks continuous ink through three quarters of the path and a clear gap before the ring. [The stereo sweep](../tests/HudSweep.inl) compares the gold ring against a separately drawn marker on controls and across the skill boundary. It exercises 120 eye renders at four curvature settings.

Both the software and hardware runs measured a maximum HUD marker error of **0.458 pixel** in the 640 × 640 test eyes. In the separate world-pointer test the ring stayed fixed when the scene depth switched. These tests cover the draw path. Only GW2 can confirm an actual inventory click or a ground-targeted skill.

## Extra room without moving the seat during head turns

[SeatFit](../tests/WalkAnchor.h) starts with the previous height and distance. With calibrated headset frusta and a wide game view, it can extend the horizontal distance by up to 1.1 m. The extension depends on lateral room and the vertical span of both eyes at a 5 m sample. It is independent of head orientation. The normal obstacle check can still move the observer in front of a wall.

A reconstructed long zoom produced **8.574 m back** instead of **7.802 m**, with height unchanged at **7.826 m**. This moves the avatar's feet from 45.09° to 42.39° down. [The camera test](../tests/WalkAnchorTests.cpp) exercises 4,600 zoom samples and 16,020 orbit directions. At steep pitch the camera can still expose nearby detail outside the game view. The largest distance along the capture axis before that ray entered the game frustum was 0.975 m for the reconstructed seat.

A larger pullback was rejected. [The strafe rehearsal](../tests/StrafeTests.cpp) checks the less-covered eye against the game frustum while turning the head and strafing, with and without panning and with repeated right-button holds. Across these runs the lowest fifth-percentile near coverage at the standard test zoom went from 96.8% to 84.5% with a 2 m extension. We swept the distance in 0.1 m steps before setting the limit. The existing 90% threshold stayed in place.

| Final framing | Near at 5 m | Central 40° at 20 m | Distant at 100 m |
| --- | ---: | ---: | ---: |
| Standard test zoom | 90.50% | 100% | 40.55% |
| Reconstructed zoom | 90.73% | 100% | 40.46% |

These are the lowest fifth-percentile measurements over three runs per zoom. The camera can see less nearby geometry than at the old, closer position. The estimates measure frustum overlap, before cached scenery, occlusion or rendering. They cannot establish the absence of visible pop-in.

## What to check in game

1. In Fixed Mode, look level, scroll to a long distance, and check the space between the avatar and the skills. Watch the side columns while glancing across an inventory window.
2. Click ordinary controls near each side, including double-clicks and context menus. Check both ends of the beam through the press, release and first small movement.
3. Hold right, strafe and turn the headset, then release and click again. Check whether the hand comes back to the intended control.
4. Watch names during a busy scene. Two software stress runs had a one-pair label gap, one during the busy HUD test and one during the pending HUD test. Both runs also recorded long stalls. Three isolated repeats of the busy test showed every sampled label in both eyes. The cause of the intermittent miss remains unconfirmed.
