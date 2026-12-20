# Geometry replay on a private D3D11 device

[ReplayTests.cpp](../tests/ReplayTests.cpp) exercises one idea from TexRip. Substitute a private buffer at draw time and preserve the original binding for subsequent draws. This experiment gives a vertex shader a different camera for each eye. It uses five original quadrilaterals, Windows WARP and its own shaders. It runs without GW2, Nexus or a headset. No part of this test attaches to another process.

**The two forward markers showed the expected stereo displacement. Turning 90° exposed a separate visibility problem.** By design the original camera only submitted the two markers in front. Replaying those draws could never display either side marker.

## Measured results

Run the Release `ReplayTests.exe` from the build directory. These numbers come from reading the rendered target, including the rasterizer's depth, on the local WARP device.

| Marker center in metres | Left eye x | Right eye x | Disparity | Right eye x with asymmetric lens |
| --- | ---: | ---: | ---: | ---: |
| (−0.5, 0.32, −2) | 383 px | 367 px | 16 px | 355 px |
| (2, −1.28, −8) | 627 px | 623 px | 4 px | 611 px |

The 1000 × 500 target has a 90° horizontal field of view and a 500 px focal length. The eyes sit 32 mm to either side of the origin. Horizontal disparity should equal 500 × 0.064 / depth in metres. A +0.024 tangent offset to both horizontal frustum boundaries moves both right-eye centroids 12 px left. The test inverts perspective depth and unprojects the measured pixel centers back into world space. Every coordinate agreed with the authored center to within 0.1 mm. These front-facing markers have constant depth and pixel-aligned edges, so that tolerance applies only to this fixture.

| Observer turns in place | Replaying the forward draws | Selecting again from all five markers |
| --- | ---: | ---: |
| 90° left | 0 pixels | 1,600 pixels of marker 3 |
| 90° right | 0 pixels | 1,600 pixels of marker 4 |
| 180° | 0 pixels | 1,600 pixels of marker 5 |

## What must survive each draw

The test deliberately updates one object constant buffer twice. Keeping its COM reference for both draws leaves the last marker's transform and ID in both slots of the recording. Replaying draws the second marker twice in the same place, so only one ID survives. A GPU copy into separate storage at each submission preserves both IDs. Each replay pairs the matching snapshot with the private camera and restores the source bindings afterward.

The known layout here separates the view and object constants. It establishes no GW2 buffer slot, transform convention, camera offset or supported way to request another view. Real draws may also depend on changing geometry, constant-buffer subranges, skinning, visibility, depth testing, materials and pass ordering. The test reads back every frame for measurement and supplies no performance estimate.

The next useful check is to compare replay against a fresh render with foreground occlusion and moving geometry. For free turning, any viable source must supply objects visible from the new direction. See [the pipeline review](Pipeline.md) for the available interfaces and their limits.

