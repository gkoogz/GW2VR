# 0.9.50.26 · Characters move with the headset

This build has passed software tests only. It has not been played in a headset yet.

## Your character

The view glided along at the headset's rate while your character stood where the last pose from the game had left him. While running he sawed back and forth by up to half a metre and seemed to update far more slowly than the world.

* **Smooth motion.** Every character, mount and creature with a usable pose now moves between its two newest poses at the headset's rate. Both ends are real samples from the game. This shows them slightly later, by about one pose, and never guesses ahead.
* **He stays with the view.** Your character, his clothes, his weapons and his mount are carried to the exact place the view is drawn from.
* Clothing that the game streams separately shares one time with the body. A teleport is never drawn as a slide.
* **Settings → Smooth character motion** turns both off.

| Simulated run, poses 33 to 100 ms apart, 43 images/s | Before | Now |
| --- | ---: | ---: |
| Largest distance of the body from the seat | 0.48 m | 0.003 m |
| Same for a mount | 0.48 m | 0.003 m |
| Uneven speed of another walking character, mean | 2.74 m/s | 0.64 m/s |

## Red parts

Polished armour and many mounts use an environment cube in their solid pass. The add-on replaced those materials with a simple one that shows the first texture as stored. On dyed parts that texture can be a channel mask, mostly red. These parts now keep their original shader, including compressed environment cubes. If an input is missing, a strongly saturated mask fades to grey. The cause fits the code. It has not been confirmed on a recording of the affected mount.

## Interface

* **Right-click on items, skills and names** reaches the game from an unsteady hand. A click used to need under 120 ms and at most three mouse counts of movement. Over the interface it is now 600 ms and 48 counts. In the world it is 220 ms and 8 counts.
* **Speech bubbles and interaction prompts** move in one piece with background, key and text. A bubble follows the name of the character who speaks. A prompt keeps a steady distance.
* **New items above the compass**, party frames and other lists at the edges of the screen stay on the flat interface with their text.

## Speed

* The headset's drawing asks the graphics card to go ahead of the game's. The driver may ignore this.
* The headset thread runs at a higher priority.
* The log lists GPU time per stage, how characters moved and how many materials were simplified.

GW2's own **Frame Limiter** sets how often characters, names and menus can change. At 30 every one of them has at most 30 new samples per second.

## Your keyboard (experimental)

**Settings → True VR interface → Show my keyboard** opens a window below the skill bar to the headset's own cameras. Keys and hands appear where they really are, for both eyes. It needs a headset runtime that offers `XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND`. No camera image reaches the add-on. It is off by default.

## Checks

`PoseBlend` covers motion, `PolishedAndBlended` the rendered result and polished materials, `DeskWindow` the keyboard window, `HandMotion` the clicks and `Hud` the floating cards.
