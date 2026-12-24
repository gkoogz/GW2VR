# 0.9.50.25 · The view follows your hand

This build has passed software tests only. It has not been played in a headset yet.

## Turning, walking and looking

A right-drag used to move the view only as fast as GW2 turned your character with its keyboard keys. On a recorded 1.3 second drag this dropped about 45% of the mouse movement, and the rest arrived in steps.

* **The mouse now owns the view.** Every count turns the view at once, one to one, at any speed. Left and right drags feel the same.
* **Your character follows the view.** The add-on holds the turn key until his body faces where you look, then releases it. It measures how quickly the game answers, so it adjusts to frame rate and mounts.
* **Pressing right after a left orbit** turns your character to the view. The view no longer swings to him.
* **Letting go early** lets him finish the turn already asked for, for at most 1.6 seconds. Any other button, menu or arrow key ends it.
* A blocked character never holds the view back. A skill that turns him by itself is left alone.
* The headset never turns the character, as before.

During a fast flick your character needs a moment to catch up. GW2 turns him at roughly 80 to 140 degrees per second.

| Replayed input | 0.9.50.24 | 0.9.50.25 |
| --- | ---: | ---: |
| Recorded 1.3 s drag, turn reached (192° requested) | 106–115° | 192–197° |
| Fast right-drag at 30 fps, p95 distance from the hand | 15.1° | 4.6° |
| Steady right-drag at 30 fps, p95 change of speed | 13.5°/s | 6.2°/s |

## Pointer

The headset pointer is read again for every headset image instead of once per game frame. Fast strokes now travel up to 2.4 times further, slow aim stays exact. **Settings → Pointer speed** runs from 50% to 300%, 125% by default. Clicks still use the game's own input queue.

## Interface transparency

Opacity was decided once per block of 4 × 4 pixels. Soft art such as the class flames behind the skill bar came out in bricks. Each pixel now combines overlapping neighbourhoods. In a synthetic test with known flames, tinted panels and icons, visibly wrong pixels fell from 7.9% to 0.05%. This applies to the whole HUD and to windows.

## Nameplates

* **Shake** · The camera GW2 reports can be a tick away from the one that placed the names. Names that stand still now vote on the camera that really drew them. In a simulated head sweep with 15% late reports, movement per frame fell from 1.09° to 0.006°. The log also reports whether the game's text trails its picture.
* **Icons** · Small art beside or above a name, such as a completion star, joins that nameplate at its depth. This works for any texture format and does not depend on which pass drew it. Large controls stay on the interface.
* **Stacking** · Two characters at nearly the same distance keep their order.

## Frame rate

The menu shows how many images per second reach the headset. Below 36 it offers **Make it smooth**, which sets eye resolution to 70% and turns on **Adapt world resolution to GPU load**.

## Checks

`Strafe`, `DisplayPan`, `MouseResponse`, `MovingPan`, `LeftDrag`, `DragRecovery` and `HeadHold` cover steering. `HandMotion` covers the pointer. `Hud` covers soft art, head sweeps and emblems.
