# Windows in VR

Your open Windows programs can hang beside the game in the headset, in both True VR modes. You can place them, resize them and close them. Clicking and typing inside a window is not possible yet. The feature is off until you switch it on.

## Switch it on

Open **Ctrl+Alt+V → Interface → Desktop windows** and tick **Windows in VR**. It needs the 3D pointer, which starts enabled under **Mouse**.

| Control | What it does |
| --- | --- |
| **Ctrl+Alt+W**, or **Show my windows** in the menu | Opens your windows as a row of small cards, the most recent first. The row stays until you choose. Change the key under **Keys**. |
| **Alt+Tab opens my windows in VR** | Off at first. Hold Alt and tap Tab to move along the row, then let go of Alt to open the marked card. **Ctrl+Alt+Tab** still opens the switcher of Windows. |

In the open row, use the arrow keys or the mouse wheel to move along it. Click a card or press **Enter** to open it. **Esc** closes the row. The row starts a little left of the middle and runs off to the right. Going past the last visible card pulls the next ones in from the side.

## Arrange the windows

The mouse can leave the game's rectangle at its edges. Out there, and on one of your windows, the ring is red. Inside the rectangle, on the game itself, it is gold as before.

* Drag the bar under a window to move it.
* Drag its lower right corner to change its size.
* Click the X beside the bar to take the window out of VR. The program keeps running on your PC.
* Turn the wheel while you hold the bar to bring the window closer or push it away.

Up to six windows fit. They hang in front of the game and its HUD. Add-on windows, the row of cards and the pointer come in front of them. They stay whole above the opening for the real keyboard. The places last until VR stops.

## What to expect

* A browser or Discord may stop refreshing its own picture while Guild Wars 2 covers it on the monitor. Its window in VR then stands still too. Leave part of such a window visible on the monitor to keep it moving.
* A minimized window has no moving picture. Choosing it brings it back behind the game.
* Some programs forbid pictures of their windows. Their card says so.
* While a map or a loading screen fills the view, your windows stay. The mouse belongs to the map then, so only the keys work.
* If Guild Wars 2 stops responding, the open windows keep moving. How Alt+Tab behaves during such a hang has not been measured yet, which is why it starts off.
* If the game reads the keyboard itself, Alt+Tab stays with Windows and the menu says so. Use **Ctrl+Alt+W** then.
* The windows are part of the picture in the headset. The SteamVR mirror and every recording or stream of it show them too, with whatever is in them.
* If something goes wrong inside this feature, it switches itself off until VR starts again. VR itself goes on. The Nexus log gets one line with the reason. It never contains window titles, program names or keys.

## How it works

1. [WindowCapture](../src/panes/WindowCapture.h) receives the pictures from Windows on a thread and a D3D11 device of its own. The headset thread takes the newest finished one and never waits for it.
2. [PaneRoom](../src/panes/PaneRoom.h) joins the parts on the headset thread, once per pair of eyes. Both eyes get the same places, the same row and the same pointer.
3. [InputThread](../src/panes/InputThread.h) watches the few keys that belong to the row. It installs a keyboard hook only while Alt+Tab is switched on. Every state on the shared [board](../src/panes/Board.h) expires by itself, so a stopped headset thread or game cannot hold keys or the mouse.
4. With the setting off nothing is started: no thread, no hook, no key and no capture.

## Checks

`PaneSessionTests` runs the real headset session with a synthetic headset and synthetic windows, for the map view, the world on the headset thread and the world on its own thread. It takes part names as an argument: `sums`, `places`, `menus`, `notice`, `trouble` or `stops`.
