# 0.9.50.16 · Clicks, HUD height and mouse turns

This experimental build changes True VR Mode. The measurements below come from Windows input replays, simulated game and headset clocks, and offscreen Direct3D 11 renders. Actual GW2 picks, headset comfort and end-to-end latency still need a playtest.

## HUD placement

At the default 100% size and curvature on a widescreen (16:9) desktop, the upper center is **30° above** the recentered horizon. The lower center stays **58.5° below** it. The curve in 0.9.50.15 was 60.7° tall, so the old top was only 2.2° above level. The new 88.5° surface puts the middle 14.25° below level. The centers of the skill icons move up about 1.5° because the row grows with the rest of the interface.

The entire interface, including the space between panels, uses one continuous coordinate system. Both dimensions scale together to preserve icon proportions. Reduce **HUD size** toward 70% for a view close to the earlier layout. **Skill bar angle** moves the whole surface. Existing preferences are preserved.

[HudTests](../tests/HudTests.cpp) projects 20,301 points into the measured Steam Frame eye frusta. Looking straight ahead, the central skill row stays visible in both eyes. 65% of the interface is visible in both eyes and 86% in at least one. All points enter both eyes across the tested poses with up to 30° of horizontal and downward rotation. The outer corners take a glance. The [stereo sweep](../tests/HudSweep.inl) measured a maximum center error of 0.601 pixel over 90 eye renders.

## Why the ring could jump

A hardware button poll, a window message and GW2 releasing its camera can occur in different frames. A tap now owns the physical client pixel through those events and for up to 100 ms after release. A real mouse count after release hands control back immediately. The game and both eyes now agree on whether that pixel belongs to a control. That keeps the ring on the button if a highlight changes or a HUD image arrives late.

A second problem occurred after the game pixel had already been calculated. The desktop camera and the headset can be meters apart. Sampling the desktop depth again could replace the shared stereo target with a much closer surface. [The pointer shader](../src/GoldRay.hlsli) now preserves the aim direction and contact. A depth mismatch can still tint the wedge silver. GW2 owns hit testing, including invisible selection boundaries and overlapping targets.

| Controlled reproduction | 0.9.50.15 | 0.9.50.16 |
| --- | ---: | ---: |
| Displaced readings across 64 taps | 128 of 192 | 0 of 192 |
| Stale camera restores rejected | 64 of 128 | 128 of 128 |
| Worst ring offset with 1.8 m between camera origins | 183 px | 0 px |
| Fast left drags missing initial travel | 32 of 32 | 0 of 32 |

[MouseHandoffTests](../tests/MouseHandoffTests.cpp) injects deliberately adverse event ordering into an isolated test window. The counts measure those cases. They do not estimate how often a player encounters the bug. [LitStereoTests](../tests/LitStereoTests.cpp) changes the desktop depth behind a stationary hand, including foreground surfaces, missing depth and sky. New counters in the Nexus log distinguish panel clicks, surface changes and movement shortly after a press. They store totals without click coordinates or screenshots.

## Turning

The first horizontal packet can precede the left button message. The input path now saves that packet for the matching drag. A tap still goes to GW2. Both buttons use the same camera interpolation with a shorter start for small movements. Independent right steering shows a bounded preview, accounts for each confirmed turn once and discards leftover motion on a fresh grip. Head rotation remains independent of the character’s steering.

[MouseResponse](../tests/MouseResponse.inl) exercises both buttons with head rotation, alternating strafe keys, reversals and stops. There were 480 trials across 30, 60, 90 and 120 game updates per second with an 80 Hz simulated headset. Every drag engaged in the test. Values are 95th percentiles at 60 game updates per second.

| Measurement | Right before | Right now | Left before | Left now |
| --- | ---: | ---: | ---: | ---: |
| First 0.2° of visible motion after the first mouse packet | 29.5 ms | 17 ms | 29.5 ms | 17 ms |
| Direction error during an 80°/s sweep | 3.03° | 1.37° | 1.91° | 1.19° |
| Direction error during a 120°/s sweep | 8.05° | 5.81° | 2.83° | 1.34° |
| Frame-to-frame speed change during the paced sweep | 8.88°/s | 7.92°/s | 8.78°/s | 5.82°/s |

The start measurement begins with an established hold. It excludes initial button capture and display hardware. The tradeoff is a small overshoot at reversal, 0.85° right and 0.88° left at 60 Hz. The game still limits how quickly the character can turn. At 30 Hz a fast right drag could lag by 15.12° at the 95th percentile, down from 18.58°.

In [DisplayPan](../tests/DisplayPanTests.inl), requested versus presented angle error improved in all 20 profiles. The recorded frame timing case improved from 3.16° to 2.34°. The uneven case improved from 4.58° to 3.02°. Speed variation improved in 18 profiles. The two slower profiles using small character turns worsened from 14.52 to 16.66°/s and from 6.15 to 6.69°/s. The source camera can still trail the headset. For example, the slow replay's 95th percentile scene-axis error rose from 24.05° to 24.81°.

## Reproduction

Build the Release targets with tests enabled. Run the following from a shell with CTest available, substituting the build directory if needed.

```powershell
ctest --test-dir build -C Release --output-on-failure -R '^(MouseResponse|DisplayPan|MouseHandoff|Strafe|LeftDrag|PresentedCamera|DragRecovery|HudSoftware|HudRaySoftware|LitStereo|BridgeSoftware)$'
```

For a headset check, open and close inventory with the pointer over a button, move straight down to a skill, then alternate gentle left and right drags in a clear area. Hold right and strafe while turning your head in both directions. Watch the pointer through the release and the scene immediately after stopping the mouse.
