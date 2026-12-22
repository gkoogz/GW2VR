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
| **Nameplate size** | Adjusts native names and their attached details together from 75% to 200%. The default is 100%. Damage numbers keep their own animation scale. |

Use the tip of the wedge to point. Over a visible control the add-on uses the original client pixel for both the hover and the two eyes. Elsewhere it can correct the pointer for the different game and headset cameras. GW2 still determines whether a click hits a button or a target.

When a name disappears behind a panel on the monitor, the lettering already drawn by the game can still appear in full above the subject in VR. A panel that you look through in the headset can cover it there. Decorations drawn with the name share its contact point. Try selecting a friendly character, then turn your head while watching the separation between the name, head and health bar.

Press **Ctrl+Alt+B** for the full game screen if you need a large window, a dense menu or an overlay from another add-on. Press again to return. **Depth Mode** retains its own fixed screen and HUD controls.

## How the layers work

1. On the game device, [HudExtract](../src/HudExtract.cpp) compares the completed world with two stages of the same frame from [Good Render](https://github.com/HasKha/gw2-good-render). The first includes the game HUD and floating text. The next includes game windows and tooltips. All three precede the Nexus overlay. When available, the intermediate stage keeps a tooltip in one piece even where it covers the skills.
2. [The extraction shader](../src/HudExtract.hlsl) estimates transparency and removes the desktop background. Each four-by-four block sends a 32-bit summary of strokes, coverage, color group, scene depth and mask evidence to a nonblocking readback. When a separate name pass is available, the summary includes a second word per block with a one-bit change mask for each pixel. The full artwork stays on the GPU. The headset receives the isolated texture and matching layout together.
3. [HudQuads](../src/HudQuads.cpp) observes up to 192 six-index UI draws. It checks the viewport, projection, geometry, texture formats and constant buffers. Text, decorations and masked health fills use different vertex layouts. A fill fraction precedes the range in the masked layout. The conversion from the depth comparison and its allowance to axial metres is empirical.
4. The add-on copies the target at the start and end of the name pass. While GW2 draws, the observer only copies small vertex and constant buffer ranges into a bounded staging buffer. It does not change bindings, run another shader or read back pixels between individual draws. The existing end-of-frame comparison recovers the visible lettering, outlines and bar pixels before later panels and damage numbers can cover them. If two text submissions have identical bounds, the closer range owns that rectangle.
5. [HudLabels](../src/HudLabels.cpp) assembles adjacent damage digits and a possible impact marker with the same animation origin. They share one placement and render above names. Their distance comes from nearby character surfaces and visible native plates. Overlapping hits can share a projection so their shared pixels stay together. For other text the add-on groups strokes and outlines, protects panel regions and looks below the word for depth evidence.
6. A rising number can briefly reuse a measured distance if its new ink matches the previous position projected into the new camera. Predictions expire 260 ms after the last direct measurement. Missing ink cannot keep a label alive. Labels older than 120 ms and panels older than 180 ms are withheld. A world change invalidates the pair.
7. [HudTrack](../src/HudTrack.h) gives a name, health strip and associated details one contact. It projects the previous contact into the new game camera and filters only small residuals caused by pixel rounding. Camera motion can reveal that the point used for the depth test sits lower than the label. The tracker estimates that height difference from multiple views when the measured motion fits the geometry. When a new height estimate changes the distance, the tracker keeps the remaining adjustment in world coordinates so turning the camera does not rotate it around the target. A lost or ambiguous match resets the measurement. None of this filters the headset pose.
8. [HudDraw](../src/HudDraw.cpp) gives each native plate a common point in space and positions the artwork facing the current eye views. It can leave a clickable button intact where a name crosses it on the desktop. Words found only in the final image still need to be cut out of the panel. Thin strokes are filtered when they occupy less than one eye pixel. A closer name has more binocular disparity. The main panel and lower skill bar each use the recentered physical pose. [HudPlacement](../src/HudPlacement.h) shares their transforms with the pointer. The default surface is a sphere centered at the recentered eye position. The mapping keeps small icons at the same local scale in both directions. The cursor tip follows the curved surface at the game pixel, with the body of the wedge tangent there. World labels stay separate from this surface.

The shipping HUD keeps the images in memory. The Nexus log reports counts for the first observed combat digits and for normal coverage updates. It does not record text, coordinates or HUD screenshots. On a capture failure or before the game device is released, the add-on checks for a Direct3D removal code. That check requires a callback to run while the device is still available.

## Limits to check during play

* The distance in the game draw is a rendering input. It can differ from the surface of the subject. If it is unavailable, a nearby player can supply the wrong depth for a distant name, especially in a crowd. No entity list or combat log is required.
* Composite titles, levels, marks and health bars depend on which draws carry range data. Separate effects or controls may stay on the desk. The game can cull a label or clip it to its own viewport before the pass. No missing pixels are invented.
* Very small text, gaps in the actor mask, headings, icons, text over open sky and labels inside panel regions can remain flat. Rapid changes in visibility can cause a number to drop out. The headset cannot recover text that GW2 never drew.
* Two labels can still overlap in your view, especially at larger scales. For a partial overlap, the later rectangle owns the shared pixels. Parts of one name can therefore move with another. Ink already covered by another name in the same pass cannot be recovered. In a synthetic test with 18 range-tagged labels, 100% of marked pixels went to the intended depth at 136-pixel spacing. At 110 pixels the mean was 99%, and at 65 pixels it dropped to 82%. These figures describe those specific fonts and layouts.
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

The contact tests include a zero-offset reference, different projected heights, texture-coordinate changes and a sideways orbit immediately after the first height estimate. A thin alternating stroke at half scale is checked at 16 subpixel positions. A combat test puts two names, a depth-rejected draw, a two-part bar and a three-digit hit in the same region. It exercises both render-only and shader-readable targets and checks that the native render target and shader inputs remain bound. A pipeline statistics query checks for zero compute invocations during the simulated game draws. A capacity test fills the 192nd slot with the widest sprite and submits extra draws.

A local combat replay used six camera poses. Two of them also had per-draw pixel changes for the central area. Version 0.9.50.4 associated all 30 visible fills with text and grouped all 36 digits into 12 hits in those samples. The two other submitted fills were narrower than half a pixel and changed no pixels. The recordings cover only part of the game image. They do not establish live stability or headset comfort.
