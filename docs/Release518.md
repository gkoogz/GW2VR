# GW2VR 0.9.51.8

This experimental Windows x64 build changes the [VR interface](Interface.md), the Depth theater and [how desktop windows receive the mouse](Windows.md). [Download the installer and checksum](https://github.com/gkoogz/GW2VR/releases/tag/v0.9.51.8) · [Installation guide](Install.md) · [Previous version](https://github.com/gkoogz/GW2VR/releases/tag/v0.9.51.7)

## Things to try

1. Open **Ctrl+Alt+V**. The tabs and performance readings stay visible while you scroll through the options. Under **Interface → VR icon**, set **Place** to **Where I put it**. Turn on **Show these numbers while playing** and right-drag the floating readings. The icon keeps its own position.
2. Set **Interface → HUD curvature** beside the other placement controls. Switch to **Depth** and adjust the theater. Change modes twice. True VR and Depth should each recover their own layout, even after a restart.
3. In Depth, compare a nearby name, a distant name and the skills. The skills stay on the screen. Recognized names, bars and damage numbers use the world's stereo depth. Try hiding the game HUD while keeping 3D names on. On frames without a usable separate interface, the original game HUD can return in one piece.
4. In True VR with the **3D pointer with golden beam** enabled, put a desktop window across part of Settings. The pointer should reach the front window and the exposed controls beside it. The return click should leave the control behind it alone.

Add-on menus are always included. An older saved setting that hid them is ignored. The notes under **Smooth character motion** and **Show my keyboard** explain the possible pose distortion and the limits of the passthrough window.

## Returning to the game

A click outside a focused desktop window gets one direct activation attempt on release. The press and release must belong to the same window session. The click path sends no helper clicks or keyboard events. **Ctrl+Alt+W** remains available if Windows refuses the request.

SteamVR can also take headset focus after GW2 has already regained Windows focus. The add-on counts those two events separately. The [local comparison tool](../tools/measure/README.md#return-from-a-desktop-window) checks whether Steam sent a dashboard request near a return. Neither tool changes Steam, closes overlays or records window contents.

## Verification

The first 204-test pass had 199 successes, two timeouts, a fixed-pose picture comparison failure and two actor timing failures. The picture test assumed the opening fade would end after a fixed time, but each frame can advance the fade by at most 34 ms. It now counts fully visible stereo pairs before comparing pixels. Both image orders, both timing failures and both timed-out checks passed on the rebuilt candidate in a separate six-test run, including the software comparison. No timeout or image tolerance was relaxed. The measurement tools passed 16 tests. Setup passed its internal package check.

- The menu tests exercise six tabs at 1920×1080, 1366×768, 1280×720 and 1024×768 with 100%, 150% and 200% font scaling. They check the window bounds, horizontal clipping, scrolling and footer placement. The floating monitor test grabs the display off center and checks that it stays on screen after a resize.
- An offscreen rendering test compares the same marks drawn as world geometry and as labels, with flat and curved layouts, a head turn and a lean. The largest measured offset in 16 comparisons was 0.72 pixels at 896×896 per eye. A separate simulated OpenXR session sends the desktop picture, world, depth and separated label texture through the game and headset graphics devices. It checks stereo separation, HUD visibility, the menu pointer, the fallback picture and recovery.
- The simulated desktop tests cover overlapping windows, press and release ownership, both mouse event orders and both True VR renderers. They compare the laser with the fallback marker in both eyes, including when desktop windows are disabled.

## Still needs a headset

Check a fresh game launch and a second VR session after **Stop VR** in the same game. In each, use a desktop window and click the game again. Check for a Steam dashboard, a misplaced pointer, or accidental activation of a control behind the window. The automated tests do not exercise a real Windows foreground transfer or a streamed Steam dashboard. Check live name placement in combat as well.
