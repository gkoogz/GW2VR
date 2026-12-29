# How much of True VR can one GW2 image supply?

A pixel with a known depth gives us a point in space. We can reconstruct those points from GW2's ordinary color and depth, move the virtual camera and project the points into the two eyes. It works well on a continuous wall. Move sideways past a railing and some of the background between the bars has never been visible to GW2. An image of the bars contains no record of those surfaces.

Depth Mode already moves samples from GW2 within its theater. True VR uses source depth and lighting where it can verify that a surface is visible. It also renders the scene from both eyes. With [Smooth head motion](SmoothHeadMotion.md), the faster display pass moves the last finished stereo pair to the current head pose. Each eye uses its own image and depth. This is a useful place for the camera math because we start with the wider coverage and occlusion of two real views.

For a separate experiment with the desktop camera positioned exactly at the left eye, see [camera control and lens coverage](CameraControl.md). That test measures which rays fit, independent of how well depth can reconstruct them.

## Independent reconstruction test

[SourceProjection](../tests/SourceProjection.cpp) starts with **only GW2 depth and the recorded camera transform**. Each valid source pixel becomes a 3D vertex at the center of its texel. Two triangles join each 2 × 2 block. We move the camera, account for the asymmetric eye lens, discard back faces and rasterize front surfaces using reciprocal eye depth. We then read an independent geometry pass from the same frame, before the add-on tries to recover any missing pixels. It is never used to draw the test view.

The control connects even unrelated foreground and background points. The guarded run rejects triangles whose game depths differ by more than 5.5 cm or 8.5% of the nearest depth, whichever is greater. These are the same continuity checks as the fallback mesh in `LitStereo.h`. The production renderer has additional coverage, lighting and effects passes.

For **68 saved left-eye views** the two variants were compared against 394,695,690 nonempty reference pixels, including 13,890,476 at depth boundaries. The table shows the median of individual view percentages. Denominators are the nonempty reference pixels in each region.

| Reconstructing from GW2 depth | All matched | Center matched | Edge matched | Missing | Much too close | Much too far |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Connect through depth breaks | 69.86% | 82.98% | 20.00% | 11.46% | 5.03% | 0.35% |
| Reject depth breaks | 71.06% | 83.34% | 20.97% | 18.43% | 0.28% | 0.44% |

Rejecting breaks reduced the fraction of false foreground in every view. It also left more holes in every view. A smaller number of holes alone is a poor measure of quality. In one water view, even the central region matched only 26.17%. In the best case the center matched 92.21%.

| Set | Views | Guarded match | Guarded center | Guarded edge | Too close, control | Too close, guarded |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Field | 8 | 64.20% | 78.18% | 29.28% | 7.26% | 1.41% |
| Water | 4 | 52.73% | 76.89% | 23.47% | 7.04% | 0.88% |
| Visibility tests | 13 | 60.04% | 59.90% | 16.90% | 32.93% | 0.13% |
| Earlier gameplay captures | 43 | 82.78% | 90.55% | 21.01% | 4.95% | 0.29% |

### How to interpret the numbers

- A match is within the larger of 4 cm and 0.75% of the reference axial distance. A much closer or farther sample misses by more than the larger of 14 cm and 6%. Intermediate errors are counted in neither group. The columns need not sum to 100%.
- The central region covers ±30° in each axis about the optical axis. An edge is a nonempty pixel with at least one immediate horizontal or vertical neighbor that differs by more than 10% of the smaller reversed depth plus a small tolerance. Blank depth next to a solid also qualifies.
- An absent triangle is a hole. Empty reference regions can include sky and geometry missing from replay. They have their own counts and do not enter the main denominators.
- The test excludes invalid or far-plane depths, triangles crossing the eye near plane and individual triangles spanning more than 2,048 clipped pixels in either dimension. The two controls share those exclusions. No mask, dilation, sky substitute, motion history or eye-to-eye transfer fills a hole.
- The reference is a useful check on correspondence, with its own possible omissions. This sample contains repeated locations, several camera offsets, different builds and different target sizes. These measurements describe geometry. They cannot establish the rate of visible glitches or predict speed. They do not test the physical headset.

### Can smooth regions safely replace stereo geometry?

The optional patch test makes its decision using the reconstructed image alone. It starts with the guarded depth mesh. A sample qualifies only if every pixel in a square around it has a depth and the farthest depth is at most 1.05 times the nearest. A window touching the outside of the image fails. The independent eye enters only when scoring that decision.

| Required square | Coverage of visible geometry | Match among accepted pixels | Large error among accepted pixels | Worst view, large error |
| --- | ---: | ---: | ---: | ---: |
| One pixel | 81.57% | 93.59% | 1.15% | 6.89% |
| 17 × 17 | 51.09% | 98.81% | 0.017% | 1.90% |
| 33 × 33 | 36.00% | 99.71% | 0.0001% | 1.33% |

The first three numeric columns are independent medians across the same 68 views. A large error exceeds the larger of 14 cm and 6% of the reference depth, in either direction. Coverage uses all nonempty reference pixels as its denominator. Match and error here use only the accepted nonempty pixels. Windows are in eye pixels, so their angular width varies with the capture. The 33-pixel rule covered between 0.45% and 51.24% of individual views. Even with that rule, 17 views had large errors in over 0.1% of accepted pixels.

One Kaineng flight illustrates the problem. The 17-pixel rule accepted 2,264,833 pixels with nonempty reference geometry. Of those, 43,047 differed substantially. The 33-pixel rule still accepted 19,846 large errors among 1,491,483 pixels. At one accepted point on the edge of a moving wing, reconstructed depth was 10.86 m and the independently rendered eye saw a surface 172.98 m away.

In that saved view the projected silhouette of the body aligns much more closely than the two wings. A nearby surface can be entirely consistent within the desktop image while the stereo renderer has the actor in a different pose. The comparison cannot by itself establish the cause of that difference, which pose is newer, or what the final composed image showed. Rendering both eyes from one coherent animation sample and excluding moving silhouettes from source substitution remain important. A large smooth patch alone cannot certify a fast path. Coverage is also a pixel count. It does not predict savings on draw calls, material preparation or lighting.

### Why depth agreement is necessary but insufficient

A particle can change the finished color without writing depth. For a ray through a wing effect, the depth may describe grass behind it. Moving those colors at grass depth puts a wing-shaped patch on the ground. Newer desktop frames can also contain an actor at a new position. Applying all of those colors to an older stereo mesh risks showing the actor twice.

A useful hybrid should distinguish opaque input from effects, check visibility and surface identity, and keep real geometry for the parts of each eye that the source camera cannot describe. Substituting the full composed desktop image for an eye, or stretching color into a hole, fails that standard. This experiment changes no player setting or rendering path.

## Reproducing the measurement

In a test build, build the `SourceProjection` target and run `SourceProjection.exe --test`. The self-test needs no GPU, game or recordings. To use private local frame captures, pass individual `NN-E-native-depth.f32` files in the desired order. Each needs the matching `NN-0-depth.f32`, an `eyes.tsv` pose and a matching `NN-E-native.ppm` or `NN-E-final.ppm` header for dimensions. Supply the original unmodified files. Only the PPM header is read. The current reader accepts dimensions from 2 through 4,096.

The tool prints two rows per input with a one-based input number, eye, guard flag and raw counts. It emits no image, location, filename or timestamp. Compare the same input number with guard on and off. Divide `match`, `missing`, `tooNear` and `tooFar` by `valid`, `centerMatch` by `center`, `edgeMatch` by `edge` and `overEmpty` by `empty`. Skip a ratio if its denominator is zero. Compute percentages before taking the median of the per-view values.

For the patch test, add `--patches` before the input paths. Each input yields three rows with window radius 0, 8 or 16. Divide `retained` by `valid` for coverage, `match` by `retained` for agreement, and the sum of `tooNear` and `tooFar` by `retained` for large errors. Exclude views with zero accepted pixels from the last two ratios. The separate `overEmpty` column counts accepted projections where the reference had no depth. The self-test checks the sliding window implementation against an exhaustive square scan, including holes, borders, sloped depths and a sharp discontinuity.
