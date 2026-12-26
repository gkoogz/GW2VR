# Measuring game capture

This branch is for local rehearsals. `GW2VRDesk.dll` emulates a headset and never connects to an OpenXR runtime. Keep a verified copy of the headset add-on before swapping it for a test. Restore it with the game closed after the session. The game directory, shader cache and per-user settings must refer to the same installation on both sides of the comparison.

## Which data moves when GW2 supplies a new world?

The control file lives at `%LOCALAPPDATA%\GW2VR\DeskRig\control.txt` unless `GW2VR_RIG_DIR` is set for the game. Use `flag copy-census 1` during a short sample and `flag copy-census 0` afterward. The flag defaults to off, applies from the next game picture and exists only on the rig branch. Keep it off for comparisons of different presentation orders.

The recorder counts nominal source bytes and D3D copy calls on the game thread using the sizes already known to the capture code. It issues no extra GPU commands. Each set of totals travels with the existing GPU timestamp queries from the same game picture. The report drops pictures missing either the linear depth or surface end mark, disjoint timestamps and skipped renders. This can bias the sample when the GPU is far behind. Check the ordinary card and missed-picture counters alongside it.

```text
python tools/measure/copies.py PATH_TO_LOG
```

- **Captured** means a picture armed for a new world. **Full** is an ordinary game picture drawing the world without a new world capture. Both may include animation copies.
- Each family has four integers giving total copy count, total bytes, copy count between linear depth and the end of the surfaces, and bytes in that interval. The reader weights each window by the number of pictures it describes.
- The measured paths include constants, geometry pages, streamed vertices, particle vertices and indices, materials and mip levels, shared colour, depth and lighting. Block compression is counted at block size. An atlas transfer through three intermediate copies counts three times. Counts exclude the original game's own operations, CPU reads, presentation, eye-side imports, texture allocations and unrelated add-ons.
- A payload measures what was requested. The driver may compress, pad, cache, defer or stall. The time span also includes scheduling and other GPU work. Test one proposed change at a time under matching load, position, zoom, head motion and eye size. Check both eyes and the original game before claiming an improvement.

## Recording a motion sequence

See the [measurement guide](../../tools/measure/README.md) for recording commands and analysis. The status file reports outstanding frames and the number saved. A short count means some submissions were lost. Exact takes wait for all issued copies to retire before the next take can start. Stopping a session ends its take. A completed text index appears only after the binary file and index have both closed successfully. Unfinished files are preserved for inspection. Always use a new base name.

The adaptive crop reads the submitted left eye at the requested position. It matches each colour pixel centre to the corresponding depth sample in the actual world render, including at lower adaptive resolutions. The original depth dimensions and the avatar, observer and pose data are stored in the index. The rig does not write a recording unless requested.
