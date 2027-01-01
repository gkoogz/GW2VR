# Depth theater room view

In Depth Mode, with or without Orbit, aim the gold ray just beyond the lower left edge of the screen. Click the **red slashed eye** to see your room. The open gold eye returns you to the sampled environment, or to a dark surround if **Match room to the scene** is off. The screen and its controls stay in place. At extreme downward tilts the button moves up the left edge so you can still reach it.

The button needs the 3D pointer, a focused game session and an OpenXR runtime that advertises alpha blending for this view. If the headset cannot supply the room, it may show a dark background. Enable room view on the headset if needed. The choice resets when you leave Depth for True VR, lose XR focus or stop VR. The keyboard opening is separate.

This uses the headset compositor. The add-on receives no room footage and does not change camera permissions. A desktop mirror may show black outside the game while you see the room in the headset. Do a test recording before relying on a spectator view.

## Decision record DEP-11, Q-034

Baseline 0.9.51.32 (fc42d1c). Change in 0.9.51.33. The keyboard opening already requests OpenXR environment blending. Can the theater keep the game opaque while the user deliberately opens the rest of the view to the room?

* Treat input and display as one feature. Use the existing outside pointer and an eye below the lower left rim. A matching left press and release toggles the view. Cancel, a missed release, the window picker and a hidden target must never open it. No saved approval across VR sessions.
* Compare the actual theater shaders with a software D3D11 device. The same eye and scene must have identical game pixels in both states, zero RGBA outside an open screen and opaque surroundings when closed. Check both eyes, curved layouts, controls, unsupported blending, focus, app menus and switching modes. Test the pointer with desktop windows disabled as well as enabled.
* Reject a change that opens only one eye, exposes the room without input, starts desktop capture to operate the button, displaces a game hit, or requires reading camera video. Restore the verified .32 player if a gate fails.
* A runtime advertising alpha blending is evidence for a compositor request. Only an in-headset check can confirm real imagery. The desktop mirror and the runtime's camera API are separate outputs.

## Reproduction

Run the CTest cases `PanePlace`, `PaneLook`, `PanePointer`, `PaneSession`, `DepthOrbitStereo`, `DepthRoomView`, `TheaterRaySoftware` and `TheaterRoomSoftware` serially in a test build. The placement sweep covers 4,860 combinations. The software shader comparison matched 219,535 game pixels across four layout pairs. These are synthetic tests.

On a supported headset try both Orbit states. Click once, move your head while watching the lower edge, click again, and repeat with floating windows off. Drag a window over the eye and release. Confirm that the drag releases without switching the room. Switch to True VR and back. Expect the red slash. A report of room imagery in the headset and a report of room imagery on the monitor are independent observations.

Related evidence is in the reference under DEP-10, HUD-13, HUD-14 and OXR-11.
