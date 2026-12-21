# GW2 VR · Steam Frame

Run GW2 on the Windows PC with Nexus, Good Render and **GW2VRLab.dll**. The Frame receives the two eye views over SteamVR. Keep your mouse and keyboard connected to the PC.

## Connect to the running game

1. Wake the Frame and open its VR dashboard. In the **Steam menu**, choose your PC by name. This starts a direct SteamVR session on that PC. On dashboards that offer it, use the **goggles icon → Advanced → Stream without game**. Wait until SteamVR shows the headset connected. [Valve’s direct connection instructions](https://partner.steamgames.com/doc/steamhardware/steamframe/setup) and [the alternate menu reported by Frame owners](https://www.reddit.com/r/SteamFrame/comments/1x2mnl5/assetto_corsa_steam_frame/).
2. If GW2 is already open with both add-ons loaded, return to that window. Otherwise launch the PC copy through Steam and enter the world.
3. Dismiss the SteamVR dashboard and bring GW2 to the foreground on your PC. Face your keyboard. Press **Ctrl+Alt+V** and choose **True VR Mode**. Choose **Fixed Mode** to stay behind your character or **Orbit mode** to follow GW2’s own camera. Scroll to zoom. In Fixed Mode the height adjusts automatically. **Depth Mode** puts the game and HUD on a stationary screen. The desktop game can remain visible while the first stereo pair is prepared. Press **Ctrl+Alt+C** to recenter if needed.

## Choose the eye image size

In **Ctrl+Alt+V → Settings → Eye resolution**, choose **42% (lighter)** or **50%** to reduce shading and image processing. True VR Mode defaults to 65%. If you change it, the next VR start uses your saved choice. The number scales both dimensions of the runtime recommendation. For example, a recommendation of 3,036 × 3,036 becomes 1,973 × 1,973 at 65% or 1,275 × 1,275 at 42%. The panel resolution and the field of view stay the same. Smaller images can look softer. When VR is running the menu shows the actual per-eye size.

## If the headset won’t start

- **PC missing from the menu** · Check that the PC and headset are signed into Steam, on the same network and paired. With the included adapter, open **Settings → Remote Play → Wireless Streaming Adapter**. A steady white light indicates pairing is ready. Valve allows up to 90 seconds for the first connection. [Wireless adapter troubleshooting](https://help.steampowered.com/en/faqs/view/5409-A07D-2566-290C)
- **Only a desktop window** · Streaming GW2 from its library page can give you a flat picture even while SteamVR is closed on the PC. Start a direct connection as above. Once Windows SteamVR shows a connected headset, return to the game and select True VR Mode. If the existing game stream blocks a direct connection, start SteamVR first on the next launch.
- **Start OpenXR (OpenXR -2)** · The runtime did not create an instance. This error has several causes. Check the active SteamVR connection first. A working wireless adapter alone does not establish a VR session. If the PC’s Steam logs show `WirelessHmdNotConnected` for `Gw2-64`, connect from the Frame and retry True VR Mode.
- **Headset unavailable** · Check that Windows SteamVR shows a connected headset. If you switched from another provider, inspect **SteamVR Settings → OpenXR**. Choosing SteamVR as the active OpenXR runtime here also affects other OpenXR apps on the PC. Retry True VR Mode after a change. If the old runtime is still in use, restart GW2 with the Frame connected.

## Quick visual check

Open and close the full map. It should stay on a stationary panel, followed by a return to stereo. Travel to another zone and allow time for the new scene to load. In a quiet spot, look up at the sky, then lean sideways while looking at a reflection near a bank. The reflection should change with your viewpoint. Gaps remain possible where the game has supplied no surface behind an object.

For controls, switching modes and the optional independent strafe setting, see [Turning at your desk](Desk.md).
