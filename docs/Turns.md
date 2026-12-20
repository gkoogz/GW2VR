# Turning around a fixed observer

At a 180° head turn the live camera supplied **0%** of the image. Six previously seen level headings filled **65.0%** of a 100° × 100° eye. Capturing two more rear views tilted up and down raised that to **99.7%**. These measurements come from a static synthetic courtyard on Microsoft WARP, with both eyes rendered and compared to fresh geometry. They do not predict coverage on a particular headset or in GW2.

The source camera sees about 69° vertically. A horizontal pan collects the walls around the observer but leaves gaps above and below that band. A shallower 90° × 64° eye already had **99.5%** rear coverage from the level sweep alone.

## What the test measures

[TurnTests.cpp](../tests/TurnTests.cpp) uses the production [Heading](../src/Heading.h), [Surround](../src/Surround.cpp) and [Project](../src/Project.cpp) paths. The reference is a separate draw of [the courtyard geometry](../src/Scene.cpp) at the requested eye pose. The test requires no game, headset, installed OpenXR runtime or captured assets.

1. Fix the observer 1.8 m above the origin. Keep the eyes 64 mm apart and rotate both about that midpoint. The character is never the pivot.
2. Use [ReferenceFrame](../src/ReferenceFrame.cpp) to render a 1920 × 1080 color and axial depth source. Sweep the source camera in 60° increments and return it to zero after 1.2 simulated seconds. Keep the virtual head facing the initial direction while the source moves.
3. Hold the source forward and rotate the head through a full turn. For each pose, render fresh geometry, the live frame alone, then the live frame over remembered views. Disable the HUD and cursor. Both eyes contribute equally.
4. Compare RGB against the fresh render. A pixel counts as covered when its sum of absolute RGB differences from a blank pixel exceeds three 8-bit levels. The blank comes from an unseen rear direction before the sweep. Coverage measures visible output, not correctness. Mean absolute error (MAE) is the average absolute difference per sRGB channel on a 0–255 scale. Full-image error includes missing pixels.

## Adding views above and below the rear

The wide-eye test keeps all six level headings and adds a seventh view facing backward, pitched up 40°. It then adds an eighth view facing backward, pitched down 40°. Each measurement uses the same forward-facing live source, a level 180° head turn, and a fixed observer. The camera returns to center after each tilt and the center-eye live image is checked against the original.

| Previously captured views | Rear coverage | Upper half | Lower half | Full-image MAE | MAE of recovered pixels |
|---|---:|---:|---:|---:|---:|
| Forward only | 0% | 0% | 0% | 146.1 | — |
| Six level headings | 65.0% | 64.9% | 65.1% | 71.5 | 10.0 |
| Add rear, 40° up | 82.4% | 99.7% | 65.1% | 40.2 | 10.9 |
| Add rear, 40° down as well | 99.7% | 99.7% | 99.8% | 12.1 | 11.8 |
| After expiry | 0% | 0% | 0% | 146.1 | — |

The two tilted views help most where they were aimed. After both captures the side views at 90° and 270° covered 74.4% and 74.3% respectively, up from 66.5% each. Other directions still have blind spots. The rising error on recovered pixels also shows that the extra image regions are less faithful to fresh geometry.

The optional scenery cache keeps at most eight views for up to 12 seconds, subject to a 32-million-pixel cap. For each view it counts the larger of its color and depth surfaces. Eight 2560 × 1440 pairs fit, while 3840 × 2160 sources leave room for three. The cache holds up to 256 MB of color and depth data, excluding render targets, swapchains and driver overhead.

In the desktop courtyard, press **R** to preview the sweep, then drag to look behind you and up or down. The demo captures five other level headings and both rear tilts automatically, keeping the forward live view separate. Press **R** again to return to the single frame and release the saved views. The demo supplies these angles from its own static scene. Turning a headset alone cannot observe angles that the game has never rendered.

## Level sweep results

Each percentage pair gives live-only coverage followed by coverage with remembered views. Error pairs use the same order. The square eye is 320 × 320 pixels and the shallower eye is 384 × 240 pixels.

| Rightward turn | 100° × 100° coverage | Full-image MAE | 90° × 64° coverage | Full-image MAE |
|---:|---:|---:|---:|---:|
| 0° | 56.9% → 65.0% | 80.7 → 65.8 | 100% → 100% | 1.7 → 1.7 |
| 45° | 33.7% → 65.3% | 110.5 → 66.6 | 51.6% → 99.6% | 72.6 → 7.7 |
| 90° | 8.7% → 66.5% | 147.2 → 67.5 | 8.3% → 99.2% | 131.1 → 12.1 |
| 135° | 0% → 65.4% | 149.2 → 67.6 | 0% → 99.4% | 128.0 → 11.3 |
| 180° | 0% → 65.0% | 146.1 → 71.5 | 0% → 99.5% | 118.2 → 10.4 |
| 225° | 0% → 65.3% | 144.8 → 73.5 | 0% → 99.2% | 110.5 → 10.3 |
| 270° | 8.7% → 66.5% | 133.2 → 67.8 | 8.3% → 99.1% | 106.4 → 10.4 |
| 315° | 33.6% → 65.3% | 99.9 → 65.2 | 51.6% → 99.6% | 58.8 → 6.4 |
| 360° | 56.9% → 65.0% | 80.7 → 65.8 | 100% → 100% | 1.7 → 1.7 |

At 180° the recovered pixels alone had a mean error of 10.0 levels for the square eye and 9.7 for the shallower eye. Remembered scenery is intentionally dimmed. In the square view the unfilled 35% accounts for much of the full-image error.

During the source sweep, when the camera faced backward and the head still faced forward, remembered views covered 61.1% and 99.4% respectively. Returning the source to center reproduced the original live, center-eye image byte for byte. Looking toward 240° after observing only 0°, 60° and 120° produced zero coverage. The rear view also returned to zero after the 12-second history expired.

This is a favorable case for reuse. The scene is stationary, the camera rotates in place, and each saved heading is recent. Camera translation, moving characters, foliage, effects and unseen surfaces can all reduce fidelity. The experiment measures image quality, with no timing or comfort claims.

## Repeat

Build the test target in a Windows x64 build configured with `BUILD_TESTING=ON`. Run `TurnTests.exe` in the build's configuration directory. It prints each comparison and exits with a nonzero status on a failed check.
