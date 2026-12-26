# 0.9.51.6 (preview for a play test)

This preview is under test. The earlier team measured world placement and lighting in Guild Wars 2 using a simulated headset. Steam Frame and Meta Quest still need testing on this revision. The [engineering notes](../HANDOVER.md) track validation.

- **Running and riding.** Three recorded tests started with 21 of 49, 11 of 47 and 21 of 39 world updates out of place. After the correction, the three runs had zero misplaced updates out of 47, 46 and 40. Movement of the character's body relative to the camera is a separate open issue.
- **Lighting.** The earlier team measured about 1.8 ms less GPU time per stereo pair while standing in one location. The saving varied with motion.
- **Sky.** The headset keeps more consistent colors when the brightness of the scene changes. A synthetic day and night check passed on the Radeon. In-game review is still pending.
- **Edges.** The renderer reduces bright specks around figures against a bright background.
- **Window switching.** When another window has keyboard focus, the add-on dims the area outside the game's view because the game stops drawing it. A notice explains how to return. Menus, the VR icon and the performance display stay behind other windows.
- **Headset detection.** Messages identify the active OpenXR runtime.

The normal preview uses the established order for acquiring each headset image. A developer can request a single comparison session. During that comparison the order changes every minute or two while you can see the game world. Its log contains the order and timings. The GPU figure may change by a few milliseconds when other work overlaps the eyes. A sustained drop in performance returns the renderer to the established order. The comparison pauses in the background.

After returning to the game with the keyboard, a small mouse movement may still be needed before the game camera follows your head.

# 0.9.51.5 (preview for a play test)

Not fully tested yet. Checked in the running game with a simulated headset.

- **The world no longer jumps** for a moment when something pushes the game's camera or a frame is slow.
- **The outline of what you point at** follows the figure in each eye.
- **Light in places the game's own camera cannot see** is worked out from the game's lamps, sun and shadows instead of guessed.
- **No hard diagonal line in the night sky.** The sky seen through a gate flickers less.

# 0.9.51.4

Checked in the running game with a simulated headset, not yet on a real one.

- **A still world stays still when you turn your head.** In some sessions the whole picture jumped by a small step while the camera turned, until you closed the game. The add-on measures the scale of the game once when a world opens. A slightly wrong result switched off the correction of the camera for the whole session.

# 0.9.51.3

Checked in the running game with a simulated headset, not yet on a real one.

- **Alt+Tab windows** open in VR. In earlier builds the picture of a window could never start inside the game, because another add-on loader there has the same file name as a part of Windows. Hold Alt, press Tab, let go to choose.
- **Click and type in them.** Click a window to use it, with its menus and dialogs. Click outside it or press Alt+Tab to return to the game.
- **Ground skills** land where the pointer was when you pressed the key. GW2 reads the pointer about 0.3 seconds later, so the add-on now holds that point until then. A click ends the hold at once and lands where you click.
- **Combo fields** show their upright rim, for example the purple one of Chaos Storm.
- **Interface → Keyboard camera → Find it with my controllers.** Lay both controllers on the keyboard, one at each end, for two seconds. The opening moves there and takes its width and angle.
- **Follow my typing hands** is the new name of the automatic search. It works only on headsets that report bare hands to games. No sign of that was found on Steam Frame.
- The keyboard opening is requested only while you look towards it. Over Steam Link the headset shows its cameras by keying out green, which may be why greens looked grey.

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
