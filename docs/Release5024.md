# 0.9.50.24 · Map, loading and Nexus windows inside the headset

This build has passed software tests only. It has not been played in a headset yet.

## Map and loading screens

True VR Mode no longer switches to a flat screen. Every picture that is not the live world now appears on the curved sheet used by the game HUD, with the same size, curvature and angle.

* **World map** · The last scene stands still around you and dims. It is drawn again for each head pose. The map fades in during the second half of GW2's 0.6 second swoop and fades out as it closes.
* **After the map** · The still scene remains until the first new stereo pair. The flat game picture is not shown in between. If the world has not returned after 1.5 seconds, the game appears on the sheet.
* **Loading and startup** · The game's picture appears on the sheet in a dark, head-tracked room. After loading, the last loading picture stays until the new world is ready in both eyes, then both fade.
* **Stalled game** · The last scene or picture stays in place instead of leaving the headset empty.

A mouse ring marks the desktop cursor on the map. Head steering, world aiming and camera feedback stay off until a live pair is displayed, as before. **Ctrl+Alt+B** still selects the large flat screen.

## Nexus and other add-on windows

Nexus draws after the game HUD has been measured, so its menus never reached True VR Mode. The add-on now repeats the finished Nexus overlay into a transparent image and places it in front of the HUD. This includes the Nexus bar, the GW2 VR menu and windows from other Nexus add-ons. A ring marks the mouse while it is over one of them.

Turn this off with **Ctrl+Alt+V → Settings → True VR interface → Show Nexus and add-on windows**.

* Copies are limited to about 40 a second and skipped while nothing changes.
* World markers from other add-ons are placed for the desktop camera. They will not line up with the stereo world.
* Overlays that do not use Nexus are not included.

## Checks

* `Stage` covers the order of map, travel, arrival and stalls, the position of the sheet against the HUD's own placement, window colour and coverage across two graphics devices, and the restored graphics state.
* `WorldTransitions` follows complete map visits and zone changes. It fails on any flat or empty headset frame during a map visit, and compares the held scene with the live pair before it.

The Nexus log reports **Nexus windows are drawn in the headset** once, and the time spent away from the live world after each map or loading screen.
