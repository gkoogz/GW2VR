# Running without another loader

GW2VR brings its own small loader and host. No other add-on manager is needed.

## Files in the game folder

| File | Purpose |
| --- | --- |
| `dxgi.dll` | The loader, target `GW2VRProxy`. It forwards every call to Windows and starts GW2VR. |
| `addons\GW2VR\GW2VR.dll` | GW2VR with its host, target `GW2VRCore`. |
| `addons\GW2VR\runtime\GoodRender.dll` | Good Render 1.14.1, unchanged. |
| `addons\GW2VR\settings.ini`, `windows.ini`, `host.txt` | Settings, menu window places, and whether Good Render started well. |
| `addons\GW2VR\GW2VR.log` | The log. Older ones are `.1` and `.2`. |
| `addons\GW2VR\disabled` | Not there by default. An empty file with this name switches GW2VR off. |

The loader also works as `d3d11.dll` or `d3d11_chainload.dll`. It looks at its own file name. If another add-on already used the name, keep that file next to ours as `dxgi_gw2vr_next.dll` (or `d3d11_gw2vr_next.dll`) and it is called first.

## Order at the start

1. Windows loads our `dxgi.dll`. It remembers where it is and does nothing else.
2. The game creates a DXGI factory. The loader forwards the call and watches the factory for the first swap chain.
3. The game creates its device. An add-on that sits in `d3d11.dll` keeps its place. As `dxgi.dll` the loader never loads a `d3d11.dll` itself.
4. The game creates its swap chain. The loader loads `GW2VR.dll` and calls `GW2VR_Start`. If that fails the loader writes one line to the log and only forwards from then on.
5. The host claims the process, so a second copy stays off, and hooks `Present` and `Present1`.
6. At the first picture for the game window the host sets up the menu, takes its place in front of the window procedure, loads the add-on and then Good Render.

## Order in a frame

On `Present`: health check, PreRender callbacks, menu input, Render callbacks, the menu is drawn on the picture, PostRender callbacks, the game's `Present`. The host holds no reference to the picture between frames, so the game can resize or replace it at any time.

Window messages go to the add-on first, then to Escape and shortcuts, then to the menu, then to the game. A button or key release always goes to whoever got the press.

## Order at the end

On `WM_DESTROY`, or when the game changes its device: VR stops, the add-on unloads and saves, Good Render unloads, the window procedure goes back, the menu closes. If the game draws on another thread the window thread waits for it, at most 1.5 seconds. The libraries stay loaded until the process ends.

## When Good Render does not work

The host checks the hash before it loads the file. `host.txt` counts starts that did not reach 600 good frames. After two in a row Good Render stays off for one start, and Depth Mode still works. The count starts again after a game update. The menu shows one plain sentence about what is wrong.

## Tests

`Standalone_roles`, `Standalone_faults` and `Standalone_shipped` start a small test program from its own folder, in the way the game starts, with software graphics. `HostUnit` checks the table layout, shortcuts, position data and the Good Render states. None of them proves anything about the real game.
