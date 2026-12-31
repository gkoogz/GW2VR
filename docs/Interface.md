# VR interface

The game HUD and 3D labels start enabled in both **Fixed Mode** and **Orbit mode**. Face your keyboard and press **Ctrl+Alt+C** to center the interface. Glance down for health and skills. The corners of the HUD stay in the same place relative to your seat when you turn the game camera. You can look away from them.

## Before you enter the world

[Character select, loading screens and the map](MapTravel.md) use the same golden beam as the game. With desktop windows enabled, move beyond the game edge to reach one. The layered pictures work automatically. There is no separate setup for each background.

## Adjust the view

Open **Ctrl+Alt+V → Interface**. The section heading names the view you are adjusting. **True VR HUD** is shared by Fixed and Orbit. **Depth Mode theater** has its own saved settings. Switching modes restores that mode's size, height, distance, curvature, HUD visibility, label depth and name size. With VR stopped, the controls follow the last selected mode.

### True VR HUD

| Setting | What changes |
| --- | --- |
| **[Aspect ratio](#bring-the-corners-closer)** | **Match game** leaves GW2 alone. The other choices change its window and HUD layout in True VR. |
| **Show the game HUD** | Shows the game controls, including the skill bar. Turn this off to see just the world and any enabled 3D labels. |
| **Size** | Scales the whole interface from 70% to 130% around its lower edge. At the 16:9 defaults the upper center sits 20° above seated eye level. Camera distance and eye resolution stay the same. |
| **HUD curvature** | The default 40% gives the HUD a gentle curve in both directions. The outer columns keep the same physical height as the middle. At 100% the surface faces your seat everywhere. Use 0% for a flat HUD. |
| **Tilt** | Rotates the whole HUD. The lower center ranges from 0° to 88° below level before any height or distance adjustment. The default lower edge is 51.5° below level. Skill centers sit about 48° below level. |
| **Height** | Raises or lowers the whole interface by up to 1.25 m without rotating it. |
| **Bulge** | At 0% the outer columns and center have the same height. Raising it bows the middle of the top up and the middle of the bottom down. |
| **Forward / back** | Slides the whole HUD along the floor, from 0.6 m closer to 2 m further away. It keeps its real size and height, so it looks smaller from further away. Beyond about 0.7 m the lower edge rises so far that the mouse can no longer aim at the ground right at your character's feet. |
| **Reset HUD position** | Restores size, tilt, height, distance, bulge, curvature and Match game. Use **Ctrl+Alt+C** to change where the desk faces. |
| **Names and damage numbers in 3D** | Uses GW2's distance when available and estimates depth for other supported text. Turn it off to hide those labels. Unrecognized text can still appear on the HUD. |
| **Name size** | Adjusts native names and their attached details together from 75% to 200%. The default is 100%. Damage numbers keep their own animation scale. |

### Bring the corners closer

1. In GW2, open **Options → Graphics → Resolution** and select **Window**. GW2's full screen modes can keep drawing at the old size when the window changes.
2. In **True VR Mode**, open **Ctrl+Alt+V → Interface → Aspect ratio**. Start with **4:3**. Try **1:1** to bring the two sides closest together.
3. The menu shows the size once GW2 draws at the requested dimensions. **Match game** returns to your usual game window. Stopping VR and switching to Depth Mode also restore it. To go back to normal full screen, choose your previous resolution in GW2.

GW2 lays out the whole interface again. A wide inventory, chat, map and skills share less horizontal space. If they overlap, try a wider ratio or reduce **Interface Size** in GW2. The gold ray follows GW2's client area. Black margins on the monitor do not accept game clicks.

| Game layout | 1080p | 1440p | 4K UHD |
| --- | ---: | ---: | ---: |
| 16:9 | 1920 × 1080 | 2560 × 1440 | 3840 × 2160 |
| 16:10 | 1728 × 1080 | 2304 × 1440 | 3456 × 2160 |
| 3:2 | 1620 × 1080 | 2160 × 1440 | 3240 × 2160 |
| 4:3 | 1440 × 1080 | 1920 × 1440 | 2880 × 2160 |
| 5:4 | 1350 × 1080 | 1800 × 1440 | 2700 × 2160 |
| 1:1 | 1082 × 1080 | 1442 × 1440 | 2162 × 2160 |

At 1080p, start with 4:3. In a live 1082 × 1080 window, only about 116 pixels of the minimap's width remained visible with the tested game settings. Check your chat, skill bar and minimap together before settling on a layout.

The square option adds one pixel on each side. An exactly square surface caused the live world and interface callbacks to stop at the waypoint. Keeping two extra columns preserved both.

The headset keeps its eye resolution and field of view. GW2 draws less world at the sides as its window narrows. The scenery cache can reuse things already seen, but newly encountered objects and moving characters may appear later. If you see pop-in, try 4:3 or **Match game**. The **Size** slider changes how large the existing HUD looks without changing what GW2 draws.

### Depth Mode theater

At 100% size and 0% curvature, the screen fits the overlapping view of both eyes at a distance of 2 m. **Size** scales the picture from 70% to 130%. **Tilt** angles the center up or down by up to 60°. Positive values lower it. **Height** moves the screen vertically. **Forward / back** moves it from 0.6 m closer to 2 m farther away. **HUD curvature** bends the game picture, HUD and pointer surface together. **Bulge** makes the middle taller. You can adjust the screen even with the game HUD hidden. **Reset HUD position** resets only the current view's placement controls.

**Names and damage numbers in 3D** uses the same label recognition as True VR. When a label has a depth estimate, the two eyes place it at the corresponding point in the stereo picture. Turning the option off leaves text in the original game HUD. If a frame lacks a usable separate HUD, Depth Mode can show the original HUD for that frame. **Name size** affects the separated names and their attached details.

**Mouse → 3D pointer with golden beam** keeps the gold wedge near your hands. Move the mouse between a nearby object and distant terrain. The ring at the end of the beam should sit on each surface, then move forward onto the inventory, skills or a dialog. You can turn 3D names off independently. With the golden beam switched off, the simple marker stays on the theater screen.

Depth Mode keeps the same desktop pixel that GW2 receives. It reads distance from the game image on the graphics card. This is the visible surface at that pixel. A transparent surface can expose the depth behind it, and a ground skill can have its own range or collision rules. A missing depth sample leaves the ring on the screen. If the interface cannot be separated, the comparison between the game and HUD pictures can miss faint controls.

### Menu and performance

For the [True VR performance choices](SceneryTiming.md), open **Advanced**. You can switch between the two timing options while playing. They leave your eye resolution, interface and game settings alone.

All tabs keep the same performance readout below the settings. Scroll the settings area to reach more controls on a small screen. The readout shows the measurements available in the current mode, including world updates in True VR.

Turn on **Show these numbers while playing** for a compact floating readout. Choose **Interface → VR icon → Place → Where I put it** and drag the numbers with the right mouse button. Their position is saved separately from the icon and scales with the window. The two automatic placements keep the numbers beside the icon.

### Windows and keyboard

Add-on windows are always enabled. **Desktop windows** holds the separate switch **Windows in VR**, which starts on. It hangs the open windows of your PC beside the game. See [Windows in VR](Windows.md) for the keys, the mouse and the limits.

**Keyboard camera** opens a passthrough window onto the real keyboard. Moving the opening changes what you can see. The keyboard stays where it is on your desk. To use **Find it with my controllers**, lay one controller at each end of the keyboard for two seconds.

### Popups over the HUD

In **True VR Mode**, leave **Show the game HUD** on. In **Depth Mode**,
leave both **Show the game HUD** and **Names and damage numbers in 3D**
on. The second setting lets Depth Mode separate the game interface
from the desktop image. Switching it off returns to the original flat
interface, including popups. The two modes keep their preferences separately.

An item menu or tooltip can float a little above its parent. A second
panel can sit slightly closer again. For a confirmation, only the
dialog should lift. The darker area around it still blocks clicks.
The tip of the golden ray follows the raised artwork. Aiming still
uses the same game pixel. Unrecognized artwork stays on its parent.
Game menus and the VR add-on's own settings use different layers.

In True VR with the 3D pointer, **Hold the camera while a right-click
menu is open** lets you look around the list without starting a camera
drag. An intentional drag takes over. Try a right click on an item,
check the highlight as you look around, then click an empty spot.

### Aiming in True VR

The old preset of 100% size, 58.5° down and 100% curvature moves to the new defaults on load. Custom combinations stay as saved. To adopt the new settings manually, choose **Reset HUD position**. A wider or narrower desktop can change the angular limits.

Aim with the ring at the far end of the beam. The gold wedge follows the mouse on a smaller surface with the same curvature. A dialog, inventory window or skill icon under the ring leaves the wedge on that same path. Over a visible control the add-on uses the original client pixel for both the hover and the two eyes. Elsewhere it can correct the pointer for the different game and headset cameras. GW2 still determines whether a click hits a button or a target.

When a name disappears behind a panel on the monitor, the lettering already drawn by the game can still appear in full above the subject in VR. A panel that you look through in the headset can cover it there. Decorations drawn with the name share its contact point. Try selecting a friendly character, then turn your head while watching the separation between the name, head and health bar.

Press **Ctrl+Alt+B** for the full game screen if you need a large window, a dense menu or an overlay from another add-on. Press again to return. The full game screen has its own controls under **Advanced**.

The dimmer behind a confirmation can cover the whole screen. A coarse brightness comparison and evidence of a central window distinguish this from a fade. In that case the backdrop also receives UI input. A menu that uses a different draw order or very low contrast may still need the manual full-screen shortcut.

For an instant ground skill, the add-on keeps the finite point chosen for
the keypress. It can project that same point through later game cameras
while GW2 resolves the skill. A new click, invalid tracking, a change of
camera mode or a target leaving the game view can end the hold. GW2 still
applies its own range, terrain and line-of-sight rules. A short right drag
that has already turned the character no longer sends a second action
as a click when you let go.

## Dynamic resolution

**Picture → Dynamic resolution** has four choices. Each gives up more of the picture for speed than the one before, and the grey text under the dropdown names what the chosen one gives up. The table in [DynamicLevels.h](../src/DynamicLevels.h) is the single source for the eye pass, that text and the tests.

| Choice | World size | The world shrinks when both eyes take more than | Part of each eye that is drawn | Kept scenery at the edge of view left out when it looks smaller than | Edge smoothing |
| --- | --- | --- | --- | --- | --- |
| **No dynamic resolution** | always 100% | never | all of it | nothing | on |
| **Light, down to 80%** | 100% to 80% | 74% of one refresh of the headset | all of it | 0.4% of the field of view | on |
| **Medium, down to 60%** | 100% to 60% | 62%, so the game keeps more of the graphics card | all of it | 0.8% | on |
| **Strong, as low as needed** | 100% to 40% | 50%, so the game keeps half of it | a circle around the lens centre | 1.6% | off |

The percentage refers to the chosen eye resolution. Light and Medium draw the whole eye. In direct rendering, Strong crops the world to a circle centred on the lens axis that stops 10% short of the farthest edge. The HUD, names, add-on windows and pointer keep their resolution and can still use the corners. With Smooth head motion active, the worker keeps the full, wider world image because a later head turn can bring a corner into view. Strong still skips small retained scenery and disables edge smoothing. The menu shows which behavior applies. The headset's own hidden-area mask can still restrict the final view.

Edge smoothing and the size threshold for retained scenery come from one settings snapshot for both eyes. Changing the menu during an eye draw takes effect on the next pair.

What the eyes show beside the game's own picture is scenery the add-on has kept from earlier looks and draws again itself. A level leaves such a piece out while it looks smaller from the eye than the given part of the eye's field of view, measured as the widest angle across its box (what covers about 12, 24 and 49 pixels in the middle of a picture of 3,036 per eye), so small far objects appear at the edge of view a little later. Because the size is an angle from the eye and not a size on the flat eye picture, it does not change when the head turns: a piece cannot blink with the sway of a still head or appear and vanish on a turn. A pole or a box that reaches behind the eye is never small. The game's own picture, the character and everything the game draws now are never left out, and nothing in the game is changed. While a level is chosen the log counts them: `Small kept scenery N. Left out in this window X draws, since the start Y.` The test rig can take each saving away while the game runs: `flag level-small 0`, `flag level-rim 0`, `flag level-share 0`.

Measured on two recordings at 3,036 × 3,036 per eye (light pass of one pair of eyes, the largest single item of the eye pass, median of 18 pairs each, levels taken in turns): 6.8 and 7.2 ms with no dynamic resolution; at the smallest world of each level 5.2 and 5.4 ms for Light, 3.4 and 3.6 ms for Medium and 2.2 ms for Strong. At full world size Light and Medium cost what no dynamic resolution costs; Strong's circle alone saves 1.2 to 1.4 ms. At 2,125 × 2,125, measured earlier, the cheapest pairs were 3.9 ms, then 2.9 to 3.3, 1.9 to 2.1 and 1.2 to 1.5 ms (another program used the card during that run, so the medians there are not in order, and Light and Medium still had a corner cut they no longer have). What leaving out small kept scenery saves has not been measured: no recording holds single objects, so it is a reading for the game with `flag level-small`.

## How the layers work

1. On the game device, [HudExtract](../src/HudExtract.cpp) compares the completed world with two stages of the same frame from [Good Render](https://github.com/HasKha/gw2-good-render). The first includes the game HUD and floating text. The next includes game windows and tooltips. All three precede the Nexus overlay. When available, the intermediate stage keeps a tooltip in one piece even where it covers the skills.
2. [The extraction shader](../src/HudExtract.hlsl) estimates transparency from overlapping neighbourhoods and removes the desktop background. Each four-by-four block sends a 32-bit summary of strokes, coverage, color group, scene depth and mask evidence to a nonblocking readback. When a separate name pass is available, the summary includes a second word per block with a one-bit change mask for each pixel. The full artwork stays on the GPU. The headset receives the isolated texture and matching layout together.
3. [HudQuads](../src/HudQuads.cpp) observes up to 192 six-index UI draws. It checks the viewport, projection, geometry, texture formats and constant buffers. Text, decorations and masked health fills use different vertex layouts. A fill fraction precedes the range in the masked layout. The conversion from the depth comparison and its allowance to axial metres is empirical.
4. The add-on copies the target at the start and end of the name pass and supports one continuation. It can also copy up to twelve 256 × 256 pages of GW2's lettering into a private texture. The observer copies data during game draws. It leaves the game's shader bindings alone. At the end of the UI pass a single comparison recovers the native lettering, outlines, and health bars. Recognized text can use its own glyphs where two names crossed on the monitor. For a word that GW2 printed at least in part, the artwork supplies the shape of each letter. Where the eye has reliable scene depth, only that eye decides which parts a nearer object covers. This keeps a leaf that blocked the desktop camera from cutting a second hole through a name elsewhere in VR. Where depth or lettering is missing, the original print limits what can appear. Words completely hidden on the desktop stay hidden by default. The add-on restores the compute shader bindings it changed, leaving the graphics pipeline available to draw the next minimap.
5. [HudLabels](../src/HudLabels.cpp) assembles adjacent damage digits and a possible impact marker with the same animation origin. They share one placement and render above names. Their distance comes from nearby character surfaces and visible native plates. Overlapping hits can share a projection so their shared pixels stay together. For other text the add-on groups strokes and outlines, protects panel regions and looks below the word for depth evidence.
6. A rising number can briefly reuse a measured distance if its new ink matches the previous position projected into the new camera. Predictions expire 260 ms after the last direct measurement. Missing ink cannot keep a label alive. Labels and controls share one lifetime. A frame must finish decoding within 180 ms. A valid late decode has up to 140 ms from decode to reach the eyes, with a hard maximum age of 320 ms. A world change invalidates the pair.
7. [DrawCamera](../src/DrawCamera.h) associates the camera with the original world draw. GW2's reported view can be ahead of or behind the view in that draw. A validated fit from pose or scene geometry can supply one correction for labels, fast particles and short effects from that exact frame. Consumers use the reported view if the correction is missing or late. Neither eye waits for the fit.
8. [HudTrack](../src/HudTrack.h) gives the name, health bar and details one contact in the world. It uses several camera positions to estimate the height between the game's visibility test and the printed name. Small scatter around a point is averaged. Consistent travel reduces the averaging so a running target can move freely. A gap longer than 105 ms, a reset or an ambiguous match starts a fresh measurement. Separate captures can have the same Windows tick. The tracker orders them by frame sequence and measures time with a high-resolution clock. Adding or removing a bar below a name preserves the existing anchor. The headset pose is never filtered.
9. [HudDraw](../src/HudDraw.cpp) projects each plate as a rectangle in the world facing the midpoint of the eyes. The vertical axis comes from the game world so the ends of a long bar stay upright when you tilt your head. It can leave a clickable button intact where a name crosses it on the desktop. Words found only in the final image still need to be cut out of the panel. Thin strokes are filtered when they occupy less than one eye pixel. A closer name has more binocular disparity. World labels stay separate from the seated interface. A bar stays whole under names, and the letters that crossed it on the desktop are taken off again where a single name did. Where the bar was painted over that name and under its own, the few rows they share are left out. Each eye compares names, bars and their art with its own depth by the game's rule, at the point on the body GW2 tests. Water and glass do not count, because the depth GW2 tests against has the bed of a river and not its surface. Damage numbers, bubbles and prompts have no such test. The lab control *Names behind scenery* can compare the desktop mask alone, both masks, each eye with all submitted words, or each eye with just the words GW2 printed.
10. [HudPlacement](../src/HudPlacement.h) maps windows, the skill bar and experience bar onto one sheet. Drawing and mouse targeting use the same placement. The default surface is part of a sphere centered behind the viewer. Each row follows a line of constant latitude, keeping the outer columns full height while preserving local icon proportions. The lower center stays at the selected angle when you resize or flatten the sheet.
11. [GoldRay](../src/GoldRay.hlsli) draws [the original faceted wedge](../src/Wedge.hlsli) and the beam. The wedge tip moves on an 8.2% scale copy of the sheet centered 76 cm forward and 34 cm below the midpoint of the eyes. On unusually large or flat layouts the whole copy scales down to keep the tip within 31 cm of its center. Both eyes use one origin, calculated from the mouse position before any world targeting correction. The ring marks the game pixel on a control or the estimated contact in the world. The wedge points toward it and the beam fades before reaching it. [PointerHand](../src/PointerHand.h) keeps the registered physical hand independent of camera restores. See [the click and reach tests](Release5017.md) and [ground targeting](Release5018.md) for keyboard casting, independent right grip and movement between renders.

The shipping HUD keeps the images in memory. The Nexus log reports counts for the first observed combat digits and for normal coverage updates. The counts include how often a matching camera was available when the labels were collected and how often it differed from the reported camera. It does not record text, coordinates or HUD screenshots. On a capture failure or before the game device is released, the add-on checks for a Direct3D removal code. That check requires a callback to run while the device is still available.

### Looking through foliage

In True VR Mode, if the game shows part of a name and supplies the artwork, each eye tests which letters it can see. A leaf can hide the name in one eye and leave it visible in the other. Where eye depth is missing, the headset uses the portion visible in the game image. A name completely hidden by the game stays hidden. See [the foliage tests](LeafOcclusion.md) for measurements and limits.

## Limits to check during play

* The correction needs enough geometry with a consistent camera. Some frames and effects lack this information. Labels can still move on first sight, when the game rearranges them or when the tracker has to start over.
* The distance in the game draw is a rendering input. It can differ from the surface of the subject. If it is unavailable, a nearby player can supply the wrong depth for a distant name, especially in a crowd. No entity list or combat log is required.
* Composite titles, levels, marks and health bars depend on which draws carry range data. Separate effects or controls may stay on the desk. The game can cull a label or clip it to its own viewport before the pass. No missing pixels are invented.
* Very small text, gaps in the actor mask, headings, icons, text over open sky and labels inside panel regions can remain flat. Rapid changes in visibility can cause a number to drop out. The headset cannot recover text that GW2 never drew.
* Two labels can still overlap in your view, especially at larger scales. Glyphs with an unsupported layout or a full texture page budget fall back to the composite image. In that case an overlapping name can still take part of a letter with it. Color and translucency over complex backgrounds are estimates.
* Unusual UI scales or layouts may split a panel. Large changes to most of the image, including some full-screen windows, suppress the overlay so the desktop world cannot cover the immersive view. Use the full game screen for those windows.
* Check the lower bar with your own zoom, sitting height and headset. The default leaves space for the character in the recorded third-person views. An extreme camera angle, a mount or a narrow field of view can change the clearance.

## Automated checks

`CastPublication` replaces or withdraws a submitted ring at the instant
the key handler has resolved it, in Fixed and Orbit. Check the first
hover, retained contact and new-camera hover 310 ms later. `ShortRightGrip`
crosses the movement and time boundaries under two gains while strafing.
`ActionAim` includes three surface slopes, an offscreen correction, sky
and a change of tracking or map during a cast. `RightClick` checks ordinary
clicks and the counters for turns within the normal tap allowance.
These checks exercise the input delivered to a test receiver. To verify
gameplay, observe where the skill first appears in the world.

The [Depth Mode pointer test](../tests/TheaterRayTests.cpp) renders targets through the world shader and measures the gold ring against the resulting pixels in both eyes. It checks near and far surfaces, a smaller depth texture, head pose, lens asymmetry, curvature, screen and world scale, missing depth, HUD coverage, and fallback menus. The [session test](../tests/PaneSessionTests.cpp) holds a single pixel through a dialog, its dismissal, a desktop fallback and a skill bar. These are synthetic checks. Confirm actual target selection in a physical headset separately.

With the [Windows build](../README.md#build-the-headset-add-on) configured, run the following in PowerShell.

```powershell
cmake --build build --config Release --target HudTests LitStereoTests TheaterRayTests PaneSessionTests UxTests MenuShots BridgeTests MouseHandoffTests EyeResolutionTests RegistrationTests DrawBatchTests
ctest --test-dir build -C Release -R "^(HudHardware|HudSoftware|HudRaySoftware|TheaterRayHardware|TheaterRaySoftware|PaneSession|Ux|MenuShots|Bridge|MouseHandoff|EyeResolution|Registration|DrawBatch)$" --output-on-failure
```

The [pointer sweep](../tests/HudSweep.inl) checks the rendered marker, beam origin and contact in both eyes as the mouse crosses the former skill bar boundary. The hardware and WARP tests generate a world, labels, skills and a crossing dialog on Direct3D 11. They check layer isolation, transparency, near and far stereo disparity, vertical agreement, head movement, world scale, rising numbers and expiry. Additional tests cover reused constant buffers, clipped quads, overlapping names, hidden labels, invalid ranges, changing UI scale and a nearby character unrelated to a name. The bridge checks transmission with the cursor visible and hidden. The mouse test moves the observer between hover and press, including a client size that differs from the artwork.

A controlled test swept yaw, pitch, camera distance, lateral position and field of view over a fixed point. For the 224 measured samples, the root mean square distance from the correct position fell from 0.421 to 0.083 desktop pixels. This measures rounding in the source image. It does not measure headset tracking latency. A separate GPU test put an opaque control over a synthetic name, title, level marker and two-tone health bar. All four pieces stayed together, the control kept its hit area and an invisible draw stayed invisible.

A local replay used one 2560 × 1440 gameplay frame and the inputs to its 254 UI draws. Thirteen matched the observed range layout. Eleven had visible text and were placed at depth, including a pair with overlapping rectangles. Two left no visible pixels and were omitted. For ten with a character mask below the text, the median absolute difference between the inferred range and nearby surface depth was 0.28 m. This comparison measures agreement with visible surfaces in one frame. It cannot identify an actor or guarantee placement in other scenes.

In a separate local replay, controlled text was placed above the character in two recorded scenes. The estimated distances were 16.19 m and 14.87 m. Samples on the head measured 16.14 m and 14.84 m, while the background behind the text was 29.96 m and 35.64 m away. In the image-only path, some digits near permanent corner controls stayed flat. These checks leave live combat accuracy and headset comfort open for playtesting.

The contact tests include a zero-offset reference, different projected heights, texture-coordinate changes and a sideways orbit immediately after the first height estimate. A thin alternating stroke at half scale is checked at 16 subpixel positions. A combat test puts two names, a depth-rejected draw, a two-part bar and a three-digit hit in the same region. It exercises both render-only and shader-readable targets and checks that the native render target and shader inputs remain bound. A pipeline statistics query checks for zero compute invocations during the simulated game draws. A capacity test fills the 192nd slot with the widest sprite and submits extra draws.

A local combat replay used six camera poses. Two of them also had per-draw pixel changes for the central area. Versions 0.9.50.4 and 0.9.50.5 associated all 30 visible fills with text and grouped all 36 digits into 12 hits in those samples. The two other submitted fills were narrower than half a pixel and changed no pixels. The recordings cover only part of the game image. They do not establish live stability or headset comfort.

For 0.9.50.5 a local test repeated six recorded golem views forward and back over 60 updates at simulated intervals. It projected 17 contacts into both eyes at six fixed reference views, measuring how much each wandered about its mean. With 40 ms between updates, RMS movement across the first six observations fell from 2.21 to 1.22 eye pixels. Across the last 20 it fell from 2.31 to 0.35. The largest individual error in the first six was still 7.13 pixels. This replay isolates the tracker. It uses a 2480-pixel eye width, horizontal half-angle tangent of 1.19 and 64 mm eye separation. It does not include compositor timing.

The registration test deliberately gives some animated effects a different camera from their geometry. Across 960 synthetic eye samples the RMS error for the test glow fell from 11.10 to 0.001 pixels. The particle test also checks a late correction against a fresh draw in both eyes. The HUD test tracks off-center points on a plate through tilt and rotation. In 48 samples the maximum error was 0.44 pixels or less. These tests exercise specific rendering paths. Other shaders can still have separate sources of motion.
