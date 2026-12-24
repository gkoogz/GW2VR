# 0.9.51.2

- **Picture → Dynamic resolution** offers four choices: none, light (down to 80%), medium (down to 60%) and strong. It replaces Smooth, Balanced, Sharp and **Match the world to the graphics card**.
- While VR runs, the monitor shows a small notice in the middle. Hold its button for one second to exit VR. **Interface → Extras** can turn it off.
- **Interface → Keyboard camera → Find my keyboard automatically** moves the opening onto your keyboard from your finger positions while you type. It needs a headset that sends bare hands to games. New manual sliders: **Turn** and **Depth**.
- **Stop VR** is red and **Recenter** is yellow.
- The three sliders **In the game** from 0.9.51.1 are gone. They moved your eyes instead of the keyboard window.
- Names and health bars: hidden correctly for each eye, no longer cut by water or glass, and in the colour the game shows.
- Speech bubbles move as a whole. Rings and combo fields on the ground stay visible under particles.
- Sharper shadows, light and ground detail near you. Open sky outside the game picture is filled and steady instead of black.
- Cloth and weapons stay with your character, also when a new scene arrives.

# 0.9.51.1

- **Interface → Forward / back** slides the HUD along the floor.
- **Interface → Camera alignment** groups the keyboard window's sliders and adds **Side**, **Forward** and **Up / down** for your place in the game.

# 0.9.51.0

This version has passed no headset test yet. Everything below was checked with automated tests and pretend games only.

## Runs by itself

GW2VR has its own loader and its own Windows installer. Good Render is included unchanged. No other add-on manager is needed, and existing ones stay as they are. See [Install](Install.md) and [how the loader works](Standalone.md).

## Menu

- The headset icon sits in the row of icons at the top of the game screen. Hold Shift and drag to move it.
- The menu has six tabs. **Keys** changes every shortcut.
- A quick menu appears at character select. You can turn it off.
- **Start VR when a headset is connected** starts the last mode. It is off by default.
- One page shows the headset, world and game rates together.

## Fixes

- **Right clicks** on chat names and party members wait until the game has the pointer in the right place. A short still press counts as a click. An open context menu holds the head camera for a moment so that the menu stays open.
- **Lost focus.** When another window has the focus, a "!" with a spinner appears in front of you, because GW2 then ignores the camera steering.
- **Smooth character motion** moves weapons, back items and cloth together with the body.
- Short interruptions no longer lower the world resolution.

## Off by default

These need a headset test first.

| Setting | What it does |
| --- | --- |
| Smooth head motion | Turns the last finished picture to your newest head position on every headset refresh |
| Faster world updates | Captures two scenes at a time |
| Keep scenery outside the view | Draws still scenery that has left the game's own view for up to 12 seconds |
| Ground skill aim, Settle the camera before a skill | Correct ground targets for the camera's delay |

## Known gaps

- Windows of other add-ons are not shown in the headset, unlike in earlier versions.
- The installer and loader are not signed, so Windows may warn about them.
