# Install GW2VR

1. Close Guild Wars 2.
2. Start **GW2VR-Setup.exe**. It finds the game by itself. If it does not, choose the folder that contains `Gw2-64.exe`.
3. Choose **Install**.
4. Start your headset, then the game, and click the cyan **VR** icon at the top of the game screen. Older releases use a headset icon in the same spot.

Use the x64 game on Windows 10 or Windows 11. See [Windows and display checks](DisplayCompatibility.md) for tested builds, monitor sizes and remaining checks.

You need a headset that works with your PC through SteamVR or its own PC app. Setup tells you when no VR runtime is chosen or when Microsoft's Visual C++ runtime is missing. It never downloads anything by itself.

## Windows warns about the file

The file is not signed yet, so Windows may show "Windows protected your PC". Compare the SHA-256 of your download with the one published next to it. In PowerShell:

```powershell
Get-FileHash .\GW2VR-Setup.exe
```

If both match, choose **More info** and **Run anyway**. If they differ, delete the file. On PCs with Smart App Control turned on, Windows may not run it at all.

If your antivirus removes a file while setup runs, setup stops and leaves the game folder as it was.

## What setup changes

| File in the game folder | What it is |
| --- | --- |
| `dxgi.dll` | The small loader that starts GW2VR with the game |
| `addons\GW2VR` | GW2VR, Good Render, licences, your settings, and a copy of setup for removing it |

Nothing else is replaced.

- **ArcDPS, Nexus, ReShade and others** stay as they are. If one of them already uses the name `dxgi.dll`, GW2VR uses `d3d11.dll`.
- **If both names are taken**, setup asks first. With your consent it renames the other add-on's `dxgi.dll` to `dxgi_gw2vr_next.dll`, and GW2VR loads it for you.
- **An older GW2VR inside Nexus** (`addons\GW2VRLab.dll`) is renamed, so it no longer loads. It would otherwise run twice.

If setup is interrupted, start it again. It first puts back what the interrupted run changed.

## Update, repair or remove

Start a newer GW2VR-Setup.exe to update. Start the same one again to repair, for example after another add-on has replaced a file.

To remove GW2VR, open **Settings → Apps** in Windows, or start setup and choose **Remove GW2VR**. Renamed files get their old names back. You can keep or delete your settings. Files that something else has changed stay, and setup lists them.

## Without windows

`GW2VR-Setup.exe /quiet /dir "D:\Games\Guild Wars 2"`

| Option | Effect |
| --- | --- |
| `/install`, `/repair`, `/uninstall` | What to do. Install is the default |
| `/quiet` | No windows and no questions |
| `/dir "folder"` | The game folder. Needed when there are several |
| `/chain` | Allow the rename when both loader names are taken |
| `/allowdowngrade` | Allow an older version over a newer one |
| `/deletesettings`, `/keepolddisabled` | For `/uninstall`: delete the settings, leave the older GW2VR switched off |
| `/noregister` | Do not add GW2VR to the Windows app list |
| `/log "file"` | Where to write the log. The default is `GW2VR-Setup.log` in your temporary folder |
| `/verify`, `/licences` | Check this setup file, show the licences |

| Code | Meaning |
| ---: | --- |
| 0 | Done, or nothing to do |
| 1 | Failed, everything was put back |
| 2 | Cancelled |
| 3 | Unknown option |
| 4 | Game not found, or several found |
| 5 | The game is running |
| 6 | Administrator rights are needed |
| 7 | Both loader names are taken, `/chain` is needed |
| 8 | A newer version is installed |
| 9 | Some files could not be put back. Run setup again |
| 10 | Removed, but some files were left |
| 11 | The setup file is damaged |
| 12 | Another setup is running |

When you remove GW2VR with `/quiet` from its own copy in `addons\GW2VR\setup`, the program returns at once and finishes in the background.

GW2VR is an independent project. ArenaNet does not endorse add-ons.
