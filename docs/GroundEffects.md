# Ground effects in True VR

The rotating blue mark under Market Waypoint in the Heart of the Mists disappeared in both eyes together. GW2 continued to draw it on the monitor. Version 0.9.51.20 fixes the loss of ground effects when two scenes overlap.

## Why it flashed

While one scene is on its way to the headset, a second set of buffers can record the next one. A ground mark is a run of draws that changes the color on a surface without supplying new geometry for that surface. The renderer needs the start and end of that run from the same scene.

`CaptureRing` used to inherit the first buffer's ground observation method. When the second buffer was recording, this method still addressed the first buffer. The rest of the scene went to the correct one. This explained why grass and the ground could look steady while a ring blinked on and off.

All draw observations now go through the buffer that owns the scene. Private inheritance prevents the recorder from accidentally calling another inherited method through the ring. A missing forwarding method now breaks the build. No previous frame is kept alive to cover a gap. A skill that ends should disappear when GW2 stops drawing it.

## Evidence

These are recordings in the live game using the stereo simulator at 60%. The camera stayed near the same waypoint. The reference was a patch of the original game image where the blue mark was visible. For the two eyes we checked corresponding regions of the images independently. This measures presence, not precise color or animation phase.

| Run | First buffer with both draws | Second buffer with both draws | Eye pairs missing the mark in both eyes | Pairs missing it in only one eye |
| --- | ---: | ---: | ---: | ---: |
| Before | 214 / 214 | 0 / 188 | 102 / 200 | 0 / 200 |
| Fixed, stationary | 242 / 242 | 216 / 216 | 0 / 200 | 0 / 200 |
| Fixed, small head movements | 155 / 155 | 141 / 141 | 0 / 200 | 0 / 200 |

The scene counts cover each run. Image checks use a bounded sample of stereo pairs within it. A pair can reuse a scene. The per-scene counts and the visible mark agreed in all three samples. Skills that use this path benefit from the same change. These runs do not establish that every combat effect uses the path.

## Reproduce

1. Run the capture pipeline tests and `GroundMarksHardware`. They exercise ownership during overlap, delivery to both eyes and expiration. To test the offline reader, run `python -B tools/TestCheckGroundTrace.py`.
2. For a live comparison follow [recording storage](RecordingStorage.md). Use the guarded developer frame host with an empty audit folder. Reserve at least 810 MB in addition to the normal storage margin. Close GW2 before changing the DLL. Preserve the player build and settings.
3. For this test the audit folder contained the empty flags `scale-60`, `motion-check`, `stages`, `skyline` and `landscape`. In `series/01`, use `physical`, `fixed`, `light-history`, `incident-inputs`, `pass-trace`, `trace-only`, `ground-trace` and either `rest` or `micro-head`. Create `ready` last. Do not combine this capture with other pass probes.
4. Wait for `complete`. Close the game, restore the player build and settings, and repeat the storage check. Keep all recordings local.

```powershell
python -B tools/CheckGroundTrace.py "$root\frame-audit\series\01" --minimum 2 --market
```

Use `--market` only with the matching Market Waypoint framing. It requires both buffers and visible reference pixels in the game. For a different place, omit that option and choose a defensible minimum draw count. A minimum of zero reports counts without treating a legitimately empty scene as a missing effect. Exit code 1 means a check failed. Exit code 2 means the evidence is incomplete or unsuitable.

The player installer contains neither the local recorder nor these test controls.
