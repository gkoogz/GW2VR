# FX-01 | Who owns a transparent pixel in a received scene
> player | SourceProjection SurfaceReplay surfaceMask nativeReady surfaceSubmitted stateFallback materialFallback linkFallback fxLoaded | CAP-01 BUS-01 EYE-04 LIT-01 FX-02 FX-04 FX-05
@a P tests/LabEyes.h 499-513,975-1007,1033-1064
@b P tests/NativeStereo.h 1773-1822,1943-1967,2990-3003
@c P tests/SurfaceReplay.h 15-55,76-106,117-150
@d P tests/SurfaceReplay.h 153-207,211-235
@e P tests/SurfaceDepth.h 11-18
@f P tests/LitStereo.h 1033-1089,5819-5827,5876-5892,5971-5983
@g P tests/LabEyes.h 1810-1818,1897-1923,1946-1968,1988-2005

## Match the source camera before choosing the eye path

CODE.vote[a,c] SourceProjection::from votes across mesh parts for agreement on zScale within .00001 and zBias divided by unitsPerMeter within .002. At least three votes and a strict majority of all parts are required. A separate majority for scale in units per metre and both lens tangents determines whether clip survives. Valid slope and offset can survive an empty clip.

CODE.native[b] NativeStereo needs existing scene draws and a valid projection to append surfaces. Candidates must be surfaceOnly, have a recognized overlay and material and match the scene encoding. The mask marks individual successful preparations by original draw index. A caught shader link error leaves that entry clear.

CODE.coverage[c,d,e] SurfaceReplay measures on the source grid up to 4096 per axis using an immediate context from the same device. It submits original vertex shaders and triangle inputs to D32 with clear one and viewport depth range zero to .5. This keeps a real far plane distinct from untouched pixels. Checks include aligned constants, index range and matching stream ticket and bounds.

CODE.split[d] With a mask of the right length, linked draws go first. If every draw submits, full depth is also native depth. Otherwise a successful intermediate copy preserves native depth before the remaining draws. A missing copy can leave usable total coverage without a native split. No submitted draw yields no coverage.

## Hand off once to separation

CODE.account[a,b,d] With coverage and nativeEffects enabled, nativeDepth can authorize linked replay. The import counters distinguish absent blend state, absent material and failed link or unavailable native evidence. nativeReady counts prepared entries with that path available. Neither it nor surfaceSubmitted counts visible pixels or verifies a fragment survived the material shader.

CODE.depth[e,f] separateSurface multiplies stored coverage by reciprocal viewport end to get raw clip depth. For valid coverage below the far plane, measured metres equal offset / (raw − slope). Native ownership requires exact equality of stored total and native depths. Two draws at the same depth cannot be distinguished by this comparison.

CODE.gates[a,b,f] Missing coverage can still allow separation of valid before, after and finished images. An invalid supplied projection or coverage format rejects separation. Ordinary native surfaces need both native evidence and successful separation. Interval draws can be enabled by separation alone. On separation refusal the caller asks the outline system to keep the picture.

CHECK.mixed[a,b,d,f,g] Use one linked pane and one unlinked nearer pane with distinct clip depths. At the overlap, expect unequal depth images and no native ownership of the nearest sample. Remove only the nearer pane and expect equality. Compare the source separation, projected residual and late draw independently to locate any doubled opacity.

# FX-02 | Separating display response from material and effect
> player | fitDisplay displayDelta undoDisplay measureResponse hiddenReceiver curveShare displayCurve separateSurface operation | FX-01 FX-03 FX-04 FX-08 EYE-09 LIT-12
@a P tests/LitStereo.h 645-663,668-743,747-786
@b P tests/LitStereo.h 797-867,922-927
@c P tests/LitStereo.h 1034-1094,1136-1139
@d P tests/LitStereo.h 5783-5795,5819-5868,5893-5954,5971-5983
@e P tests/LitStereo.h 1144-1169,6392-6426
@f P tests/OpticalHalo.hlsli 12-22
@g P tests/LabEyes.h 1867-1872,2020-2053

## Model the change after transparent drawing

CODE.inputs[a,d] The fitting pass binds finished world, opaque depth and colors before and after surfaces. surfaceDisplay can first subtract bounded estimated bloom. fitDisplay samples a jittered 128 × 64 grid, ignoring changes between before and after above half a byte in any channel. Optional edge handling excludes axial jumps exceeding four percent of the smaller positive depth.

MATH.fit[a] For encoded RGB c, let x = c − .4. The predictor for the finished minus after difference is a vector constant plus three vector coefficients times the components of x and three times their squares. No cross products between color components enter the predictor. The solver accumulates 28 independent matrix elements and 21 right hand values.

CODE.stability[a,d] Fewer than 256 samples or insufficient variation or chroma causes reuse of the preceding curve if following, otherwise zero. The solver adds count scaled diagonal regularization and bounds the derivative of the correction by scaling all coefficients together. undoDisplay starts from the supplied color and performs five saturated iterations of finished minus predicted change.

CODE.time[a,d] With steadyCurve, a prior view, equal map and generation, strictly increasing sequence and increasing capture time within 1500 ms, fresh weight is 1 − exp(−elapsedMs/1000). A prior coefficient needs positive alpha for blending. The resulting seven RGBA float entries become the next reference.

CODE.receiver[b,d] measureResponse surveys a separate 256 × 64 grid for residual bias on unchanged surfaces after undoing the curve. It accumulates 128 bins per channel separately for sky and solid receivers. hiddenReceiver interpolates evidence around each input channel and divides by at least four units of support. This estimates the color hidden by a later effect.

## Keep a plausible receiver under a new eye

CODE.split[c,f] pre includes signed ground mark deltas. A change above half a byte can split on sky or a front surface, excluding recognized backdrop. For linked geometry, forward clip comparison permits about 1.19 × 10⁻⁷ slack. Unlinked coverage must stand ahead by more than max(.015 metre,.001 × solid distance).

CODE.layer[b,c] A split or a transmitting reader starts with hiddenReceiver. Only a split in front with no reader and no native ownership generates the ordinary residual. operation calculates maximum fractional channel loss in linear light as opacity, clamped to [0,1]. Encoded residual RGB supplies any missing energy above incident × (1 − opacity).

CODE.publish[c,d,e,g] separate replaces world, stores effect color and depth, curve and bloom response and sets separated. After eye composition, finishEye encodes the eye, applies the display delta and optional eye bloom, decodes and preserves positive excess above one. The no curve route can pass through the sampled linear image.

CHECK.additive[b,c] Use an unlinked foreground with linear receiver (.2,.4,.5) and result (.3,.4,.6). Expect zero opacity with positive red and blue residuals. Halve all three receiver channels instead and expect .5 opacity with zero residual RGB, apart from precision. A test that checks alpha alone loses additive effects.

# FX-03 | Disentangling edge mixtures, rims, halos and bloom
> player | OpticalEdge OpticalHalo haloOwner mixtureEvidence unmixEdges rimOwner measureHalo EyeBloom surveySpread detectSpread | FX-02 FX-04 LIT-06 EYE-09
@a P tests/OpticalEdge.hlsli 6-38,39-81
@b P tests/LitStereo.h 813-853,934-982,986-1025,1095-1138
@c P tests/OpticalHalo.hlsli 25-53,59-72
@d P tests/LitStereo.h 5796-5818,5893-5912,5935-5949
@e P tests/EyeBloom.h 74-75,106-143
@f P tests/EyeBloom.hlsli 12-67,80-110,113-142
@g P tests/LitStereo.h 645-658,1144-1169,6398-6413

## Decide if a change belongs to a depth edge

CODE.vote[a,b] An edge vote needs positive depths differing by more than four percent of the smaller and contrast at least 45/255. Projecting the correction onto the color step estimates a mixture fraction. Votes need magnitude above 7/255, absolute fraction from .06 to .54 and unexplained error at most 4/255.

CODE.confidence[a,b] Signal is positive direction votes minus twice opposite votes, floored at zero. Confidence multiplies smooth ramps over nine to 36 votes and .095 to .24 share of edge votes. This reduces contamination of the response table by mixed pixels. Axial fitting rejects a neighbor label difference above .20.

CODE.local[a,b] For an unchanged edge with confidence and sufficient scene deviation the shader can interpolate back toward hiddenReceiver. Strongly supported cleanup or a sufficiently small deviation under high confidence sets the verification flag. Opaque output uses 254/255 alpha for verified pixels. Any positive unmix suppresses rim and halo reassignment in this branch.

CODE.rim[b] rimOwner requires color spread at least .085 and seeks brighter changes on neighbors nearer than .985 × receiver distance. It tests background samples three pixels away, continuation of strong chromatic changes and possible enclosure between near samples. On acceptance, the receiver takes the ambient correction and the residual travels at the selected foreground distance.

CODE.halo[b,c,d] Native coverage enables a separate grid with eight by eight samples at stride one to four. measureHalo accumulates energy, energy × distance and energy × squared distance for brightening on visible linked surfaces. haloOwner combines four filtered taps. Relative deviation reaching .17 or depth separation at most one percent suppresses this assignment. On an eligible unchanged solid, the extracted positive excess travels additively.

## Estimate broad scattering again in eye space

CODE.energy[d,e,f] EyeBloom needs its switch, programs, three source images and at least 96 × 64 pixels. A source grid 180 cells tall averages 25 samples per cell weighted by luminance using (.19,.74,.07), then applies a separable nine tap blur. The eye path encodes its linear input before collecting energy.

CODE.measure[e,f] surveySpread rejects borders, changed surfaces, sharp local differences and saturated channels. It groups by channel, brightness band and intensity. detectSpread estimates a slope from within group covariance. Confidence falls to zero at correlation .48 or lower, deviation .014 or lower or at most 180 effective samples. Strength caps at .36.

CODE.transfer[e,f,g] Positive gain removes a bounded field from the source measurement. For display, a new field is rendered from the eye scene at density 90 / tanY when valid, otherwise 128, with axes clamped to 48 through 512 cells. Scattering adds gain × saturate(4.28 × field − .078) after the color curve.

CHECK.isolate[a,b,c,f,g] Compare a high contrast stationary edge, a luminous pane crossing a wall and a uniform field. Trace mixture confidence, selected foreground distance and measured gain separately. A uniform field without spatial variance should yield zero bloom strength even if the display curve changes brightness.

# FX-04 | Projecting residual effects onto a completed eye
> player | effects effectScatter EFFECT_ONLY resolvedEffect operation fxPixels effectDepth behindNative InterlockedMax | FX-01 FX-02 FX-03 FX-05 EYE-10 LIT-05
@a P tests/LabEyes.h 1897-1923,1946-1968,1988-2005
@b P tests/LitStereo.h 477-502,1086-1091,1136-1139,5974-5981
@c P tests/LitStereo.h 1734-1759,1788-1798,1829-1842,1846-1905
@d P tests/LitStereo.h 1909-1945,1962-1971,4359-4378
@e P tests/LitStereo.h 5670-5687,6264-6294,6315-6335,6571-6628

## Recover one candidate per eye pixel

CODE.schedule[a,e] After the optional refractive draw, kept lighting with overlays enabled and effectColor can trigger effects. It requires paired effect depth and color, eye and source opaque depths, nonzero depth offset, usable eye and context, positive sizes and at most 4096 squared source pixels. It clears the R32_UINT candidate image before each attempt.

CODE.encoding[b,c] The separated residual uses slope one and offset −.08. The source stores 1 − .08 / measuredMetres with one for absence. toMetres divides offset by stored depth minus slope. This stored value grows with distance. The native eye instead stores .08 divided by eye axial distance.

CODE.admit[c] scatter requires stored depth strictly between zero and one, recovered distance at least .08 metre and below zFar, positive opaque depth and some positive component of effect RGBA. For source solids below .998 of far, reject an effect behind the surface by more than max(.035 metre,.004 × effect distance).

CODE.footprint[c] A source texel center gives a negative Z ray scaled by distance. Subtract eye origin, inverse rotate and project through eye tangents. For effects the basic upright footprint clamps each axis to one through three pixels, skipping opaque slope reconstruction. The algorithm tests the projected center and eligible pixel centers in the footprint.

CODE.win[c] The eye test accepts nonnegative native depth strictly below .08 / (eye distance − .002). InterlockedMax chooses the largest packed key. Low bits encode the linear source address. The high rank increases toward the eye through a clamped logarithm of distance. Two equal ranks favor the higher address.

## Read and blend without changing opaque depth

CODE.program[b,d,e] The preferred scatter specialization fixes the effect flag and preserves the separated bit. Preparation can fall back to the shared coverage shader. Normal resolve uses coveragePS. The special effect resolve is selectable by test code. The production draw binds only the color target so the shared shader's computed depth does not update native depth.

CODE.color[d,e] Separated RGB decodes directly. Otherwise resolvedEffect divides by the larger of alpha and peak RGB with a small denominator floor, decodes, then reapplies that weight. The blend adds source RGB to destination RGB times one minus source alpha. Its RGB only write mask preserves destination alpha.

LIMIT.count[a,e] A true return means the pass was issued. fxPixels can reflect an older nonblocking occlusion query. New measurements are spaced by at least 1500 ms and a size change can invalidate a pending count. Multiple projected effects competing for a pixel still leave one winning sample.

CHECK.contact[b,c,d,e] A separated sample at four metres stores .98. With identical eye and source cameras, an opaque hit at four metres passes the eye comparison for that effect. At 3.99 metres the hit blocks it. Compare candidate keys and eye RGB, and verify the opaque depth is unchanged in both cases.

# FX-05 | Ordering late materials and their background copies
> player | OverlayBlend Captured ScreenConstants ViewportScale updateBackdrop backgroundVersion strictDepth integratedSky surfaceLight | CAP-01 EYE-05 FX-01 FX-04 FX-06 FX-10
@a P tests/Snapshot.h 24-34
@b P tests/OverlayCapture.h 20-41
@c P tests/NativeStereo.h 150-161,377-395,1058-1067,1101-1115
@d P tests/NativeStereo.h 643-684,1251-1308,1964-1986
@e P tests/NativeStereo.h 2828-2838,2936-2954,2993-3012,3047-3054
@f P tests/NativeStereo.h 3153-3184,3255-3280,3301-3314,3399-3406
@g P tests/LabEyes.h 1583,1960-1968,1988-2005
@h P tests/ViewportScale.h 14-31
@i P tests/MaterialCapture.h 1746-1749
@j P src/ShaderLink.cpp 377-386
@k P tests/SurfaceDepth.h 11-18

## Recreate the blend the input actually requested

CODE.blend[a,b,c] OverlayCapture::mode requires enabled additive blend operation, RGB writes, sample bit zero set and alpha to coverage off. Alpha and Premultiplied retain destination times one minus source alpha. AddAlpha and Add retain destination unchanged. The former in each pair multiplies source by alpha. The latter uses one. Eye replay writes only RGB.

CODE.custom[a,b,c,f] Captured allows an explicitly saved supported pair for a surfaceOnly draw. Preparation copies the ordinary alpha state, changes both RGB factors and caches by the two factor values. Destination color and inverse destination color are supported. Unknown combinations cannot rely on this path.

CODE.depth[c,e,f,g] Late drawing requires mode, overlays and prepared overlay draws. An effectsOnly pass excludes merged history and opaque calls. Eligible overlays use GREATER_EQUAL against reversed depth, or GREATER for strictDepth, both with depth writes disabled. Missing requested background or soft depth rejects the call in ordinary rendering.

CODE.light[d,e,f,i] A surface whose only screen input was classified as view lighting can have surfaceLight set during preparation. The call loses its ordinary screen input and uses stable neutral substitution. It belongs with material rendering under the specified stable view conditions and is skipped in effectsOnly. A t14 binding alone cannot identify a glass backdrop.

## Match sampling to the eye and the draw order

CODE.scale[c,d,f,h] adaptViewport requires source extent, used texture bits, aligned pixel constants at b0 and a unique scale match. A divided coordinate expects actual dimensions, a multiplied coordinate expects reciprocal values with product error below .000002. Without recorded candidates a nonrefractive call may try the first two floats. ScreenConstants patches the selected components when eye size changes.

CODE.version[d,e,f,g,i] The caller offers writable local scratch for background readers. Initial readers and visible interval readers can trigger an early copy. A noninterval surface requesting a later backgroundVersion advances sceneVersion. If painted, replay unbinds t14 and the render target, copies, restores the target and forces a binding refresh. Drawing an overlay marks the backdrop dirty again.

CODE.backdrop[f,g,j,k] Integrated sky handling needs finish, solid mode, loaded effects, submitted coverage and a projection whose normalized far depth differs from one by less than .000001. For regular late surfaces the transform then requests a directional check. The geometry shader can drop triangles whose three clip Z values equal W within two float epsilons relative to W.

CHECK.order[c,e,f,g] Draw two background readers of the same version with another overlay between them, followed by a higher version. Only the last should force an additional dirty copy. Repeat with equal opaque and overlay depth and toggle strictDepth. Visibility should change independently of which version was sampled.

# FX-06 | Refractive solids, soft depth and fallback water
> player | sourceTransmission measureReaders linearEyeDepth depthAxis waterSheet measuredWater estimateWater Material softDepth Refraction | FX-01 FX-02 FX-05 FX-07 LIT-01 EYE-10
@a P tests/LabEyes.h 1033-1056,1810-1841,1897-1923,1946-1948
@b P tests/NativeStereo.h 643-684,2739-2746,2828-2838,2993-3011
@c P tests/NativeStereo.h 1484-1487,2924-2933,3171-3183,3260-3266
@d P tests/LitStereo.h 1059-1089,5724-5755
@e P tests/LitStereo.h 868-877,4762-4793,4798-4848
@f P tests/LitStereo.h 2134-2141,2399-2438,3408-3438
@g P tests/LitStereo.h 3868-3904,4081-4154,6685-6697

## The material reads the scene behind itself

CODE.contract[b,c] A refractive material must be an opaque call outside the surface list, with both background and soft depth among used screen inputs. A reflection input is allowed. In the pixel shader t14 takes background, t12 soft depth and t10 reflection when the corresponding input bit is marked. These calls bypass ordinary geometry until a transmission pass is present.

CODE.source[a,b,d] For solid shading with refractive inputs, measureReaders prepares a source sized D32 cleared to zero, up to 4096 per side. It uses symmetric tangents from the source lens. sourceTransmission replays linked readers against captured opaque color and linear depth. The resulting depth marks probable transmitting solids even when exported opaque depth still describes the riverbed.

MATH.ownership[d] A valid reversed reader depth r and solid distance s above .08 metre count as transmitted if r × min(s,zFar) ≥ .08 − .000002. Thus a reader hitting at five metres can own the color above a bed at seven. Separation starts from estimated incident color under it and suppresses the ordinary residual that could duplicate refraction.

CODE.eye[a,b,c,e] With refraction requested, the lighting layer is OpaqueBeforeRefraction. After successful lighting, the caller copies a compatible mip zero RGBA8 or BGRA8 target to a plain UNORM background and prepares linear depth and any mirror. Refraction reuses the opaque depth state with writes. Projected effects follow it. Failure to provide a required texture can skip an individual reader.

MATH.soft[e] For native depth d above zero, linearEyeDepth emits saturate((.08 × slope / d − eye.position.z) / zFar). Slope is the source forward component of the rotated eye ray, evaluated affinely at pixel centers. Empty depth becomes one. depthAxis needs ordered tangents and quaternion squared norm within .01 of one.

## When a measured sheet substitutes for a linked reader

CODE.route[f,g] estimateWater is disabled in BEFORE_REFRACTION. The general path needs separation, no opaque before refraction flag and camera height above .15 metre. waterSheet gates by absolute height at most 1.25 metres and absolute normal alignment at least .96. Outside the lens it requires height within .025 metre of zero.

CODE.estimate[f,g] Source bands measure color behind possible water at logarithmically spaced distances and separately collect underwater samples. A matched nearly horizontal sheet disables ordinary light carry. A missing displaced sheet outside the lens can use measuredWater, then a wider mean, then near the plane reflected sky scaled by .02 + .98 × grazing to the fifth power.

CODE.search[g] An unmatched in view sheet can search laterally for deeper evidence, then upward for a submerged hit, then try nearby band columns. This is a geometric heuristic. A flat model near world height zero can meet its tests, so classification alone cannot establish that the game authored water there.

CHECK.axes[a,c,e] Use identity rotation and d = .008 with zFar = 100 metres. Expect .10 for a centered eye and .09 for an eye at local Z +1 metre. Yaw should give a horizontal slope. Check t12 before and after the reader draw to distinguish wrong axial conversion from stale depth.

# FX-07 | Building a finite planar reflection for each eye
> player | ReflectionPlane reflectionClipMatrix MirrorGuide mirrorVisibility closeMirror projectMirror mirrorEye exposedMirror mirrorBoundary | EYE-03 FX-06 LIT-12 LIT-13 TIME-01
@a P src/Observer.cpp 82-122
@b P tests/LabEyes.h 1664-1669,1897-1923
@c P tests/NativeStereo.h 353-365,1298-1305,2690-2735,2821-2828
@d P tests/LitStereo.h 134-141,411-422,4853-4923,4944-5008
@e P tests/LitStereo.h 5009-5061
@f P tests/PlanarReflection.hlsli 6-32,49-116,119-156
@g P tests/PlanarReflection.hlsli 164-236,246-304
@h P tests/PlanarReflection.hlsli 306-326,329-379,380-422

## Recover distance in the mirrored camera

CODE.measure[b,c,d] For a lit solid scene with a captured mirror and reflection readers, the first eye requests a guide from reflected scene depth. A cached guide needs the same mirror view object, valid plane, matching capture including camera bytes and matching eye extent. Input mirror color must be source sized BGRA8 UNORM.

MATH.plane[a] ReflectionPlane::water projects world up onto camera axes and takes camera Y as height H. It requires H above .15 metre. Scale k = .9 / sqrt(1 + tanX² + tanY²). reflectionClipMatrix subtracts twice signed height along the normal, flips projected Y and uses reflected forward distance minus k times signed height as clip Z.

MATH.inverse[a,f] For guide depth d, mirrorDistance forms v from ((uv × 2 − 1) × lens, 1). Axial distance is H / ((d − 1)/k − dot(v,up)). The shader rejects depth outside (0,1], nonfinite results and distances outside the open interval from .08 metre to zFar. This guide cannot be decoded with the ordinary eye reciprocal.

CODE.close[d,f] closeMirror preserves positive guide values. For a missing sample below the horizon it searches along four axes for bracketing hits. The nearer distance must reach .84 times the farther and each color must agree with the center within .065. Weighted inverse depth interpolates the gap. A separate 96 × 4 border can collect distant incident color.

## Decide what each destination ray can see

CODE.scatter[d,e,f] A valid guide and prepared candidate buffer enable finite projection. projectMirror transforms each virtual point to eye space, estimates projected extent with local slopes and clamps its span to one through four pixels. Atomic maximum chooses a ranked source address. Without finite support, mirrorEye can still project an in lens direction into the mirror.

CODE.filter[f,g,h] A winner bounds the corrected sample by its texel unless nearby depth agrees. A plane correction needs denominator above .10, relative step below .12 and motion under three cells per axis. mirrorResolve attenuates depth disagreement over one to four percent. Larger footprints can use additional area taps where color contrast warrants.

CODE.exposure[g,h] Without a winner, a directional lookup landing on foreground can require evidence of the surface it exposed. exposedMirror can accept a matching displaced hit or require three nearby votes. Unresolved directions can fall back to reflected sky with a valid dome. Border blending excludes finite hits at ten metres or nearer.

CODE.predicate[b,c,e] Outside specified audits the renderer can predicate work for one through 48 reflectors totaling at most 65536 indices with known coverage. Only a complete submission yields a predicate. Nonmirror readers sharing background or depth keep those preparations independent of mirror visibility. Pending evidence can leave full work enabled.

CHECK.parallax[d,f,h] Shift the eye sideways while keeping orientation fixed and compare an aligned finite post with distant reflected sky. A post should acquire a displaced winner. Remove the matching guide and inspect the direction only lookup. A plausible image without changing post position is insufficient evidence for finite parallax.

# FX-08 | Keeping marks and painted shadows on the ground
> player | GroundMarks observeMarks readsSceneDepth markBefore markAfter markedSurface blendedWriters overlappingMarks | CAP-01 BUS-01 FX-01 FX-02 LIT-09
@a P tests/DrawSurvey.h 444-456
@b P tests/DrawBatch.h 241-285,289-326,937-946,1870-1872
@c P tests/DrawBatch.h 1905-1918,1933-1957,2085-2108,2158-2168
@d P tests/GroundMarks.h 11-18
@e P tests/MaterialCapture.h 953-975
@f P tests/LabEyes.h 506-513,572-610
@g P tests/LitStereo.h 1034-1058,5893-5896,5934-5938,5971-5983
@h P tests/OpticalHalo.hlsli 12-22,31-38
@i P tests/CapturePipelineTests.cpp 269-296,316-350,373-395

## Prove a draw paints the underlying surface

CODE.window[a,b,c] The color phase observes marks before further classification. orderedSurfaces needs the single path, an existing opaque picture, effects allowed, capture enabled and the batch unsealed. A new opaque copy clears abandoned mark runs. The end of the surface interval closes a pending run.

CODE.state[b] groundMark requires an explicit depth state. It rejects enabled depth writes and ordinary LESS or LESS_EQUAL tests. It needs blending with sample zero and some RGB write enabled, the exact color target, one full size viewport at the origin, a nondirect draw of at least six elements and a recognized or exact only vertex shader.

CODE.depth[e] readsSceneDepth looks up the pixel program and combines regular and surface screen sample masks. It needs the softDepth bit and a real t12 texture view with R32_FLOAT format, matching scene dimensions and render target binding. An unknown shader and an unusable depth input increment different refusal categories.

CODE.writer[c] Independently, a blended depth writer missed by ordinary staging may enter the surface classifier if blendedWriters permits, a recognized blend preserves some destination contribution and other surface checks pass. The Writers counter can increment for such a candidate. Its name inside the refusal array does not mean rejection.

## Carry only the change into separation

CODE.run[b,c,d] A first eligible draw opens a before picture. Consecutive qualifying draws share the open target. The next unqualified draw closes it with an after picture and camera, time and sequence. A lost camera abandons the run. At most three runs survive per scene. Eligible draw count can rise even if opening the next run fails.

CODE.import[b,f] DrawBatch transfers marks with the packet. In the matched color pair route LabEyes reuses storage by lane and run index, then imports only readable runs with matching scene sequence. marksRead counts surviving pairs. A separately imported effect color and depth without a color pair follows a different branch.

MATH.apply[g,h] With groundMarks enabled, markedSurface adds the sum of each after minus before RGB to opaque color and saturates once. Both positive paint and a dark shadow can survive. This adjusted color influences changed and halo energy. A successful separation releases the run views and count. The run supplies no independent eye depth.

CHECK.overlap[f,g,h,i] Follow the overlappingMarks fixture with distinct before and after colors in two lanes, then reuse a lane without marks. Expect no later particle color in either difference and no stale run on reuse. A darker mark alone should reduce the underlying receiver value without producing a detached front layer.

# FX-09 | Why a blade or leaf needs geometry and a discard test
> player | canopy cutout foliage grass PlacementInput splitVertices singlePlacement VertexBinding fixedCoverage transientGeometry | CAP-01 EYE-04 EYE-07 EYE-09 LIT-05 LIT-06 HIST-01
@a P tests/PlacementInput.h 11-48,50-76
@b P tests/DrawBatch.h 2365-2424
@c P tests/MaterialCapture.h 315-328,360-368
@d P tests/VertexMap.h 143-166,177-195
@e P tests/NativeStereo.h 1082-1099,1124-1138,1154-1164,2991-3001
@f P tests/NativeStereo.h 3062-3065,3193-3210,3254-3266,3358-3365
@g P tests/SceneryCatalog.h 192-204
@h P tests/CanopyTests.inl 5-41,53-91,138-161,203-244
@i P tests/LitStereo.h 1761-1776,1788-1829

## Preserve how the game placed the mesh

CODE.rows[a,b] PlacementInput distinguishes a second vertex stream from one row per instance and a fixed placement. Slot one cannot mix these classes. For a varying vertex stream, capture needs start zero, a single copy and a valid range with at least three rows. A direct draw must have the entire requested row count.

CODE.split[a,b,e] A varying second stream sets splitVertices and clears attribute step rates. Its row count limits the primary vertex bytes. Single or fixed placements use a separate range calculation. A stale bound buffer alone does not prove layout use. Split streams are transient and cannot acquire extra retained instances through this lookup.

CODE.motion[b,d,e] Vertex texture reads require position samples. DrawBatch marks these draws transient and excludes the active vertex read path for surfaceOnly or overlay calls. A private field needs a complete sample and a matching image. Other samples can use an uploaded map. A comparison sampler or incomplete binding can prevent preparation.

CODE.bind[d,f] VertexBinding::switchTo unbinds obsolete vertex resource and sampler slots before installing changed ones. The stored slots are one based. An active map can move vertices before the material shader decides which fragments to keep. Seeing the correct diffuse image is insufficient evidence of correct leaf position.

## A transparent texel must leave an opening

CODE.discard[c,e,f] Pixel shader disassembly containing discard, oMask, oCoverage or oStencilRef clears fixedCoverage. NativeStereo prepares the material program and only permits the depth only shortcut for fixed coverage in the relevant special passes. The boom path skips uncertain coverage altogether. Discarding a texel can preserve a sky opening in native depth.

CODE.history[e,g] Skeletal or transient primary draws get liveOnly here. A vertex sample also prevents ordinary retainability. SceneryCatalog's landmark admission requires rigid geometry with fixed coverage and at least 36 indices among other checks. A leaf visible now can therefore be absent when the eye subsequently turns outside the current capture.

LIMIT.repair[h,i] The opaque footprint compares changes in inverse depth to avoid connecting unrelated neighbors. Even accurate separation cannot provide a leaf never sampled behind the desktop figure. The canopy fixture supplies an explicit displaced mesh, a 20 × 12 texture with holes and a shader clipping alpha below .5 to test this distinction.

CHECK.canopy[h] Compare the fixture's geometry absent control, normal two stream organization and split vertex organization. Inspect raw and final color plus depth away from coverage boundaries. With restored leaves expect surviving foreground, zero depth through true gaps and .08 divided by eye distance on visible panels. The control expects over nine tenths of revealed leaves missing despite many unobstructed leaves rendering.

# FX-10 | Short flashes between scenes and newer particle draws
> player | BetweenFrames interval visibleIntervals ParticleFrame ParticlePair ParticleCapture group token ordinal | CAP-01 BUS-01 FX-01 FX-05 HIST-01 TIME-01
@a P tests/BetweenFrames.h 15-44,49-85,102-162
@b P tests/DrawBatch.h 347-364,1808-1846,2175-2219,2454
@c P tests/NativeStereo.h 1294-1313,1827-1843,1856-1861,1935-1941
@d P tests/NativeStereo.h 2842-2848,2999-3011,3077-3097,3110-3115
@e P tests/ParticleCapture.h 26-34,155-180,245-305
@f P tests/ParticleFrame.h 11-44,46-67
@g P tests/ParticlePair.h 41-62,69-99,100-131
@h P tests/NativeStereo.h 3193-3223

## A short lived draw absent from both full scenes

CODE.window[a,b] During eligible single path capture with effects enabled, an already sealed batch can observe another after opaque through surface end interval. It needs a camera, matching extent, no map screen and a previous scene no older than 125 ms. One target must span the interval. An interrupted surface run cannot qualify.

CODE.key[a,b] The signature uses vertex shader, pixel shader, slot zero view and the RGB blend pair. A key found in the previous full scene prevents staging. A key found in the current full scene prevents acceptance. The fixed table probes up to 64 slots and treats saturation conservatively. A repeated key across interval groups is also screened.

CODE.budget[a,b,c] Limits include six intervals, 32 draws, 65536 elements, 4 MiB of geometry and 3 MiB of textures. Acceptance requires matching field of view, aspect and far distance within tolerance. After camera registration the transform must be valid and translation at most 12 metres. Native preparation skips streamed, refractive, unrecognized and incompatible draws.

CODE.visibility[a,c,d] beginPair recomputes visible interval and input masks. A flash must still be fresh within 125 ms and pair time must be less than 24 ms after the first pair for the scene. The late draw uses the interval camera delta and excludes private depth work.

## Update a known effect without adding another draw

CODE.identity[b,e] ParticleCapture can observe an existing key before interval eligibility rejects it. Group creation requires suitable transient ordinary triangles with slot zero texture, one constant block mask, restricted textures and no refractive, split or sampled vertex input. Matching detailed binding state can preserve a token. Inconsistent state can invalidate the group.

CODE.publish[e,f] Nonblocking reads copy indexed geometry and both constant ranges. Rows need the expected number of sightings and valid 16 bit indices. The feed requires advancing ordinal and nondecreasing time. A usable frame has at most 192 rows and 2 MiB of geometry, with constants aligned to 256 bytes.

CODE.pick[c,f,g] ParticlePair selects from the same scene through two scenes ahead and requires a valid camera and avatar relation. Inputs older than 100 ms fail. On a missing update it may keep a still fresh prior frame. Ambiguous part order, incomplete groups, misaligned constants or a bad viewport scale defeat matching.

CODE.submit[d,g,h] Moving effects require late rendering with constant offsets and no private depth or reflection. Successful preparation allows a matched row to replace geometry, bind R16 indices and patch both constant buffer ranges. An unavailable row leaves the ordinary prepared draw. Submission records the particle ordinal and time independently.

CHECK.clocks[a,c,f,g] At age 110 ms a flash can still appear on its first pair but the same aged particle sample is ineligible. At 24 ms after that first pair even an otherwise fresh interval disappears. Check interval visibility and particleUpdates separately before attributing a missing flash to capture loss.

# FX-11 | Removing a flat target outline and redrawing it per eye
> player | TargetOutline DrawLabels flatOutline labelDepth strict chosen marked clean models | EYE-09 FX-02 HIST-01 LIT-06
@a P tests/LabEyes.h 1044-1056,1741-1748,2070-2082
@b P tests/TargetOutline.h 18-26,52-124,127-138
@c P tests/TargetOutline.h 141-195,198-224,346-351
@d P tests/TargetOutline.h 383-405,418-425,432-463
@e P tests/TargetOutline.h 465-524,526-568
@f P tests/TargetOutline.h 570-597,600-638

## Identify the model behind the source mark

CODE.start[a,b,d] Before separating the scene, LabEyes passes the previous display curve to TargetOutline::scene. flatOutline disables this reconstruction. Requirements include world, after surface color, depth, camera lens, pose draws, positive far distance and source dimensions through 4096. The after surface alpha supplies two mark classes above .24098 and .491961.

CODE.peek[b,c,d] When the system lacks a known mark, peek examines a subsampled grid and queues evidence. collect polls without waiting. Only newer completed evidence changes known state. A failed identification despite marks can impose a pause of eight attempts. A new highlight need not immediately produce an eye outline.

CODE.label[b,d,e] A symmetric game view draws source labels. A label is ignored when its decoded distance differs from source depth by more than max(.03 metre,.02 × source distance). choose needs at least four matching depth samples for a label and markings on at least half. The stronger class gets the model. A mark class also needs at least half its pixels explained.

CODE.profile[d,e] Within four pixels of a mark, measure accumulates graded before color and finished color. The outer distance estimates background change. Remaining rows need at least eight samples and enough color change above baseline. A fitted residual plus retained fraction describes the line. Compatible previous rows blend toward a new profile with weight .35.

CODE.clean[a,b,e] A usable choice needs both a label and positive width. The cleanup pass starts with a copy of finished color. On a marked edge it can borrow gain inward from the same mark. Just outside it can recover a bounded residual from a similarly deep unmarked point. The prepared image replaces next.world before separation.

## Occlude against each eye separately

CODE.eye[a,b,c] Only a ready matching sequence and generation may label the eye. LabEyes requires solid separated lighting. A model restricted draw can fall back to all eligible labels. draw consumes that one labeling after world composition and smoothing if finish is active. It builds 16 pixel tile occupancy and a surrounding mask.

CODE.line[c,f] Eye depth more than 1.02 times the label's reversed depth blocks it. The shader skips pixels inside the selected model, scales width by relative pixel density and ray angle and limits search to 14 cells. Strict mode also requires destination depth below .985 times the nearby label depth.

CODE.blend[c,f] RGB output is added to destination multiplied by the returned alpha, which means the fraction retained. A plain view can operate on encoded samples. When an sRGB target lacks that view the shader approximates an equivalent linear operation around the measured typical color.

CHECK.occlude[a,b,c,e,f] Compare an unobstructed target and a pole occluding only one eye. Check source chosen width, eye labels, local reversed depth and the final line. The blocked model samples must stop contributing in that eye. A positive cleaned count only establishes processing of the source picture.
