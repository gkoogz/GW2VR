# True VR Mode 0.9.50.10

## When the camera moves and the character stops

There are three clocks to check. The headset can receive a new stereo pair, the character can change pose, and the scenery can refresh. A camera turn can keep working even when every character update between scenery captures is discarded.

In the [last available Steam Frame recording](Release509.md) the median movement interval on 0.9.50.6 showed 24.70 stereo pairs, 10.16 pose changes and 7.54 scenery changes per second. The old five-second summaries could hide shorter stalls. They recorded 914 withheld samples in the 50 intervals with movement. That session predates the changes to camera validation and does not establish the actual readback delays behind a specific hitch.

A controlled delay test reproduced the visible symptom in 0.9.50.9. With the slowest test timings, the old code showed 72 changes across 568 stereo pairs and the new code showed 260 changes across 571 pairs. The software renderer kept delivering views near 28 pairs per second in both cases. **These are controlled results. The new version still needs a real headset comparison.**

## What changed

* [AnimationCapture](../tests/AnimationCapture.h) has three regular transfers. When they are all busy it can capture a protected character with a smaller copy. Two spare slots have room for the protected parts and a limited set of independent camera checks. They do no work when a normal slot is available. Unrelated meshes cannot take the reserved space.
* [AnimationFrame](../tests/AnimationFrame.h) checks the age of the measured pose separately from the age of the mesh table. A complete verified group on its original table can advance up to 360 ms from the start of the scene. Linked meshes keep the 240 ms limit. The normal pose limit is still 120 ms. Only the first qualifying check after a deadline or a late transfer can use a verified pose up to 160 ms old. The original timestamp and travel limits remain in force.
* [AnimationPair](../tests/AnimationPair.h) preserves the previous poll time during a direct handoff to its linked scene. Mesh, camera, motion and complete group checks stay in effect. The [animation notes](Animation.md) describe the guards. This change never synthesizes animation frames and adds no filter to head tracking.
* [MeasurePlayer](../tools/MeasurePlayer.py) can read the three new recovery counters from the normal Nexus log. They can overlap. A single pose can arrive on a small transfer and also be the first one usable after a delay.

## Direct comparison

The [test](../tests/WorldTransitionTests.cpp) moves a two-part actor while strafing and rotating the simulated headset. The camera at the end of the game frame moves 8 cm vertically on two out of three posts. The opaque draws still agree with one another. A separate test rejects a conflicting view. Both eyes must present matching parts in order.

The first column gives synthetic delays in milliseconds. They postpone visibility of the full scene after the capture ends and of a pose after its first sample. They are test inputs only. Both binaries used the same harness, including the delay controls and extra counters. The control used the rendering code from [0.9.50.9](https://github.com/gkoogz/GW2VR/commit/f4cfce6eeaead0d918a4687189931b79ce8851ec).

Values run from **0.9.50.9 → 0.9.50.10**. Each entry covers four five-second measurement windows per build, each preceded by a separate warmup. The test order alternated. Rates use the total elapsed time. The hold columns count uninterrupted pauses reaching each threshold. A long pause counts once in each applicable column.

| Scene / pose delay (ms) | Pose changes/s | Pairs/s | Scenes/s | ≥100 ms | ≥200 ms | Longest hold (ms) |
|---|---|---|---|---|---|---|
| 190 / 120 | 3.59 → 12.96 | 28.31 → 28.47 | 3.59 → 3.39 | 72 → 70 | 72 → 1 | 316 → 218 |
| 130 / 80 | 11.09 → 15.62 | 27.51 → 27.55 | 4.28 → 4.29 | 60 → 63 | 13 → 0 | 251 → 194 |
| 70 / 48 | 16.28 → 16.40 | 26.09 → 26.26 | 5.68 → 5.60 | 24 → 21 | 0 → 0 | 136 → 155 |
| 0 / 0 | 20.49 → 20.28 | 22.33 → 22.62 | 9.45 → 9.30 | 1 → 0 | 0 → 0 | 103 → 96 |

Across all 2,108 measured stereo pairs on the new build, the test observed no missing character groups, mixed parts, eye disagreements or backward updates. The longest **startup** hold across the 16 new runs reached 722 ms. A separate earlier prototype also had a 498 ms hold after warmup. Significant stalls remain possible. With short delays, differences of a few tenths of an update per second may just be scheduling variation.

The old code failed the delayed character assertion in 4 of four runs at 190 / 120 ms. All 16 new runs passed. At that setting the new build counted 88 small transfers, 57 accepted poses beyond the old same-scene limit and 21 first checks after a late readback.

[Individual results](PlayerTiming5010.csv) use milliseconds for duration, bootstrap and longest. Bootstrap gives the worst startup hold. The remaining fields come from the warmed report. Status records the exit code after measurement. Joined counts pairs with both character parts. Animated counts updated parts. Changes counts changes in the displayed pose. H100 and h200 count long holds. Compact, own and arrival are the three recovery counters above.

## Reproduction and limits

The experiment ran on two D3D11 WARP software devices with simulated OpenXR at 60% of a small target, 268 × 240 pixels per eye. The delay controls only compile into the test executable. No hardware, driver, headset, throttle or saved game settings were changed for this experiment.

```powershell
.\WorldTransitionTests.exe --warp --strafe
.\WorldTransitionTests.exe --warp --strafe-delayed 70 48
.\WorldTransitionTests.exe --warp --strafe-delayed 130 80
.\WorldTransitionTests.exe --warp --strafe-delayed 190 120
.\WorldTransitionTests.exe --warp --player-hud
```

Four additional software runs with a changing HUD detected labels in both eyes on all 590 sampled pairs, including all 28 first pairs after deliberate 260 ms interruptions. The dialog changed state 87 times. No sampled label or dialog disagreed between eyes. Real nameplates and the WvW confirmation still need a live comparison.

The selected release checks also covered 75 CTest cases and 100 Python tests. For the first real comparison, keep the GPU limit in place, choose **Ctrl+Alt+V → Settings → Eye resolution → 60%**, apply it and leave **Adapt world resolution to GPU load** enabled. The installer preserves the saved resolution. Use the same scene and separate walking, strafing and idle intervals. Run `python tools/MeasurePlayer.py <path-to-Nexus.log>` after the session to compare the character, the view and the full scene. The renderer estimates the player group from nearby mesh evidence. It has no account or character identity.
