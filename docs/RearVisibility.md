# Looking back in Lion’s Arch

[Follow-up from the same plaza](Visibility.md) · The four-angle test recovered the road and gate. The results below are the earlier walking baseline.

## What the 0.9.0 walk showed

The three game screenshots identify the plaza under the teal canopy, the uphill road and arched gateway behind the character, and the palms and supports at the side. The replay lost the gateway and part of the road. The exposed purple surface is unidentified. The game camera orbits the character while the simulated headset turns in place, so compare landmarks across the images.

The simulated headset recorded the last scene after a 17.48 m walk. Each eye measured 1120 × 1000 pixels. At 180°, both eyes had zero native depth samples in rows 0–499 for all four configurations. Rows 500–749 had the following counts with axial depth under 50 m across both eyes, out of 560,000 pixels.

| Observer | Current 863 draws | Current plus 602 retained draws |
| --- | ---: | ---: |
| Original | 1,685 (0.30%) | 1,685 (0.30%) |
| 8 m closer | 142,836 (25.51%) | 142,836 (25.51%) |

The earlier 99.81% figure covered only the bottom quarter across 12 directions at the closer position. A surface with the wrong shape can still register depth there. That figure cannot establish scene completeness.

## What changed in 0.9.1

In [Start walking test](MaterialLab.md#walk-without-panning), use **Lighting + depth fill**. On return views, a recorded patch of ground can now provide eye color even if a distant surface already wrote native depth. The patch must be continuous, face upward, be at least half a metre below the eye and have axial depth at most 25 m. The competing surface must be at least 2 m farther away and at least 1.5 times as far. Switch to **Scene lighting** to disable depth fill.

This uses previous color and depth measurements. It leaves the native depth buffer unchanged and cannot generate an unseen wall. Sloped props and stale surfaces may still pass the tests. The extra sampling cost in GW2 is unmeasured.

The original shader failed a synthetic Direct3D test with a measured floor about 3.58 m ahead of the rear-facing eyes and a background at 80 m. The new shader restored the floor color in both eyes. The test also checks a nearer obstruction, a small depth difference, a side view, a wall seen from behind and disabled fill. The live captures predate this change. No physical headset test has been performed.

## How to check a native fix

Use a wall-facing game view to identify the gateway draws. Compare the submissions before filtering, the accepted geometry, the retained draws and the final native depth after turning away. Account for camera translation. A passing replay should preserve the connected road and gateway silhouette in both eyes with depth fill and sky estimation disabled. Additional colored pixels alone cannot demonstrate this.
