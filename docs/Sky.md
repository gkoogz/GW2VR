# Painted sky · 0.9.39

The current renderer keeps its detailed observations and builds a second, smaller six-face texture with linear colour and measured coverage. It divides by coverage when sampling across holes, so missing directions no longer darken the estimate. Nearby opaque geometry can gradually displace an old observation inside the game lens. See the [motion and silhouette tests](RenderingReview.md) for the measured results and remaining limitations.

## Original directional capture in 0.9.15

Geometry receives the finished, pre-UI game image and opaque depth. A sky direction can be present in that image even when no sky mesh has been captured. Earlier builds could replace clouds outside the monitor image with a broad estimate and leave holes where the two viewpoints disagreed about foreground silhouettes.

The new GPU pass stores sky color in six 1024-square faces, using 24 MiB on the XR device. It checks a small cross of far-depth samples, excludes pixels containing measured transparent geometry and retains each accepted sample for up to 12 seconds. Rotation selects a direction. Eye spacing and camera translation have no effect on the world-space direction of the sky. A current solid surface takes priority. Reconstructed but previously hidden sky can use a recent observation or a nearby sky sample. Unobserved sky can still fall back to an estimate.

## What was tested

- A Windows D3D11 test used two colored patterns and a foreground strip. It rotated the source by 90°, checked both eye views against the original directions and checked that the foreground strip was absent from the sky cache. It then verified foreground occlusion and expiry.
- A second offline test used the crescent moon in a supplied Lion’s Arch screenshot with a synthetic depth mask. The source turned 90° and moved 6 m. With 64 mm eye separation, the 19,372-pixel test region matched the original direction in both eyes. This checks retention of a visible image feature. It cannot establish what the live game supplies as sky.

## What to check in the headset

Choose **Geometry** and leave **Solid surfaces** and **Soften view edges** enabled. With a cloud or moon visible above a roof on the monitor, look slightly sideways in the headset. The roof should move relative to the distant sky when you lean. The painted feature should stay in the same world direction. A view that has never been seen by the game camera has no captured cloud detail.

The Nexus log reports sparse sky observations every few seconds during Geometry. See [the controls guide](Desk.md) for the meaning of each number. A nonzero contrast count indicates variation in the source. A large flat sky, depth mismatch or a missing sky pass can all produce a low count. Live capture is needed to tell those cases apart.
