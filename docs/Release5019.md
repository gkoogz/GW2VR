# 0.9.50.19 · Keeping the gold pointer in place through turns

In **True VR Mode**, move the mouse to aim. Right-drag to steer. Releasing right should leave your hand at the same place on the curved interface, ready for the next click or turn. The gold ring can land on different scenery as the world moves underneath it. Ground placement still depends on the view and depth available to GW2.

## What changed

Windows can report a different pointer position after the game takes and releases its camera. The previous add-on discarded its saved hand when it received the right button in either of two input streams. Whichever arrived second could undo the work of the first. The next turn could then adopt the hidden Windows cursor at an edge.

[PointerHand](../src/PointerHand.h) now holds one position in the game's client area for a registered relative mouse. [DragAxis](../src/DragAxis.h) decides whether each physical packet belongs to aiming or steering before it updates that position. Releasing and re-gripping, requesting a game cursor position, scrolling, clicking a control and returning from a native camera drag all use the same hand. A brief missing depth sample can withhold a pick without erasing the hand.

The add-on uses one client pixel per relative count. Users of custom Windows mouse acceleration or speed may notice a sensitivity difference. The hand is scoped to the active game, client rectangle, world and tracking origin. An absolute device, a window or focus change, and a new registration can release it. The add-on does not move the Windows cursor or change global mouse settings.

## Checks

[HandMotionTests](../tests/HandMotionTests.cpp) runs the real message hook on a hidden window with simulated mouse and camera input. It deliberately pushes the desktop pointer to an edge while turning. Each group contains 128 sequences of four consecutive turns. The second group interrupts registration on alternate turns. The counts below show failures under these constructed conditions.

| Failed check | 0.9.50.18 | 0.9.50.19 |
| --- | ---: | ---: |
| Wrong start across both groups | 768 / 1,024 | 0 / 1,024 |
| Wrong position after release and a queued move | 880 / 1,024 | 0 / 1,024 |
| Wrong first movement after release | 440 / 512 | 0 / 512 |
| Wrong game aim on a simulated E press | 384 / 512 | 0 / 512 |
| Wrong steering count | 0 / 1,024 | 0 / 1,024 |

Another 64 sequences covered a subsequent left click, right tap, wheel event, direct cursor query, action key and native left turn. Half used simulated HUD controls. All passed. The hardware render check measured at most 0.458 pixels of center error in 120 per-eye HUD renders.

A separate replay used 741 relative mouse samples from an earlier game recording. Windows reported a 546-pixel change between two samples at the first release. The second grip diverged by up to 52 pixels on 0.9.50.18. On this build all samples matched the expected hand position. The optional `HandMotionTests --trace <file>` check accepts a local 2560 × 1440 mouse audit and reconstructs the right edges from the raw flags. It does not replay game timing or verify skill impacts. No recording ships with the add-on.

## Live check

Aim near the middle, turn left and right several times with a separate right drag each time, then move one small step and click. Try one instant skill on nearby open ground. The Nexus log's **Pointer steering** line counts observed edges and stereo pairs where the hand moved without corresponding physical travel. **Pointer gaps** separates an expired field, a missing hand, a failed projection and an unavailable queue. The normal build records totals without key values, mouse coordinates or screen captures.

The faster the turn, the more the ground depth estimate can differ from the actual surface. The hand tests above measure input continuity. They do not establish the location of an in-game effect.
