# GW2 VR · Steam Frame

Run GW2 on the Windows PC with Nexus, Good Render and **GW2VRLab.dll**. The Frame receives the two eye views over SteamVR. Keep your mouse and keyboard connected to the PC.

## Connect to the running game

1. Wake the Frame and open its VR dashboard. In the **Steam menu**, choose your PC by name. This starts a direct SteamVR session on that PC. On dashboards that offer it, use the **goggles icon → Advanced → Stream without game**. Wait until SteamVR shows the headset connected. [Valve’s direct connection instructions](https://partner.steamgames.com/doc/steamhardware/steamframe/setup) and [the alternate menu reported by Frame owners](https://www.reddit.com/r/SteamFrame/comments/1x2mnl5/assetto_corsa_steam_frame/).
2. If GW2 is already open with both add-ons loaded, return to that window. Otherwise launch the PC copy through Steam and enter the world.
3. Dismiss the SteamVR dashboard and bring GW2 to the foreground on your PC. Face your keyboard. Press **Ctrl+Alt+V** and choose **True VR Mode**. Choose **Fixed Mode** to stay behind your character or **Orbit mode** to follow GW2’s own camera. Scroll to zoom. In Fixed Mode the height adjusts automatically. **Depth Mode** puts the game and HUD on a stationary screen. The desktop game can remain visible while the first stereo pair is prepared. Press **Ctrl+Alt+C** to recenter if needed.

## Place the interface

Look down for health and skills. If the bar sits too low, decrease **Skill bar angle** in **Ctrl+Alt+V → Settings → True VR interface**. Use **HUD size** to resize the panels independently of the world. See [HUD and labels](Interface.md) for how nameplates and damage numbers are positioned.

## Choose the eye image size

Open **Ctrl+Alt+V → Settings → Eye resolution**. **Now** shows the actual projection size per eye while the headset is displaying stereo. **OpenXR 100%** is the size your runtime recommends for this session.

* **Scale** adjusts each dimension from 50% to 200% in steps of 5%. True VR Mode starts at 65% on a fresh install. Existing preferences, including 42%, still load.
* **Custom** takes one number from 256 to 8,192. For example, enter **2160** for a 2,160 × 2,160 image per eye. The exact pixel choice persists when the headset reconnects.
* **Apply resolution** commits the preview. Enter also commits a valid custom size. **Cancel** discards your edit. You can change sizes without restarting the game or VR. If the runtime sets a smaller maximum, the menu shows the limit. If a new pair cannot be allocated during play, the previous pair stays active. Pick a smaller size.

Steam Frame has [2,160 × 2,160 physical pixels per eye](https://store.steampowered.com/hardware/steamframe). The [recommended render size](https://github.com/ValveSoftware/openvr/wiki/IVRSystem%3A%3AGetRecommendedRenderTargetSize) accounts for the field of view and lens distortion. Your recommendation can change with the headset or runtime configuration. For a 3,036 × 3,036 recommendation the following sizes apply before limits.

| Choice | Pixels per eye |
| --- | --- |
| 50% | 1,518 × 1,518 |
| 60% | 1,821 × 1,821 |
| 65% | 1,973 × 1,973 |
| 70% | 2,125 × 2,125 |
| Custom 2160 | 2,160 × 2,160 |
| 100% | 3,036 × 3,036 |
| 200% | 6,072 × 6,072 |

**Adapt world resolution to GPU load** runs in True VR Mode. If both eyes repeatedly miss the GPU time budget, the renderer draws the 3D world at a smaller size and restores detail in steps once it sees consistent headroom. **World** and **Interface** show the two sizes in use. The HUD, nameplates and gold pointer still draw at your selected eye size. Turn the checkbox off to keep the selected size for the world too.

For a 3,036 × 3,036 recommendation at 60%, the world can step down to 1,275 × 1,275 per eye while the interface stays at 1,821 × 1,821. This trades some fine detail in the distance for lower GPU work. The setting does not change GW2's desktop resolution, SteamVR settings or the headset's refresh rate.

Going from 100% to 200% quadruples pixel count. Changing eye size does not change the field of view or the resolution of the desktop source. Start from a comfortable setting and check smoothness while turning before raising it.

## If the headset won’t start

- **PC missing from the menu** · Check that the PC and headset are signed into Steam, on the same network and paired. With the included adapter, open **Settings → Remote Play → Wireless Streaming Adapter**. A steady white light indicates pairing is ready. Valve allows up to 90 seconds for the first connection. [Wireless adapter troubleshooting](https://help.steampowered.com/en/faqs/view/5409-A07D-2566-290C)
- **Only a desktop window** · Streaming GW2 from its library page can give you a flat picture even while SteamVR is closed on the PC. Start a direct connection as above. Once Windows SteamVR shows a connected headset, return to the game and select True VR Mode. If the existing game stream blocks a direct connection, start SteamVR first on the next launch.
- **Start OpenXR (OpenXR -2)** · The runtime did not create an instance. This error has several causes. Check the active SteamVR connection first. A working wireless adapter alone does not establish a VR session. If the PC’s Steam logs show `WirelessHmdNotConnected` for `Gw2-64`, connect from the Frame and retry True VR Mode.
- **Headset unavailable** · Check that Windows SteamVR shows a connected headset. If you switched from another provider, inspect **SteamVR Settings → OpenXR**. Choosing SteamVR as the active OpenXR runtime here also affects other OpenXR apps on the PC. Retry True VR Mode after a change. If the old runtime is still in use, restart GW2 with the Frame connected.

## Quick visual check

Open and close the full map. It should appear on the curved HUD sheet with the last scene dimmed behind it, and return to stereo without a flat screen. Travel to another zone and allow time for the new scene to load. In a quiet spot, look up at the sky, then lean sideways while looking at a reflection near a bank. The reflection should change with your viewpoint. Gaps remain possible where the game has supplied no surface behind an object.

For controls, switching modes and the optional independent strafe setting, see [Turning at your desk](Desk.md).

## Compare two sizes after playing

Use the same camera mode and route at each size. Spend at least 30 seconds moving and turning at each setting. With Python installed, run the following from the source directory. The SteamVR log arguments are optional.

```powershell
$steam = "${env:ProgramFiles(x86)}\Steam"
$nexus = "$steam\steamapps\common\Guild Wars 2\addons\Nexus\Nexus.log"
python tools/MeasurePacing.py $nexus --compositor "$steam\logs\vrcompositor.txt" --server "$steam\logs\vrserver.txt"
```

The report groups completed five-second intervals by actual per-eye size. It lists stereo submissions, new world scenes, scene age and sampled GPU time. The headset can receive several new views of one world scene, with character animation updated separately. These rates cannot measure how many frames the headset displayed. A window spanning a size change goes under `transition_or_unknown`.

Add `--windows` for individual timings. The optional SteamVR comparison counts compositor timeouts and stream resets near those windows. Reports can arrive a game frame late, so overlap alone cannot establish a cause. Check `windows_in_steamvr_log_span` for partial logs. A null event count means there was no overlapping log data. The script reads local logs and outputs numbers and times only.
