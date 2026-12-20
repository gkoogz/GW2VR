# GW2 VR · Quest 3S first session

Open **Ctrl+Alt+V**. Select **True VR Mode** for third-person play. Select **Depth Mode** for the game camera with the HUD. Switch between them at any time. The other controls are under **Settings**. See [Turning at your desk](Desk.md) for recovery.

## Connect the headset to this PC

Use one PC connection. The headset must see the PC environment before you launch VR in GW2.

- **Steam Link over Wi-Fi** · Install [SteamVR on the PC](https://store.steampowered.com/app/250820/SteamVR/) and [Steam Link on the Quest](https://www.meta.com/en-gb/experiences/steam-link/5841245619310585/). Connect both to the same network, open Steam Link in the headset and pair with this PC. Make SteamVR active in its OpenXR settings if needed. [Valve setup guide](https://help.steampowered.com/en/faqs/view/0E2C-406B-9135-38A4)
- **USB or Air Link** · Connect using [Meta Horizon Link](https://www.meta.com/help/quest/509273027107091/). In the PC app, use Settings → General → OpenXR Runtime to [make Meta Horizon Link active](https://developers.meta.com/vr/documentation/unity/unity-link/).

Optional check before GW2 — run **HeadsetCheck.exe** from the extracted package. You should see a courtyard and be able to turn and lean. Press **C** to recenter and **Q** to quit the check before starting VR in GW2.

## Enter Tyria

1. Start GW2 with Nexus, [Good Render](https://raidcore.gg/gw2/addons/good-render) and **GW2VRLab.dll**. Only one GW2 VR DLL should be in the game's addons folder. If the VR DLL was added while GW2 was open, restart the game. Check that Good Render and GW2 VR Material Lab are enabled in Nexus. This is an experimental third-party add-on. Review [ArenaNet’s policy](https://help.guildwars2.com/hc/en-us/articles/360013625034-Policy-Third-Party-Programs).
2. Choose a quiet public PvE area, on foot and out of combat. Stand still and zoom out. Turn **Use either mouse button to change direction** off. Keep the game focused.
3. Press **Ctrl+Alt+V**, face the keyboard and choose **True VR Mode**. The panel closes when the third-person view is ready. Use **Fixed Mode** to stay behind your character or **Orbit mode** to follow GW2's camera position. In Fixed Mode the initial preference is 8 m behind and 5 m above. Wheel zoom fits that preference to the game view.
4. Turn your head, then try a short walk with **W**. Right-drag to turn the world. [Camera steering](Desk.md#aim-the-game-camera-with-your-head) resumes automatically on release.

## Controls and recovery

| Action | Control |
|---|---|
| Open or close the VR panel | Ctrl+Alt+V |
| Recenter, facing the game camera’s direction | Ctrl+Alt+C |
| Read the HUD and menus during a walking capture | Ctrl+Alt+B, then press again to resume |
| Release camera control | Select Depth Mode or Stop VR |
| Stop VR | Open the panel and click Stop VR |

- **Only a screen appears** · Wait for the world, verify Good Render and the VR add-on in Nexus, then select **True VR Mode**.
- **Headset or runtime missing** · Connect the headset, wake it and select the active PC OpenXR runtime. Retry from the panel. No game restart is required for a failed initial headset connection.
- **Camera is not turning** · Check that the game has focus, mouse buttons are up, and no panel covers the center of the screen. The Nexus log records camera feedback.
- **True VR Mode falls back** · Choose **True VR Mode** once and wait for startup or a recovery attempt. See [True VR Mode recovery](Desk.md#recover-true-vr-mode) for the status messages.
- **Slow scene updates** · Try 50% eye resolution. Leave shadow capture off. Use **Depth Mode** to pause geometry, then **True VR Mode** to resume.
- **World change** · Keep True VR Mode selected. The full map and loading screens appear on a stationary panel. A change of map or instance automatically starts fresh calibration. Headset steering resumes when a new character view is available.

## What has been verified

The automated tests include a simulated walk with a full turn and back, failure and release behavior, both mode buttons with a missing runtime, and D3D11 stereo sessions switching to Screen, opening the map and changing zones. The shader cache keeps recently seen programs within fixed entry limits to reduce rebuild work when turning. The [simulator measurements](RenderingReview.md) separate headset frames from newly captured scenes. The [Lion’s Arch test](Tracking.md) recovered the missing cliff and roof during stationary turns with a separate simulator. Continuous visibility during a physical headset walk remains unverified.
