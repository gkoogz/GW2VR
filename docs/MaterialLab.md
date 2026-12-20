# Material Lab · 0.9.33 experimental

**0.9.33** adds a centered stereo theater, a faceted [world pointer](Desk.md#camera-position-and-pointer), camera interpolation and per-eye water inputs. A desktop reflection still has limited coverage.

**0.9.32** adds a depth-aware [mouse pointer and wheel zoom](Desk.md#camera-position-and-pointer). The lighting pass now filters minified surfaces across their projected area and checks for raised water over a deeper bed. Selection outlines can follow the foreground through small gaps in a target. See [rendering review](RenderingReview.md) for the evidence and limitations.

**0.9.31** removes a source of duplicate reflections. The final colour pass takes its image from the current eye. The desktop supplies a shared colour correction without any object silhouettes. Native transparent surfaces use a depth test that also covers glass sitting on a frame. Keep effects on when testing this. Look past an emitter at the ground and then past glass at the sky. The effect should stay with the object as you lean. Strong local lighting and unsupported materials remain useful stress cases.

**0.9.30** improves Selection Outline, Bloom and sky lighting. To check the outline, click a nearby ally and move the pointer away. Check the edge of their head and shoulders in each eye. The ring on the ground can stay visible with Selection Outline off. If the game has stopped drawing the outline after changing settings, select the ally again before comparing. No additional VR control is required.

**0.9.29** fixes missing terrain and transparent objects after graphics changes. When many unfamiliar draws arrive together, automatic learning rechecks their geometry against GW2 depth. A large change can briefly delay the next scene update. The add-on retains more shader variants and vertex layouts within separate memory budgets. The renderer leaves your graphics settings alone.

**0.9.28** keeps the eye's own surface detail where the desktop sees a much shallower angle. This reduces projected outlines from foreground objects. Repeated compressed texture bindings share copies within each pass, leaving room for late draws at higher graphics settings. No controls or game graphics settings change.

**0.9.27** uses eye-specific geometry and material inputs for supported glass, refraction and soft particles. It retains the depth-based fallback for other transparent draws. See the [rendering review](RenderingReview.md) for the conditions and limits. No new setting is required.

**0.9.26** measures transparent surface depth on the XR device and uses one neutral lighting measurement across both eyes. Earlier assumptions about the placement of particles around the player and the distance to glass have been removed from the single-threaded path. See the [rendering review](RenderingReview.md) for supported draws, costs, validation and remaining errors.

## Earlier implementations

**0.9.25** addresses the second, head-dependent shadow in Geometry mode. When the desktop camera sees a character and an eye can see the ground behind them, the old compositor left a darker copy of the character on the ground. The new pass estimates the change in lighting from nearby points on the same surface in this frame. It applies that change to each eye's own texture. Directly visible shadows still come from the game. The estimate fades near the edges of the desktop view. Where there is no usable lighting evidence the original material remains.

The pass runs on the GPU with the separated pre-HUD scene in SDR. It needs one material copy and two half-float images at one eighth of the eye width and height. It reuses this storage between eyes, recomputes both images for every eye, and never reads the pixels back to the CPU. Pixels already recovered by the depth pass keep their own light. Unseen reflections, distant surfaces and the boundary of the desktop view can still change brightness during turns.

Outdoors, a tall wall can block the top of the monitor image. If the headset sees above the wall, the renderer uses the measured sky colour for clear upward rays. When the current frame supplies too little evidence, it can estimate the tint from recent upper sky directions. Those measurements expire after 12 seconds. The renderer blends across gaps in the recorded cloud coverage to avoid repeating foreground outlines. Clouds still require the game to have drawn those directions.

The renderer now samples sky from the frame taken before transparent surfaces. This keeps tinted foreground objects out of both the live sky and the cached view during a head turn. Where two close depth samples and their colour support a translucent edge, the renderer can move the edge off the ground and draw it in stereo. Translucent objects that never write depth can still be missing or appear too far away. A changing angle can reveal these limits.

After a brief loss of the Nexus gameplay signal, an established Geometry session now waits for an updated game camera and depth frame in the same map instance. Camera steering pauses during the gap. A changed instance or graphics device still ends the capture.

**0.9.24** narrows the height tolerance for water and checks neighbouring depths before transferring colour through foreground grass. Where a nearer object hides water, the eye can use an average of nearby visible water colours. Fine reflections in those areas remain approximate. The top of the painted sky now fades according to the cloud directions the game has supplied.

**Recheck a capture offline** · In the folder containing a developer audit, run `LitStereoTests.exe --recheck trial 2 8 10 15` with a new tag. This reads only the listed left-eye captures and writes new `*-recheck-trial.ppm` files. Compare with `*-recovered.ppm` from the same pose. The test uses the saved eye colour and depth, the game colour before the interface, the source depth and the original eye transform. Each pose starts with an empty sky cache. The test ends before the additive effect pass. An older capture without `*-clean.ppm` may still have particle light in its input. The test prints a warning for this case.

**0.9.23** replaces the single-threaded context swap that triggered a graphics driver error during live testing. GW2 only copies its own buffers. The OpenXR device separates local emitter light, checks visibility against opaque geometry, and transfers finished scene colour to matching eye surfaces. The avatar depth estimate is approximate. Water uses a horizontal plane near sea level, so waterfalls and high lakes can still need separate handling. The sky cache uses world directions and expires old samples. Unobserved directions can still show seams.

The log records capture paths 4 through 6 for single-threaded devices. Path 4 has no verified starting colour, so the difference is empty. Path 5 starts at an opaque callback with populated geometry. Path 6 starts at an observed blend. The reported sampled pixels describe the final contribution to the eyes. On these paths zero duplicated draws is expected.

**0.9.22** introduced level dragging on both mouse buttons with Shift held.

**0.9.21** gives right-drag priority over automatic camera motion. During a walking turn the Nexus log compares mouse-driven camera yaw to the change in desk heading and records any simultaneous headset commands. Geometry uses neutral material light for supported monitor-space buffers. Where the game supplies a separate depth for a blended effect, the color recovery pass excludes that effect from the background. Uncaptured effects can still be missing or displaced.

**0.9.20** starts headset steering automatically in Geometry and estimates camera sensitivity during a headset turn. The controller compares the measured camera motion with recent mouse deltas. It requires two consistent responses before adjusting either axis and discards the estimate at the next drag. Offline tests now include nine camera sensitivities with one to three frames of feedback delay. Real headset latency and camera smoothing can differ.

**0.9.17** gives indexed geometry priority. In a live 0.9.16 restart, the first effects capture reduced the number of fitted draws from 648 to one. With effects off a later run passed 1,800 captures. The new secondary pass skips depth-writing and unblended draws. After 32 opaque draws are staged, it can record up to 96 additional transparent draws on a separate D3D11 context. It excludes geometry already accepted for stereo effects. The depth layer cannot recover opaque reflections or every particle. See [Turning at your desk](Desk.md) for the new steering default.

**0.9.16** builds the fixed stereo shaders with the add-on. Geometry starts without the extra effects capture until the first few frames have been accepted. An empty refresh can retry once. A failed automatic session can restart once in recovery mode. See [Recover the geometry view](Desk.md#recover-true-vr-mode).

**0.9.15** adds level left-drag, adjustable distance from 1 to 16 m, height from 1 to 10 m, opt-in headset steering, a private depth layer for transparent surfaces and a directional sky cache. See [desk controls](Desk.md).

**0.9.12** automatically checks every depth pixel in the paired game frame during character-following Geometry. [Surface recovery](Coverage.md) describes the two-eye comparison, the coverage counter and the limits of a single camera.

**0.9.11** filters right-drag pitch on both the game’s relative input and its cursor recentering path. The latter uses a message filter on the game window thread. It leaves desktop cursor position, button states and wheel input alone. The Nexus log records the two filter counts and peak camera tilt change. See [checking pitch](Desk.md) for the test.

See [Turning at your desk](Desk.md) for automatic camera steering and **Restart geometry**.

**[Start with the Quest 3S guide](Quest.md)** for the one-button setup. Manual controls are under **Settings → Advanced geometry controls**.

**0.9.10** adds horizontal right-drag and adaptive texture detail under **Settings**. The default walking mode prioritizes new draws after a mount change and tests unfamiliar layouts at most once every three seconds otherwise. Each probe stages up to 16 draws and 6 MiB of geometry. If candidates are present, it copies the full depth texture for staging and takes up to 512 × 288 samples on the CPU. The older foreground pass projects a grid of up to 448 × 320 cells from the paired scene separately into each eye. These operations may affect frame time. See [desk controls](Desk.md) to compare with the previous behavior.

**Camera controls** · [Headset steering](Desk.md#aim-the-game-camera-with-your-head) starts automatically in character-following Geometry.

The [Ultra distance comparison](Culling.md) follows the [first Lion’s Arch walking test](LiveWalk.md). **Shadow scenery (experimental)** recovers some geometry outside the game camera. It starts off. The [earlier stationary sweep](Visibility.md) remains available. Full 360° coverage while walking is still an open problem.

**This is an experimental renderer.** Start in a quiet spot. Try the walking mode below on level ground, or use a frozen view to inspect materials. Automatic refresh is optional and can cause stuttering. The game keeps running. You can move your head independently of the game camera and see actual geometry shift between your eyes. Missing parts of the scene are black. Expect pauses while gathering data. Use the standard package for ordinary gameplay.

## Setup

1. Close GW2 and extract the Material Lab package outside the game. Use **GW2VRLab.dll** in the game's `addons` directory in place of **GW2VR.dll**. Keep the normal DLL elsewhere. The two share the same Nexus signature, preferences and shortcuts. Leave GW2VRSim.dll out. Leave Nexus's d3d11.dll in place.
2. Use [Good Render](https://raidcore.gg/gw2/addons/good-render) with Nexus. Start the PC OpenXR runtime and check the headset with **HeadsetCheck.exe**. Quit the check first. The [normal setup](../README.md#install-the-nexus-add-on) describes the runtime and add-on risks. This experimental DLL observes Direct3D draw and shader creation calls from startup. It needs an ordinary launch with the add-on enabled, because it can miss shader creation if loaded late. Hot loading is disabled.
3. Pick a quiet spot, keep the character stationary and use third person. Press **Ctrl+Alt+V**, choose **Live Depth** for the manual tests below and open **Settings → Advanced geometry controls**. Face forward and press **Ctrl+Alt+C**. Keep the settings panel on the monitor. It will disappear from the headset during the capture.
4. In **Material lab** click **Capture textured geometry**. Keep looking forward while the initial view is prepared. The panel shows the number of textured draws once the viewer takes over. Lean a little, look to the sides and return to center. Click **Return to live depth** to see the game as it is now. **View capture** revisits the same geometry.
5. Select **Eye color** on the monitor. **Inspect raw materials** renders the game’s supported color-pass shaders and a simplified diffuse shader for some other meshes. Some colors will differ from the monitor because final lighting and postprocessing are missing. **Scene lighting** borrows the game’s final world color where depth agrees. **Lighting + depth fill** also fills eligible holes and restores missing foreground objects when a closer surface in that frame passes the depth test. Use it for comparison with Solid surfaces. If the paired frame is missing, you see native materials. **Soften view edges** blends the lighting transition. When a view includes enough open sky, the add-on uses that sky color as a soft backdrop above the camera horizon. Turn it off to see the gaps without this estimate. The backdrop contains no extra buildings, terrain or clouds.
6. For an updated snapshot at the same angle, click **Refresh snapshot**. Keep the same camera angle, zoom, graphics settings and location. The refresh uses a conservative subset of previously calibrated shader programs, so some objects may disappear.

**Distant haze** applies a little measured sky color to distant surfaces outside the camera. It leaves nearby surfaces and missing geometry alone. It starts off for a direct view of unlit materials at the sides and rear.

**GPU transfers** lets you disable vertex or compressed texture sharing before the first capture. Both start enabled. The vertex path reserves about 240 MiB across both devices, up from 160 MiB. Each retained scene can also hold up to 48 MiB of streamed vertices. Extra vertex ranges use CPU staging when space permits. Texture sharing has separate memory costs. If GPU memory is tight or artifacts persist, restart the Lab and disable the affected transfer.

**Settings → Transparent surfaces and effects** starts on. It uses only depth-tested alpha and additive materials with a supported projection and pixel shader. Blended effects never contribute depth to camera calibration. The Nexus log reports candidates tested, draws staged and calls submitted in the second eye. These counts do not measure pixel coverage. World images, water and screen-dependent effects can still have differences between the two eyes.

## Walk without panning

1. Complete steps 1 through 3 above. In GW2 set **Shadows** to **High** and zoom the game camera out. Leave it facing a clear path. In the VR panel choose **Fixed world heading**.
2. In **Material Lab**, leave **Combine camera angles** off. Enable **Follow my character**. To reproduce the test, set **Behind character** to **2.8 m** and **Above character base** to **1.9 m**. This position has no collision detection.
3. Enable **Shadow scenery (experimental)**. To try the larger capture, check **Capture more distant geometry** before pressing **Start walking test**. It raises the geometry budget from 600,000 to 1.8 million triangles per shadow capture. It costs memory and can stall or take several seconds to refresh. It cannot extend the game’s camera range. For the published comparison both options were on and GW2 used Ultra shadows. **Start walking test** enables automatic capture, **Remember scenery as I move** and **Level horizon**, with a ceiling of 18 world captures per second.
4. Stand still until **Saved shadow views** shows at least one view. Initial calibration can take several seconds. If no view appears, check the GW2 shadow setting and try a broad outdoor scene. The renderer rejects uncertain matches. Keep the game camera still and look back with the headset before taking a short walk.
5. **Live Depth** pauses the experiment. Choose **Geometry** to resume. Disable **Shadow scenery (experimental)** to drop the extra geometry. Stop if the view stutters or feels uncomfortable. Return GW2 shadows to your preferred setting after testing.

The gray surfaces are reconstructed triangles. Some parts of the world are missing or stale. Turning your head updates the view of the latest geometry. The game supplies new geometry less frequently. **Saved shadow views** counts recent usable captures. A positive count still allows gaps.

Without a usable shadow view the Lab can replay earlier sightings. **Saved views** and **Extra draws** describe that history. **Move closer** is for the game-camera position with character following off. Start at zero and increase slowly. [Earlier measurements](Walking.md) cover this fallback.

## Check the viewing cone

After starting a walking test with **Follow my character**, look for **View inside GW2 cone**. Watch the 5 m and 100 m readings as you turn. A low 100 m reading with a high 5 m reading means the game camera can cover nearby scenery while missing distant landmarks. Objects within the cone can still be occluded or absent. [Headset free look](Tracking.md) includes setup, calibration and the Lion’s Arch results.

## Keep the world moving

Enable **Refresh automatically** and start the first capture manually. **Updates per second** caps new world captures between 1 and 30, starting at 6. This is a ceiling. Actual throughput depends on your scene and GPU. The headset can still redraw the latest geometry for new head poses between world updates. The monitor shows the age of the capture. If a pair grows stale the headset switches to the live depth path. The first calibration can take several seconds.

**Follow position between updates** starts off. It uses newer game camera positions to move both eyes together while the next geometry capture is in progress. Try it on a straight path. Turn it off if the character seems to move in small jumps. The character and other moving objects still animate at the geometry update rate.

**Remember scenery as I move** is optional when starting from **Refresh automatically**. It stores up to three native geometry captures and four earlier color and depth views for 12 seconds within 25 metres. Regular movement and turns can both add history. For a fixed viewpoint and several full geometry captures, use the separate mode below.

Start at a low rate and keep the game camera steady. Test gentle head turns and a small lean. Check the frame timing in your VR runtime. Use **Live Depth** to pause a walking capture and **Geometry** to resume. Use **Restart geometry** to rebuild the walking view. Missing surfaces, visible transitions, pauses and stale moving objects make this unsuitable for combat. Stop if the view becomes uncomfortable.

## Try multiple directions

Select **Combine camera angles** before the first capture. **Capture as I pan** starts enabled. Capture forward once. With your character stationary, right-drag horizontally and pause at least 35° from every saved view. Wait for the next capture to finish. If you prefer to pick each angle yourself, turn off automatic panning capture and click **Add this angle**. The scene remains anchored at the first camera. A useful trial is forward, right, behind, left, then the largest remaining gap. The camera may orbit your character as you pan. The add-on accounts for measured camera translation and rotation when it brings the draws into the original camera frame. It cannot recover every hidden surface. Moving objects can appear more than once.

For a four-angle test, hold still near 90°, 180° and 270° until each capture finishes. Keep zoom fixed. **Level horizon** starts on. This makes a level head turn follow the horizon even if the game camera looks down. After a near-opposite view, **Move closer** becomes available if the camera motion fits an orbit. Increase it gradually from zero. The 63% position used in our test moved the observer forward and slightly down. It can also reveal holes or put you inside a wall. There is no collision check.

Return to the first direction and wait for the final capture to finish. Choose one of the following options.

- **Walk with saved scenery** starts automatic walking capture at up to 18 updates per second. Stay at the starting camera until the first new pair is ready. If the camera has moved too far, return to the start and try again. The transition ends angle collection. Watch **Frozen views still in use** for the number of geometry views retained from the sweep. **Move closer** carries over up to 12 metres. Views older than two minutes at handoff are excluded. Saved geometry can drop immediately under memory pressure or age out after 12 seconds or 25 metres of camera travel from the start. One older rear lighting view can color matching depth. Finish the sweep promptly. See [the walking limits](Visibility.md).
- **Refresh front and keep other angles** stays stationary. This also ends angle collection. The front updates only near the original camera, within 10° and 3 metres. The latest complete panorama stays visible if an update fails or the camera pans away. **Updates per second** adjusts the requested rate. Only the front age resets on a successful update. Side and rear views stay frozen, including people.

Each angle gets a fresh depth calibration. Previous draws and new draws share one depth test per eye. Additional color and depth views can still contribute when the geometry budget fills. Lighting uses at most five views and 32 million source pixels. Geometry additions are rejected beyond 42 metres of camera displacement in this mode, on incompatible camera data, or if the combined buffer and texture payload would exceed 896 MiB. Front replacement uses the same limit. Temporary staging, shaders, targets, the game and runtime require additional memory. The combined view is limited to five captures and 4,800 calls. Stop VR, switch to Screen mode, or restart GW2 to leave the experiment. A map change, lost game feed or failed capture can end the run. Use **Restart geometry** to return to walking mode. Restart the game for another manual sweep.

## Verification and limits

The simulated-headset Steam test used the simulator DLL with the same native material renderer. It supplied actual game draws and ran the texture control, turns and fresh batches in [the earlier four-angle report](Orbit.md). The OpenXR Lab build passed separate offline checks for Nexus lifecycle and startup retry. Its rendering worker passed simulated-headset checks for stereo, head translation, toggling back to live projection, and combining two opposite views of synthetic panels. The tests also exercise stale frames, pause and recovery. The [walking test results](Walking.md) include two Steam walks without a manual camera sweep. The isolated Lab test also checks that moving the camera 13 cm between captures produces the same two eye images as the equivalent headset lean. A player confirmed stereo and camera turning on a Quest 3S in an earlier build. These synthetic tests cannot establish the behavior of the new rendering changes in Tyria.

The optional simulator recording switch writes final eye views for comparing L/R. The Lab and regular add-on have no recording feature. A previous experiment that drew on the game's immediate context caused a [graphics driver error](Live.md). The current path stages data and draws on a separate device. It still introduces hooks, extra memory traffic and possible stalls. Close GW2 and remove the lab DLL to revert. No texture packages, shader bytecode or scene captures are written to disk.
