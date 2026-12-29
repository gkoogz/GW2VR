# True VR Mode after map travel

## Character select, maps and travel in 0.9.51.24

Keep **3D pointer with golden beam** enabled to use the same pointer from character select to the world. The beam can reach [other windows](Windows.md) even while the game is loading. The game still owns the buttons and decides when they accept input.

* **Character select** renders the selected character separately for each eye when GW2 provides a supported model pass. Lean a little to see the armor move against the body. The controls and row of portraits sit about 18.4 cm in front of the preview's reference plane. Three bands of scenery recede about 10, 20 and 29 cm behind it. The edge fades into a soft surround made from the current painting. The surround leaves the character, menu and account information out of the background. Random follows the painting the game chooses.
* **Loading** brings the lettering, icons and spinner about 14.2 cm forward. GW2 supplies the animation, so the spinner may pause when the game stops sending updates.
* **World map** keeps location marks and labels close to the terrain, about 4.8 cm above it. The controls painted after the map sit about 15.6 cm above the terrain. Drag and zoom the map as usual.

These offsets are measured at the center of the panel. They taper when you bring the panel closer than 1.45 m. The layers share the same sightline from the center of your seat. If you lean, the layers move slightly against each other. Recenter with **Ctrl+Alt+C** if you change seats.

### Arriving in True VR Mode

When the renderer recognizes the loading painting, it keeps the latest copy in the headset while the first playable stereo view warms up. The flat view of the destination on the monitor stays off the panel. The game keeps running during this interval. The panel fades away over about 220 ms once both eyes are ready. Closing the map now waits for a fresh stereo view before starting one fade. A cached view can disappear during the map animation, which used to make the map flash back into view. If you switched into True VR Mode while the map was open, preparing the world can take a few seconds.

If the headset stays on the painting while the game is playable on the monitor, switching to **Depth Mode** or stopping VR releases it. A confirmed painting can wait longer than 20 seconds on a slow load. When only the game's loading flag is available, the hold still has a 20-second limit after arrival. A missed painting, an unsupported render path or entering VR after the load can leave a plain game panel. The add-on cannot reconstruct a loading image it never received.

### How the layers work

[PanelCapture](../src/PanelCapture.h) takes GPU copies between the game's drawing passes. It recognizes the order of the painting, character, map and UI draws on full-size targets. It checks which texture feeds the next pass. It does not need a list of waypoint icons or a copy of each backdrop. The character menu uses groups of painted cards, so particles in a group move together.

[PortraitStereo](../src/PortraitStereo.cpp) uses the preview's depth prepass to estimate a common convergence plane near the torso. It draws the animated triangles again for each eye with the live material and separate depth buffers. The [eye positions](../src/PortraitView.h) come from a tracked pair in seated coordinates. The model and its lighting use a 1.4× multiplier for stereo shift and lean parallax. This reduces both by 30% from 2.0× while keeping the torso centered. The painting and controls retain their 2.0× layer separation. The gameplay stereo setting is independent of the preview.

The renderer limits the common lean to 14.5 cm before applying the multiplier. Larger movement still moves the viewer relative to the menu. The painting and its particles keep their own camera. Text and controls come from the difference between the game's finished image and its matching image before UI.

[PortraitLighting](../src/PortraitLighting.cpp) draws the surface response, depth resolve and light for each eye while the corresponding GW2 inputs are bound. Materials that read the resulting light texture get the matching eye's copy. The link is the resource GW2 actually sampled, independent of character, outfit and texture slot. Moving just the final mesh left the center camera's shading across the eyes, beard and clothing.

The surface pass begins before the model depth can be measured. The first lit frame can use the layered preview. On the next matching frame a single focal distance on the GPU sets the lens for both passes. Both use the current pose and current animation. A different opening batch, missing frame, change of dimensions or new device invalidates that calibration. The eyes reuse their private color and depth targets after lighting. No game geometry, animation buffers or previous character image cross the frame boundary.

The stereo pass leaves out the original camera's final edge smoothing and glow. Applying that image to the two shifted silhouettes can leave a second outline. A missing depth pass or unsupported material leaves the ordinary layered preview available. Both eyes change together. The preview keeps no previous character mesh, and its extra render targets are released when the game enters the world.

The game sends complete layers together with the final image from the same frame. [PanelSurface](../src/PanelSurface.h) places them. [CurvedScreen](../src/CurvedScreen.cpp) finds the point on each layer seen by each eye and uses the image underneath to fill the area a raised label reveals. The panel still works if a layer is missing. Unsupported draw orders, multisampled targets and layers that exceed the allocation limits use one surface. Normal play keeps these copies on the GPU. The shipping build does not save screen images.

[TravelScreen](../src/TravelScreen.h) distinguishes a confirmed painting from a brief loss of the world signal. It waits for the first refresh and two consecutive usable stereo frames. Requested lighting gets up to another 500 ms after the first pair. [VrStage](../src/VrStage.h) controls the fade and keeps closing map frames from overwriting the last complete map with the arriving flat scene.

For the developer workflow, see [checking map travel](RecordingStorage.md#checking-character-select-loading-and-map-travel).

## Earlier behavior in 0.9.49.20

While travelling, the headset shows GW2’s own loading image against black. When the desktop enters the game, the panel holds its last loading image. The character may already be in the world during this interval. The add-on neither pauses the game nor moves the character. The full world map remains interactive.

The game thread labels the color image as loading, world map or ordinary. The headset thread keeps using the last released loading image at its original aspect ratio while accepting new gameplay frames. No map art is bundled or saved to disk by this feature. An isolated missed gameplay signal is insufficient to freeze the image. Once the camera settles, the first refresh must work and two successive frames must render both eyes. This avoids a brief switch to stereo during a failed calibration.

- With solid surfaces and effects enabled, the early scene may still lack the extra lighting pass. The panel waits up to 500 ms from the first usable refreshed pair for the effects to reach both eyes. This wait ends as soon as the pass is ready.
- A world map, a manual choice of **Depth Mode** or stopping VR cancels the hold. Direct transfers without a recognized loading image can still show the game panel.
- A 20-second limit after gameplay resumes prevents a failed rebuild from hiding the game indefinitely. A bridge gap during the loading screen does not start the countdown.
- A steady lens still needs 350 ms. After multiple lens changes the quiet period is 700 ms with the same overall limit. This only affects initial calibration and retries.
- In an established True VR view, a late scene can still be drawn for both eyes at new head poses. The scene must belong to the current world, have arrived within the last second and have been captured less than two seconds ago. The additional time never authorizes camera steering or cursor targeting. A map change or loss of the world clears this allowance.

The older terms Geometry and Live Depth below correspond to True VR Mode and Depth Mode.

## What changed in 0.9.48

Geometry stays selected through loading. The world map and loading screens use the fixed panel. The renderer retires the old view when the map, shard or instance changes. When a usable world returns, Geometry measures that view and submits a fresh pair. Selecting **Live Depth** or stopping VR cancels automatic recovery.

The game can change the camera during arrival. A successful calibration of the first view can miss every draw on the next view. In one earlier session the first fit accepted 500 draws. The next two refreshes each accepted zero. Those counts established the failure, but the earlier log did not record which camera properties changed.

The new version checks viewport dimensions, lens and far range. Walking or looking around does not reset the wait. The usual settling period is 350 ms. A changing projection can delay a first attempt for up to another 1.5 seconds of *continuous valid* world data. A delayed survey still validates the actual draw inputs.

After one empty refresh, the renderer tries the frame again. If another valid read has no matching surfaces, it retires the fit, waits, and measures the current world again. Retry delays increase from 0.7 to 1.4 to 2.8 seconds. The lens can settle during that delay. Two usable captures return the delay to normal. Empty views keep the selected effect settings. A graphics error or timeout still has a bounded recovery path.

Calibration builds the depth fit from the centre projection. It no longer renders two additional diagnostic eyes or keeps a second expanded copy of every triangle during live fitting. The native stereo renderer still submits both eyes. The diagnostic path remains available for side-by-side transform checks.

## Headset control

The [MumbleLink state flags](https://wiki.guildwars2.com/wiki/API%3AMumbleLink) distinguish the world map, focus, competitive status, text entry and combat. The old focus test also rejected competitive status. The new check lets the player's headset control the view in a focused world, including the lobby. Chat, an open map, menus and loss of game focus still suspend input. The separate diagnostic camera calibration remains restricted to unmounted PvE outside combat.

The desktop camera still controls the set of surfaces GW2 submits. Head movement can outrun a new game frame, particularly with a slow scene update rate. A valid stereo pair cannot guarantee that the game supplied every surface. The Nexus log includes the sampled map and UI flags with the camera status when available. The update does not read or log chat contents.

## Wheel zoom

Select **True VR Mode → Fixed Mode**. Scroll over the game world to change the distance. The camera height follows the distance automatically. **Orbit mode** uses the full GW2 camera path.

Fixed Mode starts from the measured third-person camera on entry to a new instance. A vertical wheel event opens a short measurement window. GW2 still receives the scroll. Two matching changes in direction confirm the new distance, with pitch and shoulder offset removed. The add-on uses that absolute distance to position both eyes. The view eases to the new distance without changing lens angles or slowing down head rotation.

Chat, the map and a background window suspend measurement and keep the last confirmed distance. A wheel event delivered to the foreground game while its focus flag is still catching up can wait up to 150 ms. A wall can shorten the measured orbit during a scroll. If that happens, move clear and scroll again. Previous slider values remain in the settings file for compatibility only.

## Scenery during travel

A new capture sequence clears the [scenery catalog](Scenery.md). A gap of more than 400 ms between captures also breaks recognition. The system needs fresh observations before it can reuse a stationary object outside the new view. It does not save objects to disk.

## Resolution and resources

**Eye resolution** uses either a percentage of the OpenXR recommendation or a fixed square size. Resize both eyes with **Apply resolution**. A loading image has its own dimensions. The selected resolution takes effect on the next stereo pair. See [Steam Frame setup](SteamFrame.md#choose-the-eye-image-size).

Every ten seconds during VR capture the local Nexus log includes [process memory](https://learn.microsoft.com/en-us/windows/win32/api/psapi/ns-psapi-process_memory_counters_ex), handles, system commit and [adapter usage and budget](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_4/ns-dxgi1_4-dxgi_query_video_memory_info) for the game process. The game and its loaded add-ons share those numbers. Values of −1 mean unavailable. The log contains no temperature or power measurements.

The accompanying **XR totals** line counts successful OpenXR submissions with at least one layer, two-eye projection pairs and the combined pixels in their image rectangles. It excludes map and loading panels from the last two counters. The counters start over with each VR session. For a rate, subtract consecutive totals and divide by elapsed seconds from the millisecond timestamps. A fresh head pose can reuse an earlier scene. The runtime can also reproject after submission. These counters measure the work sent to OpenXR, independent of which headset is connected.

## Verification

Use the Release build with testing enabled. Run the following commands from its build directory on Windows.

```powershell
ctest -C Release -L '^offline-vr$' -j 1 --output-on-failure
ctest -C Release -R '^(LabHost|LabRetry|LabLightStart)$' -j 1 --output-on-failure
.\Release\WorldTransitionTests.exe --warp --soak
.\Release\WorldTransitionTests.exe --warp --idle
```

The last two runs use the software adapter, a synthetic scene and a simulated headset. They cover 40 changes of instance and 8,500 stationary captures. The short suite checks paired output, animated arrivals, incompatible refreshes, held strafing, controls and focus. These tests exercise runtime code without establishing actual headset comfort, full map coverage or PC stability.
