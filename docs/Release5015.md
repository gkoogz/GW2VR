# Continuous HUD and moving gold pointer in 0.9.50.15

## What changed

The inventory, menus, skills and experience bar share one curved surface in **True VR Mode**. The bottom of the interface stays at your chosen **Skill bar angle**. The rest of the interface now comes down to meet it. If the upper controls feel low, reduce **Skill bar angle** under **Ctrl+Alt+V → Settings → True VR interface**. Existing size, curvature and angle settings carry over.

The gold wedge travels left, right, up and down on a smaller copy of that surface. It turns to point at the ring. The beam fades before the ring so the control under it stays visible. A change in target depth can turn the wedge without pulling its tip across your view.

This build also includes the [sky recovery and GPU timing changes](Release5014.md).

## Quick review

1. Face the keyboard, press **Ctrl+Alt+C** and look down at the skills.
2. Open the inventory and place its bottom edge just above the skill bar. Move the ring slowly down from the window to the icons, then back up. Sweep sideways across both ends of the row. Check GW2's hover highlight against the ring.
3. Look slightly left and right with the mouse still. The ring should stay on the same control. Close the inventory and check the beam over nearby ground and distant scenery.

## How it works

[HudDraw](../src/HudDraw.cpp) previously selected a different surface for the lower bar. That could move the ring and artwork even when the mouse crossed by only one client pixel. The drawing shader, game input and both eyes now share [one placement](../src/HudPlacement.h). The game can still tell a skill from a window in front of it. That distinction affects which item owns a click and which artwork is visible.

At full curvature the HUD uses a transverse Mercator grid on a 2.2 m sphere. The lower center fixes the tilt. The horizontal scale falls off toward the sides at the same rate as the vertical scale, preserving the local shape of square icons. At zero curvature all the controls use a single flat surface.

The [session](../src/Session.cpp) uses the physical mouse coordinates before world aiming corrections. It takes the displacement from the HUD center, scales it to 8.2%, and rotates it into the shared head frame. Both eyes see the same near tip. The [pointer shader](../src/GoldRay.hlsli) draws the contact last so the wedge cannot hide the ring when you look directly along the beam.

## Verification

All 94 selected CTest cases passed, including 49 offline VR cases. All 126 Python tests passed. The marker sweep ran on both WARP and the physical GPU. The hardware run also passed 60 comparisons of the world and panel pointer at three world scales.

| Check | Result |
| --- | --- |
| [One-pixel sweeps](../tests/HudTests.cpp) at 2560 × 1440 | 216,270 steps. All 216 crossings between skills and other controls kept the original client position. The largest step on the HUD was 2.543 mm. |
| Default 16:9 placement | Lower center 58.5° down. Skill row center 55.16° down. Largest angular change from the old row across 111 sampled locations was 0.375°. |
| Recorded Steam Frame eye fields with 64 mm eye separation | All sampled skill positions fit in both eyes facing forward and looking 30° down. Looking down, 20,120 of 20,301 HUD points fit in both eyes and every point fit in at least one. |
| [Direct3D 11 marker sweep](../tests/HudSweep.inl) | 90 eye renders per device at 640 × 640, using 0%, 50% and 100% curvature. The largest distance from the rendered marker center to the projected target was 0.54 pixels. Both the tip and contact were visible at the expected locations. |

These checks use synthetic controls and simulated poses. They leave physical comfort and live game interaction for headset review. The world still depends on the game camera's visible area, on depth samples and on the game's own picking rules. Near the edge of that area a world target can be out of reach. Moving off a window can change the distance to the target. [Depth Mode and floating labels](Interface.md) keep their existing placement.

## Reproduce

From a configured Windows build with testing enabled, run these commands in PowerShell.

```powershell
cmake --build build --config Release --target HudTests LitStereoTests MouseHandoffTests
ctest --test-dir build -C Release -R '^(HudRaySoftware|HudSoftware|MouseHandoff)$' --output-on-failure
& .\build\Release\LitStereoTests.exe --pointer
```

For a hardware run, use `--gpu-hud-sweep` or `--gpu-pointer` with the same executable. Pass an existing output directory after `--hud-sweep` or `--gpu-hud-sweep` to save the 30 full-curvature views as PPM files. The green square marks the source pixel. The gold ring and the wedge come from the regular pointer shader.
