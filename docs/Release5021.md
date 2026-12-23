# 0.9.50.21 · Keep the cursor through camera handoffs

**True VR Mode** keeps the mouse position when the camera releases and reacquires free look. This build includes the [repeated right drag fix](Release5019.md) and the [ground distance correction for fast turns](Release5020.md). No new settings are required.

## What the headset session showed

An earlier version could let the hidden mouse reach the edge of the Windows client during a turn and start the next grip there. Version 0.9.50.20 kept the hand steady through 4,421 observed steering comparisons in a live Fixed Mode session. The last log sample counted 82 observed steering transitions and a maximum shift of 0.00 client pixels when there was no physical aiming input.

Outside those comparisons, 13 changes exceeded three pixels. Some keyboard events also arrived without a usable aim mapping. Of these, 51 had an absent or expired field and seven failed projection. The add-on recorded no hover mismatch among 192 delivered keyboard edges it could check. These are aggregate counts across eligible keys, including press and release. They cannot identify a particular skill or tell where it landed.

All 13 unexpected changes and all 58 gaps occurred in ten-second reporting intervals that also contained a restart of headset sampling. Restarts occurred in 39 of 58 intervals. That correlation guided two controlled reproductions.

## Why the hand could still jump

1. GW2 can briefly keep the cursor hidden while it returns camera control. The [head controller](../tests/LabHeadInput.h) could stop publishing headset poses and wait 300 ms before attempting another camera start. It now yields camera control and keeps the pose feed live through a temporary failure. It checks the window, world, mouse and tracking again before issuing movement. Further capture failures still back off. Focus loss, text entry, a map transition and actual tracking loss still interrupt steering.
2. A new tracking reference could discard the registered mouse position just after a good frame. The first frame after recovery used the saved hand. The next could take the hidden cursor's location at the edge. [PointerHand](../src/PointerHand.h) keeps relative mouse coordinates in the same client, world and camera mode through a pose reset. The world projection still has to match current tracking. [Direct game cursor queries](../src/DragAxis.h) also check the current headset reference while a key is being delivered.

The add-on never holds a skill key waiting for tracking to return. If the target cannot be registered it leaves the key to the game. A real change of window, focus, client rectangle, world, mode or pointing device can end relative tracking.

## Reproductions and checks

| Controlled failure | 0.9.50.20 | 0.9.50.21 |
| --- | ---: | ---: |
| Lost tracking reference during camera handoff | 120 / 120 observations | 0 / 120 |
| Camera still unavailable after six recovery frames | 21 / 32 sequences | 0 / 32 |
| Wrong mouse position on second frame after tracking returned | 64 / 128 | 0 / 128 |
| Wrong E target pixel after return | 64 / 128 | 0 / 128 |
| Wrong first small movement after return | 64 / 128 | 0 / 128 |

[HeadHoldTests](../tests/HeadHoldTests.cpp) simulates a hidden cursor, rejected camera start, refused camera movement and queued release. It varies the interruption from one to five frames, with and without right held. All 32 cases stopped cleanly at loss of focus. [HandMotionTests](../tests/HandMotionTests.cpp) changes the headset reference just before or after right release, with the system cursor parked at either edge. It checks that a stale world projection is unusable, including when the reset occurs before the next game frame.

The wider input checks cover 1,024 repeated right drags, 256 simulated E presses, a 741-sample mouse trace and 120 per-eye HUD renders. The GPU sweep measured a maximum 0.458 pixel difference at the target center. An additional camera replay used 78 saved camera paths, virtual hand positions and modeled ranges. With the HUD curve active and the requested direction steady within 0.01°, all 3,139,936 comparisons inside the source image stayed within 0.01°. When one or both samples reached the edge of the game's image, 665 of 143,729 comparisons exceeded 2°. Rapid head turns can also bring an otherwise unseen ray back toward the edge of the headset view.

## Live check

Put the ring on an open piece of ground within skill range, turn with several separate right drags, then release and make one tiny adjustment. Try the ground skill with and without right held. Watch both the first and second frame after the turn. The **Pointer steering** line now reports the largest unexpected free movement as well as the number of changes over three pixels. **Pointer gaps** separates empty input from expired input. Counters contain no key values, positions or screenshots.

These checks cover the input path, simulated geometry and rendering. A real headset cast is still needed to judge skill placement. A stationary hand can aim at different surfaces as the world turns, especially near water, foliage and the limits of the game camera.
