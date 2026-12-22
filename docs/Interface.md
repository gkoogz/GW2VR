# True VR interface

The game HUD and 3D labels start enabled in both **Fixed Mode** and **Orbit mode**. Face your keyboard and press **Ctrl+Alt+C** to center the interface. Glance down for health and skills. The corners of the HUD stay in the same place relative to your seat when you turn the game camera. You can look away from them.

## Adjust the view

Open **Ctrl+Alt+V → Settings → True VR interface**.

| Setting | What changes |
| --- | --- |
| **Show game HUD** | Shows the game controls, including the separate skill bar. Turn this off to see just the world and any enabled 3D labels. |
| **HUD size** | Scales the panels from 70% to 130%. The default is 100%. It leaves camera distance and eye resolution alone. |
| **HUD curvature** | At the default 100% the panels curve around your seat in both directions, so the skill icons face up toward you and the corners turn inward. Use 0% for flat panels. |
| **Skill bar angle** | Moves the lower edge from 32° to 67° below level. Decrease it to bring the bar up. Increase it to leave more room for the character. The default is 58.5°. |
| **Reset HUD position** | Restores size, angle and curvature. Use **Ctrl+Alt+C** to change where the desk faces. |
| **Names and combat text in 3D** | Uses GW2's distance when available and estimates depth for other supported text. Turn it off to hide those labels. Unrecognized text can still appear on the HUD. |

Use the tip of the wedge to point. Over a visible control the add-on uses the original client pixel for both the hover and the two eyes. Elsewhere it can correct the pointer for the different game and headset cameras. GW2 still determines whether a click hits a button or a target.

When a name disappears behind a panel on the monitor, the lettering already drawn by the game can still appear in full above the subject in VR. A panel that you look through in the headset can cover it there. Decorations drawn with the name share its contact point. Try selecting a friendly character, then turn your head while watching the separation between the name, head and health bar.

Press **Ctrl+Alt+B** for the full game screen if you need a large window, a dense menu or an overlay from another add-on. Press again to return. **Depth Mode** retains its own fixed screen and HUD controls.

## How the layers work

1. On the game device, [HudExtract](../src/HudExtract.cpp) compares the completed world with two stages of the same frame from [Good Render](https://github.com/HasKha/gw2-good-render). The first includes the game HUD and floating text. The next includes game windows and tooltips. All three precede the Nexus overlay. When available, the intermediate stage keeps a tooltip in one piece even where it covers the skills.
2. [The extraction shader](../src/HudExtract.hlsl) estimates transparency and removes the desktop background. Each four-by-four block sends a 32-bit summary of strokes, coverage, color group, scene depth and mask evidence to a nonblocking readback. When a separate name pass is available, the summary includes a second word per block with a one-bit change mask for each pixel. The full artwork stays on the GPU. The headset receives the isolated texture and matching layout together.
3. [HudQuads](../src/HudQuads.cpp) observes six-index draws between the world and HUD boundaries. It copies four vertices and two small constant buffers for up to 192 candidates into a single staging buffer. A match requires consistent UI dimensions, projection, atlas coordinates, clip planes and a plausible range. The observed range plus its depth allowance gives axial distance after conversion to metres. This interpretation of shader inputs is empirical. The first matching group of range-tested draws uses a 16-bit text surface. Two snapshots of the render target isolate what the game actually printed before later panels. This preserves letter shapes, outlines, colors and any decorations in that group. Transparency is estimated from the change in color. No font installation or text recognition is needed.
4. [HudLabels](../src/HudLabels.cpp) checks for visible marks inside each rectangle in the isolated pass. Without that pass it checks the final image and leaves overlapping windows on the desk. For other text, including damage numbers, it groups strokes and outlines, protects common panel regions and looks below each word for character surfaces or a well-supported foreground edge. Each accepted word gets one distance even when its last letters have sky behind them. Color helps group text. The renderer never assigns faction or identity.
5. A rising number can briefly reuse a measured distance if its new ink matches the previous position projected into the new camera. Predictions expire 260 ms after the last direct measurement. Missing ink cannot keep a label alive. Labels older than 120 ms and panels older than 180 ms are withheld. A world change invalidates the pair.
6. [HudTrack](../src/HudTrack.h) associates nearby components at matching ranges. It projects the previous 3D contact into the new game camera before correcting subpixel changes in position. Atlas coordinates, proximity and depth all have to agree. It discards ambiguous matches and has no effect on the current headset pose.
7. [HudDraw](../src/HudDraw.cpp) gives each native plate a common point in space and positions the artwork facing the current eye views. It can leave a clickable button intact where a name crosses it on the desktop. Words found only in the final image still need to be cut out of the panel. For overlapping rectangles only the later draw gets the shared pixels. A closer name has more binocular disparity. The main panel and lower skill bar each use the recentered physical pose. [HudPlacement](../src/HudPlacement.h) shares their transforms with the pointer. The default surface is a sphere centered at the recentered eye position. The mapping keeps small icons at the same local scale in both directions. The cursor tip follows the curved surface at the game pixel, with the body of the wedge tangent there. World labels stay separate from this surface.

The shipping HUD path keeps the images in memory. Its local diagnostics count frames, masks and labels without saving text, coordinates or HUD screenshots. The ordinary scene recorder finishes before the HUD pass.

## Limits to check during play

* The distance in the game draw is a rendering input. It can differ from the surface of the subject. If it is unavailable, a nearby player can supply the wrong depth for a distant name, especially in a crowd. No entity list or combat log is required.
* Composite titles, levels, marks and health bars depend on which draws carry range data. Separate effects or controls may stay on the desk. The game can cull a label or clip it to its own viewport before the pass. No missing pixels are invented.
* Very small text, gaps in the actor mask, headings, icons, text over open sky and labels inside panel regions can remain flat. Rapid changes in visibility can cause a number to drop out. The headset cannot recover text that GW2 never drew.
* If two labels overlap, the image contains a single color at each pixel. Parts of the older label inside the overlap can move with the newer one. In a synthetic test with 18 range-tagged labels, 100% of marked pixels went to the intended depth at 136-pixel spacing. At 110 pixels the mean was 99%, and at 65 pixels it dropped to 82%. These figures describe those specific fonts and layouts.
* Unusual UI scales or layouts may split a panel. Large changes to most of the image, including some full-screen windows, suppress the overlay so the desktop world cannot cover the immersive view. Use the full game screen for those windows.
* Check the lower bar with your own zoom, sitting height and headset. The default leaves space for the character in the recorded third-person views. An extreme camera angle, a mount or a narrow field of view can change the clearance.

## Automated checks

With the [Windows build](../README.md#build-the-headset-add-on) configured, run the following in PowerShell.

```powershell
cmake --build build --config Release --target HudTests BridgeTests MouseHandoffTests EyeResolutionTests
ctest --test-dir build -C Release -R "^(HudHardware|HudSoftware|Bridge|MouseHandoff|EyeResolution)$" --output-on-failure
```

The hardware and WARP tests generate a world, labels, skills and a crossing dialog on Direct3D 11. They check layer isolation, transparency, near and far stereo disparity, vertical agreement, head movement, world scale, rising numbers and expiry. Additional tests cover reused constant buffers, clipped quads, overlapping names, hidden labels, invalid ranges, changing UI scale and a nearby character unrelated to a name. The bridge checks transmission with the cursor visible and hidden. The mouse test moves the observer between hover and press, including a client size that differs from the artwork.

A controlled test swept yaw, pitch, camera distance, lateral position and field of view over a fixed point. For the 224 measured samples, the root mean square distance from the correct position fell from 0.421 to 0.111 desktop pixels. This measures rounding in the source image. It does not measure headset tracking latency. A separate GPU test put an opaque control over a synthetic name, title, level marker and two-tone health bar. All four pieces stayed together, the control kept its hit area and an invisible draw stayed invisible.

A local replay used one 2560 × 1440 gameplay frame and the inputs to its 254 UI draws. Thirteen matched the observed range layout. Eleven had visible text and were placed at depth, including a pair with overlapping rectangles. Two left no visible pixels and were omitted. For ten with a character mask below the text, the median absolute difference between the inferred range and nearby surface depth was 0.28 m. This comparison measures agreement with visible surfaces in one frame. It cannot identify an actor or guarantee placement in other scenes.

In a separate local replay, controlled text was placed above the character in two recorded scenes. The estimated distances were 16.19 m and 14.87 m. Samples on the head measured 16.14 m and 14.84 m, while the background behind the text was 29.96 m and 35.64 m away. In the image-only path, some digits near permanent corner controls stayed flat. These checks leave live combat accuracy and headset comfort open for playtesting.
