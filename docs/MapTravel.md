# Geometry after map travel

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

**Settings → Camera position → Custom distance** uses the existing height and distance values. **Follow mouse wheel zoom** starts enabled. Turn it off to restore the fixed seat.

The add-on observes a vertical wheel event without consuming it. It compares GW2's orbit before and after the event, compensating for pitch and shoulder offset. A wheel event alone cannot move the seat. Both eyes use the same smoothed ratio. The observer moves toward or away from the character without changing the headset's rotation, eye separation or zooming the lens. It stays at least one metre behind the character and can move up to 24 metres back and 15 metres high.

The map and chat suspend measurement. A new instance resets the relative zoom to your saved seat. Neither the transient zoom nor camera collisions overwrite your sliders. Native camera collision during a wheel gesture can still influence the measurement. **Steady zoom** samples the native orbit at level. **Exact GW2 position** follows the full game camera.

## Resolution and resources

**Eye resolution** scales each dimension of the OpenXR recommended eye image. Smaller values reduce detail. You can select **42% (lighter)** before starting a session. At a constant runtime recommendation, the ratio of eye pixels to the 65% preset is approximately (42/65)², or 42%. Total frame time depends on rendering, transfer, reprojection and streaming costs. See [Steam Frame setup](SteamFrame.md).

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
