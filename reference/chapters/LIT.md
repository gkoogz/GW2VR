# LIT-01 | How an opaque eye chooses its lighting route
> player | LitStereo draw holesOnly carryLight separated restFor LIGHT_FIRST OpaqueBeforeRefraction | EYE-01 EYE-09 LIT-02 LIT-04 LIT-05 LIT-11 FX-01 LAB-01
@a P tests/LabEyes.h 57-59,127-130,1353-1361,1808-1845
@b P tests/LitStereo.h 4382-4415,6636-6699,6712-6740,6769-6789
@c P tests/LitStereo.h 610-624,3733-3741,3996-4026,4241-4268
@d P tests/LitStereo.h 242-271,525-536,5555-5594
@e P tests/LitStereo.h 6947-6972,7054-7073,7087-7106,7213-7234
@f P tests/SurfaceLight.h 6-39
@g P CMakeLists.txt 173-193,1180-1195
@h P tests/LabEyes.h 1867-1882,1894-1899,1944-1954

## Read the inputs in their own units

CODE.request[a] The shading variable starts at solidSurfaces, value 3. In solid mode Eyes requests filling and holesOnly, can supply a writable recovery depth and selects OpaqueBeforeRefraction when the replay reports refractive inputs. Every lighting attempt here requires a world and source depth. The existing target already contains native materials.

CODE.gates[b] LitStereo.draw validates ownership, dimensions, one sample and array element, finite pose, ordered tangents, positive lens and finite zFar above 0.08. Source and native depth must both read as R32_FLOAT at their respective sizes. Target and source color must differ in resource identity. Unsupported color formats, including packed HDR10, return false.

CODE.transfer[b,c] The target can be 8-bit sRGB in either channel order or float16 RGBA. Plain 8-bit source uses mode 1, decoding the display transfer explicitly. An sRGB source view already supplies linear samples. A float16 source headed for an 8-bit target selects mode 2 and compresses peaks above 0.75 with a shared RGB scale.

CODE.receiver[b,c] In holesOnly with unseparated color a positive native depth causes discard. Separation permits lighting an existing surface too. The stronger carryLight route requires holesOnly, separation, an 8-bit destination, mode 1 and successful gain preparation. It copies native material for sampling. Without a measured reference it runs an eye-local measurement.

## Understand the second depth buffer

CODE.first[c,d,e] A leading shader and lightTwoPass permit restFor to supply a separate D16_UNORM surface. It clears to zero. The leading pass writes one on completed pixels with ALWAYS. An estimate-dependent pixel lacking usable recalled light can discard. The subsequent EQUAL test against the fullscreen triangle's zero depth permits work where the first pass left zero.

CODE.optional[d,e] This mark surface never substitutes for native geometry depth. Failure to obtain it leaves a one-pass shade and invalidates scenery reuse. A missing specialized opaque program leaves the general program available. Allocation refusal at one size has a retry counter. A valid lighting draw can finish through several shader combinations.

LIMIT.build[d,e,f,g] The surface_light family has a flag test but its availability is constant false in the ordinary player branch. Separate motion or test definitions enable those programs. A measured dense recovery route in the player does not prove that a laboratory lighting specialization ran.

CHECK.route[a,b,h] With a valid separated solid fixture, keep native geometry and invalidate only the source depth format. Expect no successful lighting flag, no guarded refraction or projected effect pass and no finish curve from that call. If the eye remains partially visible, inspect the already drawn native target before blaming presentation.

# LIT-02 | Neutral replay and the lifetime of a measurement
> player | NeutralLight ShineInput measureReference sameCapture taggedDepth decoded neutral | CAP-01 EYE-04 EYE-06 LIT-01 LIT-03 LIT-08 HIST-01
@a P tests/NeutralLight.h 9-51
@b P tests/NativeStereo.h 1251-1281,2590-2602,2778-2799,3256-3287
@c P tests/LabEyes.h 1353-1359,1611-1659
@d P tests/LitStereo.h 134-141,335-351,4652-4664,4702-4713
@e P tests/LitStereo.h 5382-5449,5453-5492,5513-5553
@f P tests/LitStereo.h 75-104,4478-4496

## Make the native material observable

CODE.neutral[a,c] A neutral map replaces a view-dependent light input during replay. The intensity starts at 0.15, accepts finite changes clamped to 0.03 through 0.5 and exposes the byte-rounded value to lighting. get requires an immediate context, dimensions no larger than 4096 and area at least 512 squared. It clears BGRA8 UNORM to equal RGB with zero alpha.

CODE.binding[a,b] Screen inputs have priority. For recognized light slots 14 and 13 the binder requests neutral dimensions from the call. A size change can replace the cached map. An auxiliary view can be kept alive while binding a differently sized primary. A null substitute remains null in that bind and cannot increment neutralBinds. Check both dimensions and bindings on unexpectedly dark material.

CODE.view[b,c,e] Eye zero initiates measurement for solid lighting with separation or pose draws. The callback replays the primary at identity orientation, zero displacement and the source lens limits on the requested target grid. It excludes history and supplemental overlays. Source tags can own separate depth. A captured reference can also preserve primary depth for rolling comparisons.

## Decide whether two observations really match

CODE.identity[d] Reference.belongsTo requires the separation state, both nonnull matching world and depth views, and sameCapture. That test compares sequence, capture time, generation, map, source dimensions, far distance, lens tangents and bytewise camera position, front and up. Reference.matches additionally requires separation. Equal image contents alone cannot secure a hit.

CODE.resize[b,d,e] The separated route requires a plain 8-bit world and an 8-bit sRGB target. prepareGain checks the target grid and format before measured can short-circuit. Replacing the gain resources clears the reference and neutral pair. A changed target can therefore invalidate reuse even with identical capture identity.

CODE.combined[e] A combined picture needs explicit tracking permission. Its shortcut requires matching tagged depth at target size. A fresh callback must return R32_FLOAT_X8X24_TYPELESS depth. This establishes moved-actor coverage without claiming an independent separated lighting measurement.

CODE.sequence[e,f] For a new separated reference the path can mark mixed pixels, adapt highlights, choose lamp lighting and measure gain. Plane support allows reduction and archive recording. A lamp-mode transition invalidates the archive, full memory and prior estimate eligibility. A valid tagged reference retains neutral material. Compatible typeless RGBA storage can also expose a decoded sRGB view.

CHECK.repeat[c,d,e] Count callback invocations across equal consecutive requests, then change only a camera component or the source view identity. Expect a hit followed by a fresh callback. Also test a second eye of different dimensions. Do not assume a single left-eye invocation ensures equal-sized gain resources on the right.

# LIT-03 | Estimating exposure, ambient light and receiver normals
> player | gainHit measureGain measureColumns LightingFit ambient tile exposure ROW_GAIN | LIT-02 LIT-04 LIT-07 LIT-08 TIME-01
@a P tests/LitStereo.h 386-389,2646-2689,2720-2766,2870-2892
@b P tests/LitStereo.h 2690-2708,2901-2959
@c P tests/LitStereo.h 119-120,4652-4708,4714-4753,5481-5491
@d P tests/GainColumns.h 7-13,19-61
@e P tests/LitStereo.h 2767-2847,2961-2974
@f P src/LiveSwitch.h 18-31,45-52

## Match the same piece of geometry

CODE.grid[a,c] Gain, ambient and receiver fields are three float16 RGBA images at ceiling width and height divided by eight. Their lattice covers the target grid. Each sample maps into the source dimensions, which can differ substantially. The ordinary neutral fit samples an eight-by-eight pattern. The ordinary nonneutral fallback uses four by four.

CODE.pivot[a] The neutral path samples center reversed depth plus two opposing diagonal pairs at two-pixel offsets. If the diagonal interval endpoints agree within 4.8 percent of their midpoint and the pivot differs by over 5 percent, it substitutes the midpoint. Otherwise a valid pivot can provide the normal. A valid pivot converts to normalized source distance as 0.08/(zFar·pivot).

CODE.accept[a] gainHit excludes marked pixels, samples at or beyond 0.998 and depths differing by at least 5 percent of the reference. It transforms the point to the measuring eye, requires forward distance over 0.08, in-bounds UV and native depth times distance within 0.0008 of 0.08. Both colors must be finite and the brightest raw channel at least 0.003.

## Read all three outputs

MATH.gain[a,b] Per channel add log2((lit+0.006)/(max(raw,0)+0.006)) clamped to −2.7 through 3.5. With known lamps the raw term first passes through underLight. Under three accepted taps the function returns before assigning gain. Otherwise it averages the logarithms and stores reference distance in metres in gain.w.

CODE.residual[a,b] A usable neutral normal and supported lamp range can admit four interior comparisons at indices 18, 21, 42 and 45. With multiple owned comparisons the shader estimates a correction from measured versus predicted illumination. Agreement uses the cross terms of normalized residuals. Inconsistent differences or a small correction suppress this extra gain.

CODE.ambient[b] Receiver alpha holds mean raw luminance. Ambient RGB is mean scene color. With at least eight neutral hits, variance and covariance measure how much of the material variation survived. If lit variance remains substantial relative to scaled raw variance, the weight is reduced. A flat target can thus behave differently from a simple multiplicative exposure.

## Check alternate implementations

CODE.columns[c,d,e,f] Neutral work prefers compute for both axes between 1024 and 4096 inclusive when its complete dispatch is valid. Groups of 32 by 8 threads cooperate over columns. Output writes come from lane Y zero. Without that route the pixel path can reuse identical source rows where 8 times target height reaches 15 times source height. Batched gain starts disabled.

CHECK.threshold[a,b,c,d] At 10 metres, 0.008 is the agreeing native depth. Change it to 0.0082 and the product misses by 0.002. Check that this tap drops out. For a neutral cell with only two other successes, expect no fitted gain distance on either dispatch path. A retained normal alone is insufficient evidence of a valid fit.

# LIT-04 | Matching each eye receiver to the source picture
> player | lightEye receiver resolveScene agrees slope sampleWhole margin fineTexture | EYE-03 LIT-01 LIT-05 LIT-06 LIT-07 FX-01
@a P tests/LitStereo.h 536-545,572-609,3704-3742,3813-3857
@b P tests/LitStereo.h 2529-2555,2975-3033,3916-3961
@c P tests/LitStereo.h 3313-3403,3968-4001,4171-4222
@d P tests/LitStereo.h 3449-3485,3679-3698,6723-6727
@e P tests/LabEyes.h 1838-1845

## Reconstruct a physical point

MATH.ray[a] lightEye interpolates signed tangents from left to right and top to bottom. The vector has local Z of −1. Rotate it by the eye quaternion without normalization. At positive native reversed depth d, the capture-space point is origin + ray·(0.08/d). Normalizing here would substitute radial range for forward distance and distort the edges.

MATH.project[a] Set z to negative capture-space Z. Ordinary forward projection uses UV = 0.5 + (0.5/tanX, −0.5/tanY) times point.xy/z. readZ addresses normalized source depth inside a half-open unit square. For finite receivers agrees requires depth strictly between zero and one and axial error at most max(0.015 m, 1 percent of z).

CODE.hole[a,e] Missing native depth can enter resolveScene. A forward ray starts at its direction-only projection. A far seed from 0.998 through 1.01 can represent sky only on an empty pixel. Otherwise an optional closer seed precedes three displaced lookups. Each uses a depth estimate from the preceding observation. A superseded pose, inconsistent final distance or residual over 0.75 source pixel on either axis rejects the solution.

## Estimate how much of the picture belongs here

CODE.slope[b] planeSlope uses neighbors in reversed depth, favoring consistent two-sided differences, choosing the smaller change at a break and accepting one-sided evidence where possible. Receiver transforms two local tangents through the eye rotation. Their cross product supplies a normal. Projected differentials dx and dy express the source footprint of one eye pixel.

CODE.incidence[b] A small minor axis increases detail below one texel and coarse uncertainty below 0.10. Near-tangent viewing can further increase uncertainty. Where the plane fit is usable the shader corrects axial distance to the source texel center before recomputing agreement. This protects sloped surfaces from off-center sample errors.

CODE.sample[c,d] The whole-sample shortcut needs the decoded view and suitable flags, bounded footprint, four valid in-range neighbors, agreement at all four adjusted distances and no mixed tap. Otherwise sampleReceiver can accumulate up to four groups of four taps. It accounts for coverage and rejects effect-contaminated samples. Missing weight can revoke a tentative match.

CODE.detail[c,d] fineTexture compares native material at the center with a depth-checked local average. The ratio is limited to 0.33 through 3 and mixed by detail. With extension enabled the last 0.035 of normalized source margin blends toward an independent estimate. A valid center color alone gives little protection against an incorrect footprint.

CHECK.incline[a,b,c] At 2 metres a 0.019 metre error passes basic agreement while 0.021 fails. Repeat on an inclined plane and inspect centerZ before assuming nominal z controls the result. A seam varying with subpixel motion warrants checking plane correction and mixed taps before widening the tolerance.

# LIT-05 | Filling a missing surface with a depth-writing winner
> player | scatter footprint InterlockedMax candidates resolveCoverage recoverVS repairedPerMille | LIT-01 LIT-04 LIT-06 FX-01 HIST-01
@a P tests/LitStereo.h 6675-6683,6736-6752,6792-6828,7216-7231
@b P tests/LitStereo.h 1734-1787,1788-1842,1846-1906
@c P tests/LitStereo.h 1926-1969,1977-2024,3850-3857
@d P tests/LitStereo.h 5986-6004,6259-6289,6302-6335
@e P tests/LitStereo.h 546-569,1191-1198

## Admit depth recovery separately from relighting

CODE.resources[a,d] Recovery requires holesOnly, both source dimensions above one and a target-sized writable depth view on the resource sampled as native depth. Preparation creates a GREATER depth-write state. Dense scatter further requires the request flag, at most 4096 squared source pixels and a target-sized R32_UINT candidate image. A missing dense resource can leave the older recovery route available.

CODE.project[b,e] The 16 by 16 compute groups consider each source texel. Ordinary candidates need source axial distance at least 0.08 metres, normalized depth below 0.998 and no excluding foreground effect. sourceToEye subtracts eye position and applies inverse rotation. Reject nonfinite or too-near eye axial distance and centers outside the eye.

MATH.margin[b] For eye distance w, a destination must have reversed depth below 0.08/(w+max(0.06,0.025w)). At two metres a native surface at exactly 2.06 metres has not cleared that strict mathematical margin. A zero-depth pixel is open. Marked eye-owned edges can suppress replacement of existing depth while still permitting a clear pixel.

## Assign one source address to each destination

CODE.footprint[b] The upright fallback size is clamped to one through three eye pixels per axis. Consistent inverse-depth neighbors can rotate and shear half steps. A one-sided step can extend a bounded distance on the missing side. A well-oriented plane can be rejected from behind. The center is proposed separately. The surrounding search reach is capped at four pixels per axis.

MATH.key[b] Low bits store the linear source index using at least one bit. High bits store a positive quantized rank from saturate((14−log2(w))/18). InterlockedMax prefers nearer depth bins and then the larger source index on ties. An all-zero key is reserved. At 4096 by 4096 the split is 24 address bits and eight rank bits.

CODE.resolve[a,b,c] The pixel pass decodes the winner and reconstructs the footprint again. It blends linear colors only toward joined neighbors, checking a diagonal against a plane prediction. It interpolates inverse axial distance and emits 0.08 times that value as depth. A scatter winner also inhibits the ordinary material carry branch when its flag is active.

CODE.grid[a,c] Successful dense resolution disables the older grid. Otherwise a valid recover target draws a coarser triangulation after lighting with stride at least two, increasing for large sources. It rejects far or discontinuous triangles, biases surviving geometry farther and checks depth, effects and superseded poses again per pixel.

CHECK.counter[a,d] Compare a forward wall with a cutout against the same wall behind a closer native pixel. Inspect candidate address, written eye depth and displayed color separately. The optional occlusion query is polled without flushing and starts no more often than every 1500 ms. A per-mille value can describe an earlier eye pass or be invalid after resizing.

# LIT-06 | Protecting foreground silhouettes and revealed ground
> player | mixedPixels markMixed cleanReceiver eyeOwnsEdge joinMeasured silhouette foreground ghost | LIT-03 LIT-04 LIT-05 LIT-07 FX-01
@a P tests/MixedPixels.hlsli 5-43,50-98,102-117
@b P tests/LitStereo.h 1093-1138,5302-5333,5448-5450,6736-6740
@c P tests/LitStereo.h 1849-1857,1891-1905,3341-3375,3394-3402
@d P tests/LitStereo.h 3488-3522,3527-3589,3590-3641,4045-4048
@e P src/LightMemory.h 37-59
@f P src/HiddenJoin.h 20-24
@g P tests/LitStereo.h 6716-6721,3679-3697,3924-3934

## A depth sample and its color can disagree

CODE.mask[a,b,e] With valid plane support, a compute program and cleanEdges, markMixed creates an R8_UNORM source-sized mask. It encodes a three-bit integer divided by seven. Reading above 0.5 tests the high bit for suspect color. The two low bits address whether recovery may displace the eye's own geometry. Confusing these tests changes both halos and hole filling.

CODE.far[a,b] On the farther side of a depth break the test compares four neighbors against center depth minus 4 percent and twice the estimated opposite slope. A verified receiver can have alpha 254/255 from separation. The marker clears the high bit near this code when the ownership input is supplied. The world binding itself depends on frame.ownEdges and its switch.

CODE.shape[a,c] A nearby reference-depth match gives low code three. For a broken depth pattern the shader also looks for straight, bent or area support among axial and diagonal neighbors. eyeOwnsEdge can protect code three immediately, or find support among native gathers for other codes. The propose function still allows filling untouched depth.

CODE.samples[a,c] A mixed tap blocks the whole-sample shortcut. The broader receiver path counts its weight as tainted, excludes it where relighting is possible and otherwise scales it by 0.005. When clean support is too small relative to tainted weight, cleanReceiver searches sixteen locations with slope-corrected depth and effect checks. This can yield a replacement or leave relighting necessary.

## Join an estimate to real lighting

CODE.reveal[d] On an independent, unmatched receiver inside the source lens with a nearer source occluder, joinMeasured can adjust the estimated color. It rejects a degenerate footprint and weak incidence. Strength fades between 25 and 40 metres. Nearly level ground with a small foreground separation also gets reduced influence.

CODE.rings[d,f,g] With fixedJoin enabled the search samples rotated rings with inner radius 3.5 source pixels when mixed marks are active, otherwise 2.5, then 6 and 15. Turning off fixedJoin sets towardOutline and can redirect the final samples. Accepted taps require both the expected native neighborhood and matching game depth. A weighted color ratio is clamped to 0.3 through 3.

CODE.subpixel[g] A different early path can keep partially covered source color when predicted separation of the depth extremes is small. It requires independent support, distance above one metre, sufficient lens margin and the whole-sample flag. Its share falls with projected drift over 0.08 through 0.45 eye pixel.

CHECK.parallax[a,c,d,g] Use a bright narrow post in front of dark paving. Compare a pure turn with lateral translation, keeping scene identity fixed. Track the high bit, low code, candidate and final receiver. A bright fringe already in accepted taps suggests mixture. A correct dark sample followed by a bright extension points toward the join or relighting path.

# LIT-07 | Extending light beyond the desktop camera
> player | relight lightWeight planeEstimate archiveEstimate LightingHistory observeReceiver haze | LIT-03 LIT-04 LIT-06 LIT-08 LIT-10 HIST-01
@a P tests/LitStereo.h 3038-3100,3117-3273,4025-4047,4062-4079
@b P tests/PlaneLight.hlsli 59-107,111-181,183-229,234-317
@c P tests/LitStereo.h 4429-4476,5516-5521,6727-6736,6752-6755
@d P tests/LightArchive.h 12-31,35-93
@e P tests/LightingHistory.h 9-64
@f P tests/LitStereo.h 2599-2640,3650-3667
@g P tests/PlaneLight.hlsli 9-57
@h P tests/LightMemory.hlsli 61-67

## Estimate illumination on current native material

CODE.base[a,h] plainAt starts from eye material and can apply modeled lighting at the current point. relight works on residual exposure. At full outer light boundary it returns saturated base material immediately. Else it divides available weight between local and less view-dependent estimates according to incidence. Donor positions use gain distance times the source cell ray.

MATH.local[a] The receiver plane tolerance is 0.025 + 0.005 times donor distance + angleTolerance times separation. Donor normal and reciprocal plane agreement increasingly matter away from the hit. A nearby point on the other side of a corner can thus contribute less than a more distant coplanar point. Search scales progress through levels below six until support suffices.

CODE.plane[b,c] Reduction clears structured integer accumulators, gathers coarse gains, refines them with weights reduced for deviations and settles a typical-light model. Plane bins use a rounded world-normal direction, offset and material luminance. Both recording and retrieval require alignment at least 0.94 and offset in [−80,79). Interpolation uses neighboring offset and luminance bins.

CODE.remaining[a,b] Near the aperture edge broadContinuation tests whether a local deviation persists inward before substituting the plane prior. Unfilled weight can use nearby bodyLight, then typicalLight with range, elevation and facing. Final exposed color is (raw+0.006)·2^exposure−0.006. Inconsistent ambient corrections and fine detail reduce the ambient blend.

## Separate two older sources of evidence

CODE.archive[b,c,d] LightArchive holds four layers of gain and receiver data. A compatible older observation needs increasing sequence, same generation, map and dimensions, nondecreasing capture clock, elapsed time under 3200 ms and distance below 32 metres. Recording skips intervals below 100 ms and similar views below 650 ms with forward dot above 0.966 and displacement below 2 metres.

CODE.donors[b,d] archiveEstimate projects into those older views, checking coverage, angle and aperture edge before four local gain samples. Facing below 0.95 rejects a donor. Plane separation, material luminance discrepancy and age reduce support. Age fades from 1450 to 3200 ms. This path contributes exposure to current material.

CODE.picture[a,e,f] LightingHistory instead retains recent and baseline color and depth. Usability requires an older sequence on the same generation, map and grid, at most 750 ms old and less than 6 metres away. For a suitable unmatched receiver, observeReceiver requires more than half the filtered weight after slope-corrected depth agreement. An older baseline can fill the remainder.

CODE.air[a,f,g] Atmospheric bins gather finite distant observations beyond max(20 metres, 0.10·zFar). The shader measures square-root color mean and variance. Distant extension can use confidence and spread to constrain the result, with horizon assistance above 0.78 of far range. This estimate cannot reconstruct unseen texture.

CHECK.age[d,e] At equal dimensions, same map, increasing sequence and one metre displacement, compare 750 and 751 ms elapsed. The recent color observation loses eligibility while the gain archive can remain usable. Repeat with a different generation. Both old sources must fail compatibility even if the camera pose is identical.

# LIT-08 | Decoding the sun and placing local lamps
> player | NormalCapture LightField TrueLight lamp grid cone LightPatterns authored normal | CAP-01 BUS-01 LIT-02 LIT-03 LIT-09
@a P tests/LightField.h 16-73,90-137,176-228,238-278
@b P tests/LightField.h 288-323,324-353,354-399
@c P tests/LitStereo.h 5163-5169,5180-5197,5220-5241,5254-5266
@d P tests/LampInsert.h 11-34
@e P tests/TrueLight.hlsli 10-35,104-196
@f P src/LightPatterns.h 9-31
@g P src/LightPatterns.cpp 8-52,90-114
@h P tests/LitStereo.h 5448-5473,6960-6964

## What the captured constants establish

CODE.observe[a,b] NormalCapture.observe examines the first pixel constant buffer, output, normal and depth views, exact dimensions and supported formats. It stages a 56-row source block. Matching requires the actual destination texture. resolve attempts a nonblocking read. Without a decodable block it drops the ticket's normal image. Draw count alone gives no valid lighting model.

CODE.decode[a] LightField checks reciprocal dimensions, intensity scale, projection coefficients, camera basis and ambient ranges. LightField.fits requires each half-lens tangent within 0.3 percent. The ordinary directional case checks sun vector length and agreement of separate direction rows. A sunless case can pass with nonnegative color and nontrivial ambient evidence.

CODE.lamps[a,b] Lamp collection checks the same destination and a one-plus-one additive or reverse-subtractive blend. It handles 352-byte point and 432-byte cone blocks, preserving the operation's sign. Other blended shapes increment a separate count. Overflow past 512 recorded lamps prevents a trusted list. Zero recorded lamps can still yield lampsKnown when the prerequisites hold.

CODE.selection[a,b,c] Decoding validates finite positions and color and bounded positive reach and falloff. Over 128 lamps, nearestLamps partitions by distance to center minus reach, fading retained colors against the cutoff across 120 game units. The eye path needs both known flags, a compatible field, valid planes, light input in BGRA8 UNORM and successful resource setup.

## Evaluate the fit at a native point

MATH.grid[c,d,e] World position uses the captured camera plus the right, up and negated forward contributions times 39.3700787 game units per metre. Two grids each contain 32 by 32 by 16 cells, with sides of 160 and 640 game units. A sphere enters a cell only when squared closest distance is below squared reach. Four words encode 128 membership bits.

CODE.shade[e,h] The shader takes the first containing grid, enumerates set bits and multiplies distance, facing and cone responses before adding signed color. Ambient uses three affine normal rows. Sun contribution depends on facing and shadow reach. A supplied normal decoded from RGB needs squared length within 0.02 of one. Otherwise shading uses the transformed geometric normal.

CODE.pattern[b,c,e,f,g] Cone images can populate up to 32 distinct entries in four columns of 256-pixel tiles. An admitted projector needs finite bounded rows and a usable denominator row. Matching lamp and projection counts enable atlas use. The shader clamps projected coordinates to half-texel interiors before applying tile scale and offset.

CHECK.missing[a,b,c,h] Compare a valid frame with zero lamps against a frame whose lamp readback failed. Both may expose an empty vector. Only the former has affirmative evidence for lampsKnown. Check true-light selection and subsequent invalidation before attributing a visible brightness change to the lack of point lights.

# LIT-09 | Shadow maps, distance response and moving highlights
> player | SunShadow trueShadow cascades worldMoments clearResolve Specular adaptShine | LIT-02 LIT-03 LIT-08 FX-01
@a P src/ShadowDepth.h 25-52
@b P src/ShadowDepth.cpp 79-138,141-190,192-222
@c P src/ShadowDepth.hlsl 24-61
@d P tests/LightField.h 214-227,296-312,328-348
@e P tests/LitStereo.h 5122-5160,5194-5220,5268-5299,5453-5473
@f P tests/TrueLight.hlsli 39-101,107-120,204-228,244-316
@g P tests/Specular.hlsli 14-82
@h P tests/LitStereo.h 89-104,5066-5120,5448-5454
@i P src/LightMemory.h 75-85

## Convert source shadow evidence

CODE.input[a,b,d] NormalCapture takes the near sun view from t11 and a far view and addressing evidence from t15. SunShadow recognizes R24 depth in typeless storage and a separate square R32G32_FLOAT far texture in multiples of 1024. Conversion admits either independently, requires an immediate context and matching devices, and produces a private R16_UNORM atlas.

CODE.phase[a,b,c,d] Near widths of at least 4096 can use factor two with halfShadow. With an eligible projector snapshot and cascade geometry the compute shader selects a sampling phase using translation in texels. Within 0.0625 of an integer and below the magnitude guard it uses parity. The matching CPU projectedOffset correction adds (0.5−phase)/dimension. Unqualified offsets keep their original translation.

CODE.far[a,b,c,f] The last 1024 rows reserve space for the world map. The shader averages source moment pairs and stores mean and square root of nonnegative variance in adjacent 1024-wide halves. farReaches reconstructs second moments, interpolates them and derives a variance-based visibility. Missing world evidence yields full far reach. LitOutside, Wrap and Clamp have distinct boundary handling.

CODE.near[e,f] Close support needs an integral cascade count from one through four and near rows. The shader weights overlapping cascades by perpendicular distance and forward position. Each uses a clamped three-by-three comparison kernel with separable weights 1,2,1. Remaining support falls through to the world map. A sunless field suppresses direct sun independently of local lamps.

## Keep illumination and view dependence separate

CODE.haze[e,f,i] The response fit samples every eighth pixel at offset four, rejecting disagreement with neutral depth, nonfinite colors and clipping. It accumulates five products in 24 logarithmic distance bins. clearResolve retains 0.9 of prior sums when the generation still matches. underLight applies the resulting correction in encoded space, fading modeled reach from 64 percent of the limit to the limit, normally 140 metres.

CODE.center[h] ShineInput removes the signed scene half-offset along the rotated eye axis before projecting displacement on the captured basis. adaptLight needs separation, a valid field with directional light, matching BGRA8 light and normal inputs and no previous observer adjustment. A successful dispatch replaces frame.world and marks observerLight before gain fitting.

CODE.highlight[g] adaptShine checks depth coincidence, normal length, facing, view displacement and nontrivial unsaturated light alpha. It compares predicted original specular intensity to recorded alpha, fading confidence across one to six byte codes. The viewer correction is bounded by recorded strength and the sun-colored residual. It preserves source alpha.

CHECK.distinguish[b,c,d,g,h] For a flickering shadow hold viewer displacement constant and inspect near-map phase and corrected projector together. For a displaced glint hold the atlas constant and vary only the observer center. A saturated light alpha should leave the source highlight unchanged. Neither test establishes a general replacement for the game's shader.

# LIT-10 | Which light estimates can survive a new eye pose
> player | LIGHT_HALF Halves surfaceGuide halfEstimates settleEstimate lightMemory recallLight keepGlide lastingEstimates | LIT-03 LIT-04 LIT-07 LIT-11 EYE-03
@a P src/LightMemory.h 16-21,65-75
@b P src/LiveSwitch.h 18-31
@c P tests/LitStereo.h 4497-4549,4553-4604,4607-4651
@d P tests/LitStereo.h 5417-5424,5453-5461,6769-6771,6927-6945
@e P tests/LitStereo.h 6971-7049,7138-7163
@f P tests/LitStereo.h 3959-4018,4050-4055,4224-4236
@g P tests/LightMemory.hlsli 7-57,61-91,94-124
@h P tests/SurfaceGuide.hlsli 10-63

## A separate grid for difficult receivers

CODE.modes[a,b,c,d,e] With carryLight, planes and eye index below two, optional lightMemory takes precedence if prepared. It starts disabled. Otherwise Halves needs both programs and halfEstimates. The two eyes each get an RGBA16 float light target and single float depth at ceil(width/2) by ceil(height/2). Failure of the spare alone loses guidance. Allocation refusal sets a 400 call countdown at the same size.

CODE.phase[f,g] LIGHT_HALF evaluates independent receivers still needing light through failed agreement, positive coarse weight or margin below .035. At step two, integer (step−1)/2 selects the upper left pixel of each block. Positive tags save native depth and a componentwise log2 ratio of (lit+.006)/(plain+.006) limited to ±8. plainAt can already include lamps.

CODE.fresh[e] A known grid needs the same capture, layer and exact four eye tangents. lastingEstimates selects absolute quaternion dot above .9945 and displacement under one metre. Otherwise bounds are .99985 and .03 metre. A miss renders new estimates then restores the full viewport and program.

CODE.guide[d,e,h] A reference change sets prior only for known adjacent sequences on the same map, generation, far plane and lens with increasing capture time at most 180 ms apart. A lamp mode change clears it. With surfaceGuide, matching layer, tangents and spare storage, the old side can guide the replacement with glide exp(−elapsedMs/95).

CODE.tag[h] Alpha holds half bits starting at 0x0800 encoding nine levels per world normal component and 32 levels of square root material luminance. Four prior taps lose weight for excess plane or axial error, differing normals or luminance. Mean squared log ratio change of 2.5 or more cancels guidance. Coverage at most .08 does likewise.

## Applying history to the current material

CODE.recall[c,e,g] recall maps current hits to the older eye with forward positive Z. Backwards time, age above 1.5 seconds, map, generation or source dimensions changing and invalid camera deltas invalidate the side. Constants use b1 and samples t38 and t39. Hits need Z above .08 metre and UV inside the older lens.

CODE.weight[f,g] Each bilinear share needs positive alpha and absolute error in depth × Z / .08 from unity below .012 + min(.10,4 × slope slack). Total support must exceed .12. The shader exponentiates the average ratio against fresh material and saturates. This can keep a moving texture sharp even under slowly changing estimated light.

CODE.memory[c,d,e,g] The optional Memory path instead alternates two stored pairs per eye. leaves avoids replacing an identical sample and can defer the second eye still holding the preceding sequence. New full size contributions reduce each block to tagged taps above 98 percent of the largest valid reversed depth. The second depth component tracks nearby measured support. Glide decays over .35 second and confidence over 12 seconds, subject to recall expiry.

CHECK.support[d,e,f,g,h] Compare a matched interior pixel and an unsupported border on an odd sized target. Only the latter should require the half estimate here. Drive support just below .12 and expect estimation again. Skip a sequence and check that the old surface tag cannot guide the new grid even with identical poses.

# LIT-11 | Reusing an entire patch of lit scenery
> player | LightSchedule SurfaceLife sceneryLighting LightKey sceneryMask LightPacing recordScenery readScenery | LIT-01 LIT-10 EYE-06 TIME-01 HIST-01
@a P src/Settings.h 119
@b P src/Addon.cpp 556-567,841-854
@c P tests/LabEyes.h 1702-1727
@d P tests/NativeStereo.h 187-194,3161-3167
@e P src/SceneryTime.h 12-32,37-82,93-147
@f P src/SceneryLight.h 107-140,167-221,223-265
@g P src/SceneryLight.hlsli 24-50,52-98
@h P tests/LitStereo.h 7054-7064,7087-7105,7130-7137
@i P src/SceneryPacing.h 26-60,65-118

## When the renderer may try

CODE.request[a,b,c,e] sceneryLighting starts at zero for EveryFrame. Scene or Adaptive needs at least medium resource supply at configuration or refresh. The first eye requests the pair policy only for a solid view with separated lighting, outside menus, with two pass enabled and light memory off. Audit builds can override it.

CODE.trial[c,i] Adaptive starts measuring repeated captures. A new capture boundary with five or more repeats and nine timing samples can enter Reuse. At 1800 ms five samples suffice. Matching trial serials isolate phases. Less than one repeat in four after 24 observations, too few timed samples or two insufficient median improvements can trigger Wait with delays from 1.5 to 12 seconds. The required improvement varies from 2.5 to 14 percent with repeat fraction. Reuse returns to measurement after 15 seconds at a boundary.

CODE.memory[e,f] The sRGB lit image, plain image and R32 depth for both eyes cost 24 × width × height bytes under a 320 MiB ceiling. Allocation failure or a different right eye target shape or format sets a ten second retry barrier. A rate change or adaptive pause invalidates earlier keys.

CODE.life[d,e,f] While marking live draws, retainable opaque scenery without sampled inputs, refraction, bias, skinning, transient identity, movement or effects may preserve alpha while replacing RGB. Other marked opaque draws zero alpha. Material alpha below .999 consequently vetoes reuse of a surface.

## From an eye decision to individual pixels

CODE.route[h] Planning also needs the two pass target, planes and linear sampler with no full memory, pending recovery, steady path, mask, borrowed image or shadeUnmatched. Path bits distinguish opaque stage, scatter, smoothing, lamps, crop and marks. Record copies the lit result and exchanges the plain texture and views with scratch storage.

CODE.key[e,f] Invalid current keys choose Direct. Clock reversal or changes to sequence, capture time, source extent, map, effective generation, path, far distance, lens or eye tangents require Record. Age at least 125 ms, failed camera conversion, translation at least one metre or rotation trace at most 2.9563 also require Record.

CODE.distance[e,g] Read excludes surfaces closer than zero, three or nine metres as age crosses 42 and 84 ms. For changed poses the exclusion also spans at least twenty times the translation. Recovered samples are rejected. Record stores zero for unsafe surfaces including hits within 1.25 metres of the water plane, −2 for empty background and negative surface depth for lighting discontinuities.

CODE.reproject[g,h] An identical pose may reuse exact absolute depth and equal plain RGB. A changed pose needs four prior sky markers or four signed depths within the lesser of 1.2 percent and .08 percent plus twice local depth variation. Negative edge depths fail the latter. Each plain channel change must fit .012 + .22 × min(old,current). Its correction uses prior gain capped at two.

CHECK.boundary[e,f,g,h] At age 84 ms and unchanged pose, compare clean stable surfaces at eight and ten metres. Only the farther one should set done to one through readScenery. A discard leaves the ordinary pass to shade. The left eye reprojected counter alone cannot show how many pixels qualified.

# LIT-12 | What the sky dome remembers and when it forgets
> player | Dome paintSky keepSky SkyGain SkyTiles expiryTicks skyAge SkyEvidence finishedSky | LIT-01 LIT-13 FX-02 HIST-01 EYE-03
@a P tests/LitStereo.h 125-181,537,893-908
@b P tests/LitStereo.h 1200-1247,1248-1321
@c P tests/LitStereo.h 6006-6054,6058-6093
@d P tests/LitStereo.h 6095-6157,6158-6224
@e P tests/LitStereo.h 6685-6710
@f P src/SkyTiles.h 12-38,45-92,95-133
@g P src/SkyEdge.h 50-57

## Put a measurement on a direction

CODE.start[a,c,d,e] With holesOnly, fillGaps and extendSky, updateDome needs mode one, a sequence, capture time, a valid world basis and dome resources. It records camera axes in world coordinates. A repeat with the same capture identity and filter state can collect pending statistics, then returns without painting or advancing the clock.

CODE.layout[b,c] A 3072 × 2048 R32_UINT atlas stores six 1024 square faces. Columns select X, Y or Z as the fixed component. Rows choose positive then negative. For each texel center paintSky forms a direction, dots it against the source camera axes and projects through its lens. Translation does not enter that projection.

CODE.admit[a,b,d] clearSky requires an in bounds finite source depth in [.998,1.01]. A nonseparated frame with effect depth can veto a sample through mask values below one. The center and four axial probes two pixels away must all qualify. Finite world color is optionally adjusted by the finished display curve before quantization.

CODE.measure[b] Each word carries RGB bytes and an age label. A new sample near the aperture boundary gets at least .08 share against a kept one. Between eight and twenty ticks of old age that share approaches one. Every sixteenth location along both axes also maintains an anchor for comparing the direction after absence.

## Time advances with accepted captures

CODE.reset[a,d,f,g] A missing map number can inherit the last map for continuity. First observation, known map change, generation change, nonadvancing sequence or backwards capture time reset storage after the repeat check. A finishedSky change, gap of at least 242000 ms or displacement exceeding max(35,.06 × gapMs) metres also resets atlas, anchors, gains, tint and sparse validity. A gap otherwise advances dome time by at most 2500 ms per update.

CODE.age[a,b,f] Label zero means absent. Labels 1 through 120 use 100 ms ticks. At age 90 ticks the shader moves them to one of 135 two second buckets. Age at least 2400 ticks clears a texel. CPU tile retirement allows an additional 20 ticks for final clearing.

CODE.tiles[b,d,f] SkyTiles tests 32 square blocks against four aperture planes. Unseen outside blocks cost no command. Observed outside blocks carry bit 31 to allow expiry without painting. After 40 ticks they can wait four to seven ticks between visits. Missing block commands select full atlas dispatch. Resuming filtering revisits prior blocks.

CODE.weather[a,b,d,f] A nonblocking readback collects comparisons from revisited anchors with aged labels. Copies are spaced by at least 1500 capture milliseconds. SkyGain requires eight comparisons and positive age sum. It weights log channel ratios bounded to [.25,4] by sample count up to 400 and relative age. Goals clamp to [.05,8] and approach through a four second time constant.

CHECK.expiry[a,b,d,f] Hold the exact same capture through many eye draws then inspect the tick. It should remain fixed. Advance a continuous scene in steps while a tree covers a measured direction. Compare its label with its displayed weight. Loss of support can hide an unexpired texel long before deletion.

# LIT-13 | Choosing a cloud, a tint or no sky behind an edge
> player | angularSky skyBehindEdge skySupport SkyEdge skyBands broadSky skyTransition skyTime skySolidity revealedSky | LIT-12 LIT-05 LIT-06 FX-02 HIST-01
@a P tests/LitStereo.h 172-176,448,1329-1425,6058-6093
@b P tests/LitStereo.h 1440-1485,1487-1544,1556-1633,1639-1731
@c P tests/LitStereo.h 2034-2128,2159-2274,2293-2360
@d P tests/LitStereo.h 2465-2522,2576-2594,3292-3303
@e P tests/LitStereo.h 3733-3808,6685-6722,6854-6921
@f P src/SkyEdge.h 17-19,32-33,46-51
@g P tests/LitStereo.h 6095-6113,6204-6216

## Preserve support as well as color

CODE.reduce[a,g] With separation and a usable filter, reduceSky reorients the atlas for cube sampling. Each group of sixteen texels becomes support weighted linear color and weight divided by sixteen. The 256 square RGBA16 float faces have nine mip levels. A separately supported full float cube holds moments of log age, age squared, age times luminance and luminance squared.

CODE.exposure[a,e,f] Inside the measured aperture, stale directions lose support over ages one to sixteen ticks. Turning off forgetHiddenSky stretches this to 200 through 600 ticks. All directions fade between 2000 and 2400 ticks. The first fade scales with aperture exposure, so an occluded cloud and one just outside the camera can diverge even when stored at the same time.

CODE.sparse[a,c,e,f] skySolidity uses neighboring far samples and a 48 × 27 survey whose open weight ramps over four to 25 percent sky unless quickSmallSky overrides it. skyField weights angular neighbors by separation and solid angle. Less reliable samples are averaged in separate buffers which advance on capture changes. followLoose uses a two second time constant.

CODE.tint[c] broadSky looks for three far samples out of four near the top in at least five of 32 columns. Brighter columns get less weight. With appropriate flags it can substitute prior face samples or broad radiance. skyTint also considers saved tint or a 32 × 18 distant terrain estimate weighted by relative range to the sixth power. Negative alpha distinguishes fallback evidence.

## Resolve a missing background ray

CODE.selection[a,b,e] An active dome can lend recent filtered bands to an unseparated scene within 2000 dome milliseconds. At empty native depth, angularSky can use such bands for a missing ray or filtered sky for a reconstructed sky ray. It maps eye rays through camera axes, reversing local Z, and starts with elevation color or tint.

CODE.reveal[b,c,e] A low unresolved ray can test skyBehindEdge. It traces the projected eye displacement in eight steps looking for clear adjacent samples. A bounded eye projection can also consult the coarse aperture mask, stopping short of the endpoint. The test rejects backward rays and displacement below one source pixel.

CODE.detail[b,e,f] Angular filtering combines coarse radiance with progressively tighter neighborhoods as support improves. Local support above .75 admits a finer test including current source detail. When sharpSkyEdge is off, evidence outside the aperture can reduce detail near the boundary. Age spread and brightness covariance can soften a seam where old and fresh clouds meet.

CODE.alternates[b,d,e] A faint result may be held while trying paintedSky and revealedSky. The latter searches eight directions at doubling radii, needing at least two supported samples and restricting above horizon evidence for a low ray. Outside the lens skyEstimate uses positive altitude and weights perimeter strips only near the aperture. Insufficient support can end in discard.

CHECK.edge[b,d,e,f] Sweep a fixed cloud past a narrow branch with native depth zero behind it. Compare an eye shift below one source pixel with a larger shift showing a clear neighbor. Record revealed, angular alpha, thin and final branch. An identical silhouette in the atlas alone cannot establish which fallback reached the eye.
