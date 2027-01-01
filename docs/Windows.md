# Windows in VR

Your open Windows programs can hang beside the game in the headset in True VR Mode and Depth Mode. You can place them, resize them, close them, and click and type in them.

## Open them

The feature starts switched on. Its switches are under **Ctrl+Alt+V → Interface → Desktop windows**. It needs the 3D pointer, which starts enabled under **Mouse**.

| Control | What it does |
| --- | --- |
| **Ctrl+Alt+W**, or **Show my windows** in the menu | Opens your windows as a row of small cards, the most recent first. The row stays until you choose. Change the key under **Keys**. |
| **Alt+Tab opens my windows in VR** | Hold Alt and tap Tab to move along the row, then let go of Alt to open the marked card. **Ctrl+Alt+Tab** still opens the switcher of Windows. |

In the open row, use the arrow keys or the mouse wheel to move along it. Click a card or press **Enter** to open it. **Esc** closes the row. The row starts a little left of the middle and runs off to the right. Going past the last visible card pulls the next ones in from the side.

## Arrange the windows

The mouse can leave the game's rectangle at its edges. Out there, and on one of your windows, the ring is red. Inside the rectangle, on the game itself, it is gold as before.

* Drag the bar under a window to move it.
* Drag its lower right corner to change its size.
* Click the X beside the bar to take the window out of VR. The program keeps running on your PC.
* Turn the wheel while you hold the bar to bring the window closer or push it away.

Up to six windows fit. They hang in front of the game, HUD and add-on menus. The row of cards and the pointer come in front of them. With the VR settings open, the golden beam can still reach a desktop window over the menu. Move the window aside to reach a covered control. The windows stay whole above the opening for the real keyboard. The places last until VR stops.

## Use a window

Click inside a window to use it. Mouse, wheel and keyboard then go to that program, and its menus and dialogs appear with it. Click outside the window or press **Alt+Tab** to return to the game. The return click is consumed. It cannot activate a skill or a control underneath. Untick **Click and type in my windows** if you only want to look.

In Depth and Depth Orbit, aim with the mouse. A window can cover part of Settings and part of the game. You can click either part of the window. If you are already dragging in the game, release the button first. A controller trigger targets GW2 and its menus. It cannot click an external desktop app.

If the view briefly freezes, wait for it to move again and click once. The add-on discards an uncertain click over a window to prevent it from firing later or hitting the game underneath. [How to check a missed click](DepthWindowInput.md) explains the local counts.

An outside click makes one direct request to bring GW2 forward. If Windows declines, use **Ctrl+Alt+W** to return. The add-on records counts for direct returns, denials and headset focus losses within 600 ms of a return. Focus loss can have more than one cause. If a SteamVR dashboard appears, resume the game there.

* While you use a window, Windows brings the real one to the front of your monitor. It goes back behind the game afterwards.
* Programs that run as administrator cannot be used this way. A line of text says so.

## What to expect

* To watch YouTube while playing, leave the video as the selected tab of a separate browser window. Start playback, pin the window here, then click back in GW2. An in-view window continues to request up to 30 pictures per second without taking game controls. You can use view-only mode.
* GW2VR helps a covered Chromium window keep drawing while pinned. It adjusts the shape Windows reports for the game outside its last visible pixel. No part of the browser has to stick out. This can also let other Chromium windows behind the game refresh and cost some GPU time. Close the pane to release the request. [Playback check and limits](PinnedPlayback.md)
* Keep the browser unminimized. Another program covering it, a different tab, a site that pauses on loss of focus, or a browser's power saver can still interrupt playback. If needed, leave part of the browser visible on a second monitor. GW2VR cannot resume playback for a site or capture protected video.
* A minimized window has no moving picture. Choosing it brings it back behind the game.
* Some programs forbid pictures of their windows. Their card says so.
* On character select, the world map and loading screens, you can reach a window with the same 3D pointer. A click inside the game still belongs to GW2 when no window covers it. During a game stall the headset can keep drawing the pointer even if GW2 cannot respond.
* If Guild Wars 2 stops responding, the open windows keep moving. How Alt+Tab behaves during such a hang has not been measured yet.
* If the game reads the keyboard itself, Alt+Tab stays with Windows and the menu says so. Use **Ctrl+Alt+W** then.
* The windows are part of the picture in the headset. The SteamVR mirror and every recording or stream of it show them too, with whatever is in them.
* If something goes wrong inside this feature, it switches itself off until VR starts again. VR itself goes on. The add-on's log gets one line with the reason. It never contains window titles, program names or keys.

## Video while playing

Leave the video selected in its own visible, unminimized browser window.
Pin the window in VR, then return to GW2. From 0.9.51.39 the add-on can
keep a covered Chromium window painting while GW2 has focus. This can
cost extra rendering time. Unpin it when you finish watching. It does
not change browser settings, resume paused media or expose protected
video. See [the playback test and limits](PinnedPlayback.md).

## How it works

1. [WindowCapture](../src/panes/WindowCapture.h) receives the pictures from Windows on a thread and a D3D11 device of its own. The headset thread takes the newest finished one and never waits for it.
2. [PaneRoom](../src/panes/PaneRoom.h) joins the parts on the headset thread, once per pair of eyes. Both eyes get the same places, the same row and the same pointer.
3. [InputThread](../src/panes/InputThread.h) watches the few keys that belong to the row. It installs a keyboard hook only while Alt+Tab is switched on. Every state on the shared [board](../src/panes/Board.h) expires by itself, so a stopped headset thread or game cannot hold keys or the mouse.
4. With the setting off nothing is started: no thread, no hook, no key and no capture.

## Checks

`PaneSessionTests` runs the headset session with a synthetic headset and synthetic windows. It covers character select, loading, the map and the world on either rendering thread. Its individual checks include `sums`, `places`, `menus`, `notice`, `trouble` and `stops`.

`DepthPaneInput` exercises a window over the live theater in both camera modes. It checks the eyes, pointer eligibility, switching the pointer off and on, view-only access and an invalid target. `PanePointer` covers lost, delayed and duplicate mouse input. `PaneKeys` includes a local click sink and verifies that a destroyed window is refused.
