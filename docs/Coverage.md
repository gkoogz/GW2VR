# Surface recovery in 0.9.12

GW2 renders a color image before the HUD and supplies depth for visible opaque objects through Good Render. Geometry replays supported draws in each eye. If that misses an object, **Check every depth pixel** uses the paired image to reconstruct visible surfaces without needing a shader or model name.

## What changes

- At 2560 × 1440, the previous foreground pass sampled a grid at six-pixel intervals. The new compute pass visits every source pixel. It uses the game camera lens, the headset pose, each eye’s position and its asymmetric field of view.
- The GPU compares the projected point with the depth already present in each eye. It keeps native surfaces that are closer or within the larger of 6 cm and 2.5% of projected axial distance. For competing points, a packed key sorts by approximate distance and retains the source pixel address. The winner uses its full precision depth and paired color. The projected footprint is capped to limit work near the camera.
- The candidate image is cleared between eyes and frames. One 32-bit scratch texture is reused for matching eye sizes. If compute setup fails, the previous grid remains available. Both methods leave the existing sky and empty-pixel pass enabled.

## Reading the numbers

**Depth supplied** measures the fraction of the whole eye image written by the new pass, sampled about every 1.5 seconds with asynchronous GPU occlusion queries. It counts both empty areas and missing objects in front of a background. A low value could mean excellent native coverage or a poor view of the game camera. The ten-second Nexus report includes eligible draws, skipped unfamiliar shaders, staged draws, usable inputs, calibrated parts, replay calls and preparation failures. One draw may contain many objects, and one object may require several draws.

## Checks

The synthetic wall test placed 100 one-pixel-wide slats in front of a wall. The slats fell between the old grid samples. Each eye recovered all 10,000 slat pixels with the full scan, compared with zero using the grid. The wall between slats stayed unchanged. The test checks stereo disparity, clears prior results and verifies the area counters.

An offline comparison used 56 previously recorded simulated-headset GW2 depth pairs at 1120 × 1000. The left eye supplied depth. The right eye began with a distant plane so the foreground pass had to reconstruct everything. The recorded right eye provided the reference. Both passes used a 64 mm lateral baseline. The comparison removes the old grid’s artificial depth bias. Agreement means predicted depth within the larger of 5 cm and 2% of reference depth. A pixel without a prediction counts as a miss. Reference depths above 900 m were excluded.

| Result across 50,758,703 reference pixels | Grid | Full scan |
|---|---:|---:|
| Matching depth | 43,546,283 (85.79%) | 49,036,670 (96.61%) |
| Predicted but outside tolerance | 172,594 | 463,464 |
| No prediction | 7,039,826 | 1,258,569 |
| Additional predictions where reference lacked depth | 7,784 | 91,925 |

This measures cross-eye reconstruction of depth already present in the recordings. Both eyes can share omissions. The test cannot measure missing artwork, color accuracy, moving actors, or the larger displacement from the actual game camera to the headset. Extra and incorrect predictions are a real tradeoff, especially near edges.

On the local GPU a synthetic 2560 × 1440 source with a wall, foreground stripes and a nearer floor took 0.214 ms per pair at 1352 × 1362 and 0.369 ms at 1884 × 2017 with the full scan. The corresponding grid runs took 0.173 and 0.203 ms. These are GPU timestamps for 20 warmed-up pairs including depth clears and eye compositing. They exclude game rendering, geometry replay, streaming and headset presentation.

## Remaining limitations

The image can only supply surfaces visible from GW2’s camera. A head turn can reveal surfaces behind objects or outside that field of view. Transparent particles, water and other effects can lack independent depth. Paired color may contain effects over a different surface. Fast motion may reveal capture latency. This build still requires a live headset check.
