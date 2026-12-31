# EYE-01 | From an adopted scene to one world pair
> player | NativeStereo LabEyes WorldThread eye pair held scene draw submit | SRC-01 BUS-01 EYE-02 EYE-10 LIT-01 FX-01 HIST-01 XR-01
@a P CMakeLists.txt 157-193
@b P src/WorldThread.h 1-14,360-373,776-803,847-881
@c P tests/LabEyes.h 935-976,1362-1381,1422-1444,1463-1476
@d P tests/LabEyes.h 1512-1530,1571-1584,1611-1617,1724-1727
@e P tests/LabEyes.h 1808-1818,1838-1849,1878-1882,1894-1907
@f P tests/LabEyes.h 1917-1924,1946-1968,1988-2005,2033-2076
@g P tests/LabEyes.h 2092-2100,2119-2133
@h P src/WorldThread.h 302-326,440-455
@i P src/Settings.h 111-119
@j P src/Session.cpp 1151-1176,1362-1401,1557-1588
@k P src/VrMenu.cpp 280-293

## Find the production entry point

CODE.linkage[a,b] The standalone core calls the common renderer setup before CMake tests BUILD_TESTING. That setup includes the tests directory, defines GW2VR_LAB and GW2VR_FIXED_SHADERS and depends on the BakeStereo output. WorldThread includes LabEyes.h directly. Trace the active preprocessor branch even in a header under tests.

CODE.owner[b,h,i,j,k] Smooth head motion defaults off. Direct renderViews prepares and draws materialEyes on the headset thread. Enabling the setting before starting VR requests a separate worker. Initialization may fail. When active, the worker owns an Eyes object with displays disabled. Its outer draw chooses one scene decision, then calls its inner draw twice with one eye and one target at a time. This path sends no HUD, pointer or overlay into Eyes.draw. It exports depth separately and leaves display to another thread.

CODE.choice[b,c] A request can ask to prepare. A successful prepare must also have q.geometry for the worker to call the result live. Otherwise q.hold and Eyes.hold must both succeed or draw returns false. Prepare can consume a finished builder result while deliberately preserving the displayed scene across a map cutoff.

CODE.replay[c] Holding requires the remembered sequence to equal the active sequence, nonempty live geometry, show, continuous and rememberTurns, with failure, discard and panorama clear. It restores decisions including time, seat, lighting mode and history. Missing previously selected casters turn history back on. It sets delayed and replay, then locates orbit again.

## Order the work within an eye

CODE.native[d] Eyes.draw rejects an index beyond one. It may redirect color to a private target. Delayed work loses the pointer. The left eye can establish the neutral reference for both eyes before the native eye pass. When late effects have their own pass, the native pass excludes the supplemental draws.

CODE.composite[e,f] A world and depth sample gate the main lighting draw. Refractive inputs in solid mode select OpaqueBeforeRefraction. Successful lighting can then be followed by refractive geometry, projected effect color and finally native late calls. The late branch has its own guard outside the successful lighting branch. Treat a visible particle as insufficient evidence for the lighting route.

CODE.finish[e,f,g] The code records completeness from a successful solid draw with the dome active. Resolve, optional smoothing and outline precede beforeHud. The right eye of a non-replay updates the surface report and consumedBatch. Only the displays path sets shown here.

## Distinguish the observable boundaries

LIMIT.completion[b,g,h] The worker also writes picture sequence and seat to the pair. The GPU query and publication to the exchange are separate operations. Even a right-eye consumption mark leaves open whether another thread selected this pair and whether it appeared in a headset.

CHECK.held[b,c,g] Preserve a live sequence and valid hold state, suppress prepare for one request and change the poses. Expect the same scene sequence, held flag, restored time and fresh per-eye work without a second consumption report from Eyes. Clear rememberTurns and repeat. The same request should fail before the eye loop.

# EYE-02 | Room poses, scaled stereo and the placed eye
> player | Anchor Eye WorldStereo IPD yaw pitch tangent observer seat predicted | EYE-01 EYE-03 HIST-01 CTL-01 XR-01
@a P src/View.h 3-18
@b P src/Session.cpp 86-128,829-881
@c P src/WorldStereo.h 6-46
@d P src/WorldThread.h 112-115,327-332,847-857
@e P tests/LabEyes.h 752-787,1534-1555,1571-1572
@f P tests/WalkAnchor.h 331-346

## Preserve each coordinate system

CODE.units[a,b] Eye uses a right-handed local frame in metres, positive Y up and negative Z forward, quaternion components xyzw. Its four field limits are signed tangents. Lens describes the source by positive half extents. The source camera defines a new origin each game frame, so a map position cannot be added directly to Eye.position.

CODE.center[b] Anchor.place requires position and orientation validity, stores head position and extracts yaw. Relative orientation cancels only that yaw. For displacement x,y,z from the anchor and full-yaw cosine c and sine s, relative position is (cx−sz, y, sx+cz) divided by worldScale. Demo adds 1.8 to the resulting Y. Relative copies each lens angle through tan independently.

CODE.predict[b] Session.ask tries to locate two views at requested time plus lead in nanoseconds. Success requires the exact count and both validity bits. Otherwise both views revert to the supplied poses and q.leadMs becomes zero. The framing limits still come from the supplied poses. A later worldViews conversion uses the shown pair's saved room origin, yaw, scale and stereo setting.

## Separate binocular gain from head movement

MATH.axis[c] Let h be half of right position minus left position. WorldStereo validates an integer percentage from 100 through 120, mapping every other value to 100. For gain g, subtract (g−1)h on the left and add it on the right. The midpoint stays fixed. A rolled baseline changes Y just as a yawed one can change Z.

CODE.offset[b,c] Geometry selects the requested gain, otherwise the request uses normal. Offset returns signed half distances g times length(h) for the scene and length(h) for the hand, negative on the left. A nonfinite length leaves the copied eyes untouched and offsets defaulted. This guard does not repair the original bad poses.

CODE.margin[d] The worker stores widened seats before heading alignment. It converts each tangent to an angle, opens left and right outward by 0.035 radians and bottom and top by 0.0175, clamps each result to ±1.45, then takes tan. It explicitly selects a null lens cover for each worker eye.

## Follow the last transform

CODE.placement[d,e,f] A valid WalkObserver defers alignment to draw. Its apply aligns a temporary eye through observer heading and capture camera, then adds local translation with negated Z. Either failed alignment leaves the input eye intact. Without an observer there are desk, level and locked heading paths. Walking offset and any sweep advance precede the saved placed eye.

CHECK.roll[c,d,e] With a 0.064 metre relative vertical separation and 120 percent, predict 0.0768 metres between scene eyes and signed hand offsets of ±0.032. Compare q.stereo, the widened seats and placed eyes separately. A horizontal-only change before placement implicates stereo construction. An angular margin applied directly to a tangent implicates widening.

# EYE-03 | From source clip space to reversed eye depth
> player | ClipSource CameraDelta eyePointMatrix eyeClipMatrix homogeneous depth near bias | EYE-02 EYE-05 EYE-07 EYE-10 FX-01 HIST-01
@a P src/Observer.h 8-54
@b P src/Observer.cpp 9-40,44-80,124-183
@c P src/ShaderLink.cpp 373-401,423-427
@d P tests/NativeStereo.h 3092-3114,3124-3132
@e P tests/NativeStereo.h 1482-1494,2907-2917

## Undo the source projection once

MATH.source[a,b] For a finite point in the centered source perspective, clip coordinates are (X/tanX, Y/tanY, A·D+B, D). D is forward axial distance in source units, A is zScale, B is zBias. A valid source requires finite positive lens and unitsPerMeter, with A≥1 and B<0 or A≤0 and B>0. The perspective constructor separately requires finite far beyond positive near.

CODE.homogeneous[b,c] eyeClipMatrix accepts original clip Z and preserves its depth convention. The material path uses eyePointMatrix with (clipX, clipY, H, clipW). In the geometry shader, offset equals Z−A·W. If B is nonzero and offset differs from B by at most 5e−7 times the sum of absolute A·W, Z and B, use H=1. Otherwise use offset/B.

INFER.direction[a,b,c] For a direction satisfying Z=A·W, H can be zero. Translation then contributes nothing. For an ordinary point, forcing unity within the rounding band prevents cancellation in Z−A·W from scaling a large seat displacement. Negative source W can still become visible after a turn because the computation precedes clipping.

## Change cameras before dividing

MATH.delta[a,b] relativeCamera constructs left-handed bases with right from up cross front. Rotation entries are dot products of old and new basis axes. Translation is the old origin minus the new origin projected on the new axes. The row vector in source units multiplies that rotation and adds translation times H times unitsPerMeter.

MATH.eye[b] Flip Z, subtract the XR eye position scaled by H times unitsPerMeter and apply inverse quaternion rotation. For resulting v and d=−v.z, clip X is (2v.x−(right+left)d)/(right−left). Y uses up and down analogously. The point path writes W=d and Z=0.08·unitsPerMeter·H. This places the axis off center for asymmetric limits.

CODE.bias[d,e] For a captured depth bias the native path adds 0.08·unitsPerMeter·sourceDepthBias/B times the W column to the Z column. It leaves the actual position alone. Opaque replay clears to zero and uses GREATER with depth writes.

## Probe a sign or scale error

CHECK.metric[b,d,e] For unbiased points at positive eye axial distances 0.08, 1 and 8 metres, expect normalized depths 1, 0.08 and 0.01. Increasing lateral displacement at fixed axial distance must change X without changing this depth. Substituting Euclidean range will fail the second condition.

CHECK.invalid[b,d] Reverse a lens interval, use a nonunit eye quaternion outside the 0.001 squared-norm tolerance, or give the camera delta a reflection. With a writable matrix, expect a zeroed output and false from the matrix builder. Native draw skips that transform. A stale matrix reaching the next call warrants checking state reuse.

# EYE-04 | Admitting native calls and restoring private streams
> player | NativeStereo Snapshot Call mesh resident vertex indices packing instances displacement | CAP-01 BUS-01 EYE-05 EYE-06 HIST-01 FX-01
@a P tests/NativeStereo.h 1460-1517,1606-1617,1632-1663,1713-1727
@b P tests/NativeStereo.h 1058-1100,1151-1174,1179-1220,1238-1246
@c P tests/NativeStereo.h 1251-1289,1290-1320,1773-1789,1813-1822
@d P tests/NativeStereo.h 1552-1570,1713-1727,3328-3338
@e P tests/LabEyes.h 954-980
@f P tests/NativeStereo.h 736-774

## What preparation proves

CODE.start[a] NativeStereo.init takes snapshots, mesh parts, imported light views and optional surface, motion and history inputs. A changed device or incomplete raster state resets the renderer while preserving its still-scene policy. Initialization probes ID3D11Device1 and ConstantBufferOffsetting, creates depth and raster states, and clears per-scene lists, pose labels and screen-input masks.

CODE.parts[a,b,c] The primary loop considers in-range mesh parts with a material. Prepare needs a valid clip source, vertex and material programs, supported blend, a nonempty triangle index count divisible by three, one to 32 layout fields, nonzero stride and valid input rows. An unresolved diffuse dependency fails. Texture-free programs have a specific color-only surface exception.

CODE.topology[b] Borrowed topology requires mesh reuse, a ready range, matching topology identity and stride, and no competing explicit indices. Otherwise the maximum explicit index supplies the last vertex. In both cases that last index must be strictly below the available byte length divided by stride. Raster selection encodes the admitted cull mode and winding bit.

## Trace a buffer to its owner

CODE.vertices[a,b] A resident range must match the snapshot length and offset, fit the page, have a vertex resource and exclude a streamed ticket. The first charge verifies the owning device and accounts for the whole page. The streamed alternative requires the imported buffer, the very same ticket and an in-bounds interval. Other draws can bind a surface page or a private buffer.

CODE.inputs[b,c] A declared vertex texture must yield a valid position field. For each captured material texture outside the screen replacements the object must exist and cube status must match. Sampler declarations select sampler creation. These requirements still apply if the triangle and position data alone would rasterize.

CODE.packing[a,b] Constant packing needs both permission and offset support. An allocation failure in that optimization can leave per-draw creation available. Placement pages have their own switch and fallback. A call can bind a shared constant page with ranges or separate constant buffers. Keep vertex offsets, instance offsets and index starts distinct.

CODE.cache[d,f] The buffer cache can retain matching immutable indices past the previous build with keepIndices, up to age 96, 2,048 older entries and 32 MiB of older bytes. Reuse compares content or the verified topology case. This pool carries no authority to show an old object.

## Separate rejection from visibility

CODE.count[a,c,e] A caught per-part runtime error increments failed and allows later parts to proceed. A successful push records Prepared. Surface ownership has a later mask set only on successful preparation. The builder result must have calls for the illustrated adoption branch. None of those facts counts visible fragments.

CHECK.bound[b,c,d] With 96 vertex bytes at stride 32 compare triangles ending at index 2 and 3. Expect the latter to fail before texture setup. For the accepted case hold the indices fixed and change instance count. Check DrawIndexedInstanced independently of Prepared. Placement rows can multiply submitted work without increasing the call count.

# EYE-05 | Geometry links and the direct projection alternative
> player | ShaderLink MaterialUse ProjectionRows ProjectionPage SV_Position direct CB0 geometry | EYE-03 EYE-04 EYE-06 LIT-01 HIST-01
@a P CMakeLists.txt 47-67
@b P src/ShaderLink.cpp 59-97,191-223,232-263,423-445
@c P tests/NativeStereo.h 873-923,967-1017,1283-1289
@d P tests/ProjectionRows.h 16-38,67-116,117-171
@e P tests/ProjectionRows.h 175-194,212-272,273-316
@f P tests/NativeStereo.h 2960-2970,3077-3104,3211-3235,3239-3255

## Keep material inputs intact

CODE.signature[a,b] The video library builds MaterialPrograms.h from synthetic signatures and also carries the dynamic compiler. ShaderLink reflects the incoming vertex output. One complete float4 SV_Position is mandatory. Overlapping or noncontiguous register masks, duplicate semantics and unsupported system values fail. The key includes ordered semantic, type, register, mask and current or history use.

CODE.verify[b] A built-in hit goes through geometry shader reflection with the eye-buffer and bound-resource checks. A dynamic build generates matching fields, compiles gs_5_0 and verifies the resulting input and output against the original packing. Each emitted vertex copies the incoming attributes and substitutes projected position. A matching field name alone cannot establish linkage.

CODE.fallback[c] NativeStereo prefers CurrentOnly for skinned or overlay calls. If that specialization fails it tries the history program. Failure there can reject a material draw. The batch scan for distinct links is opportunistic. Vertex setup still validates on use, caches layouts separately from shader objects and can inspect projection rows on a cache insertion.

## Prove that replacing four rows is safe

CODE.parser[d] ProjectionRows accepts a narrow vs_5_0 disassembly. It needs an immediate-indexed CB0 with four through 64 rows. Four ordered dp4 writes must supply xyzw position from one proven point and consecutive rows. A supported literal move establishes the point's W. A second read of any camera row, an unsupported operation or a gap during the four writes defeats this proof.

CODE.matrix[e] ProjectionPage checks finite matrix entries bounded by 1e7, derives the slope from the strongest W direction and compares it to the fitted zScale. It verifies Z and W directions and the translated intercept separately. Entries must share one calibrated source. The key distinguishes packed start, declared count and first camera row.

CODE.upload[e] Each declared block occupies a 256-byte aligned span within a 2 MiB limit. Composition uses original X, Y and W rows with the finite homogeneous constant, computes coefficients in double and writes floats. Upload for one view maps once with WRITE_DISCARD. Missing storage, invalid transform, nonfinite result or failed mapping returns no projected buffer.

## Inspect which path actually ran

CODE.selection[c,f] Reservation requires packed primary opaque geometry with no skeletal, surface, refraction, interval or depth-bias exception. Direct use further excludes merged, updated, riding and paired calls. It binds the projected range and clears the geometry shader. An eligible reserved entry alone is insufficient. Paired stream output can instead install its own stage.

CHECK.parity[b,d,e,f] Compare a straight-line point shader against a variant that also reads a camera row into an interpolant. The latter should lose the direct route while remaining linkable if its signature is supported. Compare depth and screen position with a nonzero eye offset. A discrepancy only with translation focuses the check on the point proof and homogeneous term.

# EYE-06 | State reuse across skipped and substituted draws
> player | compareBindings changedSlots draw order gaps textures constants GS stream output | EYE-04 EYE-05 EYE-07 FX-01 HIST-01 TIME-01
@a P tests/NativeStereo.h 137-149,275-327,1290-1297
@b P tests/NativeStereo.h 2955-3001,3047-3078,3091-3114
@c P tests/NativeStereo.h 3161-3209,3211-3255,3256-3324
@d P tests/NativeStereo.h 3328-3339,3383-3411,3421-3458
@e P src/DriverCalls.h 6-9,38-70

## The predecessor is the previous issued call

CODE.delta[a] Each prepared neighbor comparison covers source projection, depth bias, surface status, interval, both vertex streams, index buffer, layout, programs and constant ranges. Pixel changes cover the span from first changed slot through last. Slot zero has special viewport ownership. A shared buffer object can still require a bind when its selected range changes.

CODE.holes[a] changedSlots strips equal ends from 16 entries. For a remaining span of at least eight it finds the largest unchanged internal gap. A gap of six or more creates two spans. The comparison includes disappearing resources, changed screen ownership and changed light dimensions at slots 13 and 14. Two null pointers do not prove that the same substitute belongs there.

CODE.gap[b,d] Each packet submission initializes previous to null. A skipped call leaves it untouched. Adjacent issued calls use stored changes. Across a gap, ordinary noninterval calls can compare the two actual neighbors. Private depth, reflection, interval boundaries or a fixed-coverage transition can require a full bind. A refreshed writable backdrop explicitly clears previous.

## Account for dynamic substitutions

CODE.transform[b] A particle camera, rider adjustment or refreshed animation camera can supersede the ordinary pose. Even if the stored camera matches, a changed substitution or a switch into or out of direct projection can change the transform. An interval sample has its own toCurrent transform.

CODE.stream[c] The vertex stream selects particle, animation or ordinary bytes in that order. Updated and previous dynamic streams force restoration. Particle indices are R16_UINT. Returning to ordinary indices selects R32_UINT. Vertex texture bindings also track the previously bound map. Pose-pair capture can replace the geometry shader and emit stream output.

CODE.pixel[c] Depth-only calls can suppress the pixel shader when coverage is fixed. Other calls bind required texture and sampler spans. A moving particle takes over the first pixel constant buffer. Its successor restores the full pixel span even if the original captures compare equal. Viewport substitution writes slot zero once and advances the remaining range.

CODE.order[d] The primary list comes first, then enabled saved angles, visible still shelves in reverse shelf order, then visible rolling frames. Cleanup releases stream output when used, unbinds maps, clears the history depth input when bound, blanks pixel views, clears the geometry stage and detaches render targets. Optional normal rendering follows.

## Reproduce a stale slot

CHECK.skip[a,b,c] Give calls A, B and C the same shader. Set texture zero to blue in A and red in both B and C. Cull B alone. C must still bind red. Repeat with t14 changing from a substitute to null. Reusing C's stored delta against B would preserve the earlier value in both examples.

LIMIT.cost[c,d,e] Submission and DriverCalls count issued work under their own definitions. The index tally multiplies the captured instance count while the instanced draw can extend it. An issue-time interval wraps CPU work. Neither figure alone establishes projected area, passing samples or GPU execution duration.

# EYE-07 | Three different reasons a retained triangle disappears
> player | cull EyePlanes ClipBox smallInEye winding invisible retained history | EYE-03 EYE-06 EYE-08 HIST-01 FX-01
@a P tests/NativeStereo.h 2960-3000,3013-3039,3143-3152,3453-3457
@b P tests/HistoryBounds.h 19-76
@c P src/LevelCull.h 11-38,39-86
@d P src/DynamicLevels.h 17-43,57-65
@e P tests/NativeStereo.h 463-467,3100-3109
@f P src/ShaderLink.cpp 351-370,402-422
@g P tests/HistoryBoundsTests.cpp 574-582,600-607

## Test a whole call from the placed eye

CODE.scope[a] NativeStereo only considers its history survey on the merged path with clipHistory, the survey switch and an angle survey whose slot or packet indexing is usable. Label, hidden, expiration, transmission and resource tests can already have dropped the call. An unmeasured call is different from one whose measured extent proves exclusion.

CODE.planes[b] A ClipBox bounds four inputs before the eye matrix, namely source clip X, Y, homogeneous H and W. A valid box must bracket H=1 with ordered, bounded coordinates. EyePlanes derives W±X and W±Y from the actual matrix, including the retained camera delta. Each plane maximizes its linear form over the box by choosing an endpoint per coefficient.

MATH.slack[b] The maximum starts with 0.0001 plus a scale allowance. Each coordinate contributes its largest absolute endpoint times 0.00002 times the summed absolute X and Y coefficients plus 0.001 times the absolute W coefficient, with both terms scaled by that endpoint. Only a strictly negative maximum excludes a box. No near or far plane participates here.

CODE.uncertain[a,b] Invalid planes return false from outside. Valid surveyed boxes increment historyMeasured and can increment outside and outsideIndices. An invalid box usually bypasses these tests. There is a separate drop for an expired slotted call with an invalid surveyed extent.

## Test apparent size independently

MATH.angle[c,d] widthInEye turns distinct box corners into normalized directions, comparing squared chord distances. It can stop after finding a chord wide enough. A box is small only if its nonnegative squared width falls strictly below (leastKept × horizontal tangent span)². This is an angular proxy. It does not use a pixel count or subtract field angles.

CODE.level[a,c,d] Zero limit disables the size test. Light, Medium and Strong supply 0.004, 0.008 and 0.016 when level-small is on. An unprojectable corner can return −1, which fails the small test. Skips increment leftOut. The accumulated keptLeftOut count concerns omitted draws.

## Check triangle-level rejection last

CODE.shader[a,e,f] The history geometry shader has its own guarded homogeneous side test. Winding rejection needs the enabled threshold, positive W, strict depth interior and XY inside 0.999, with signed area exceeding a length-dependent bound. Two-sided raster mode supplies zero winding. A mixed winding can relinquish this early test to hardware. Current-surface and avatar rejection are further independent branches.

CHECK.isolate[a,c,f,g] Keep a small measured box just inside the frustum and vary only the level limit. Look for leftOut without outside. Move the whole box outside and expect outside first. A visible call with missing triangles and unchanged counts instead warrants checking winding, primary-depth rejection and the original pixel shader.

# EYE-08 | Submitted dimensions and the world resolution controller
> player | EyeLimits WorldBudget DynamicLevel scale renderScale floor pixels timing vote | EYE-01 EYE-07 EYE-09 TIME-01 XR-01
@a P src/EyeResolution.h 6-12,24-56
@b P src/Session.cpp 647-657,712-746,869-873,1317-1323
@c P src/DynamicLevels.h 17-47,57-76,137-173
@d P src/WorldThread.h 667-681,783-786,808-825,847-857
@e P src/WorldBudget.h 31-77,94-123,128-163,164-216
@f P src/Settings.h 82-87
@g P src/Session.cpp 294-301,1371-1382
@h P tests/LitStereo.h 6367-6389

## Start with the output, then choose the world

CODE.request[a,b] EyeLimits requires both recommendations. A custom side produces equal squares capped at 8192 and every maximum dimension of both eyes. Percentage mode scales the independent recommendations, clamps finite scale to 0.42 through 2 and uses 0.8 for nonfinite input. It rounds the factor to hundred-thousandths, then truncates pixel products and applies axis caps.

CODE.allocation[b] Session prepares both new projection targets before exchanging them. A runtime error with a healthy device preserves an existing pair. At first allocation it can try 65 percent if at least one first-eye axis would shrink. It remembers the rejected dimensions so a repeated request need not allocate on every frame.

CODE.level[c,d,f,g,h] PairQuality takes the small-object threshold and smoothing permission from the level. Light, Medium and Strong specify minimum percentages 80, 60 and 1 with nominal budget shares 0.74, 0.62 and 0.50. Strong disables smoothing. Session's direct path can select a 0.9 rim. The wider worker seats explicitly pass null coverage, so inferring a cropped worker picture from Strong alone would be wrong.

MATH.floor[d,e] Worker adaptation requires the setting and a usable resolve. WorldBudget further needs a generation, valid dimensions and known limits. For each axis take the larger of 1024 and two fifths of the recommended pixels using integer division. Express it as a ceiling percentage of the submitted axis, capped at 100 and rounded up to five. The highest constraint across axes and level wins.

## Evaluate evidence at the active dimensions

CODE.period[d,e] With ownLoad the worker supplies the lesser of 22 ms and 1.5 times request period. The controller remembers the fastest valid period, then multiplies by share. A GPU time vote needs the current revision and 0.05 through 500 ms. Held controller state, gaps and changes of revision affect voting. Scene hold and controller hold are separate concepts.

CODE.lower[e] With stage information, steady cost sums separately ranked pixel and residual samples, index three of twelve sorted low to high. Beyond 112 percent of budget after 330 ms, a reduction needs a modeled saving of at least 15 percent. The severe route requires four consecutive samples above twice budget and a 30 percent saving. Whole-only timing uses a five-sample median or two severe votes.

MATH.step[e] With stage data, the desired area factor is budget minus residual divided by pixel cost, meaning (budget−residual)/max(pixelCost,0.01). Its nonnegative square root is limited to 0.55 through 0.94. Downward percentage is floored in fives before clamping. Recovery adds five after at least twelve readings, 2700 ms of sampling and 3500 ms since change, subject to projected headroom or low savings.

CHECK.minimum[e] At 1600 submitted and 2000 recommended on every axis, the 1024 floor is 64 percent, rounded to 65. Medium therefore stops at 1040 pixels. A 60 percent expectation ignores the floor. Repeat with full-resolution targets below 1024 and expect no downward votes.

# EYE-09 | Material encoding, private surfaces and edge treatment
> player | WorldSurface plainView sRGB UNORM EdgeSmooth resolveWorld finishEye outline | EYE-01 EYE-08 LIT-01 FX-01
@a P tests/LabEyes.h 1491-1529,1867-1874,2021-2057,2066-2077
@b P src/WorldSurface.h 8-35,41-76
@c P src/PlainView.h 14-38,41-68
@d P tests/NativeStereo.h 2874-2918,3449-3452
@e P tests/LitStereo.h 1144-1169,6349-6366,6389-6427,6428-6457
@f P tests/EdgeSmooth.h 18-47,72-103,132-175,255-298
@g P src/WorldThread.h 302-316,808-825

## Track the view as well as the bytes

CODE.encoding[c,d] Display-encoded game programs already supply display values. When the destination view is an eligible 8-bit sRGB texture, native replay asks for a plain UNORM render target on the same storage. plainView requires the matching typeless family, a single sample and array element, render-target binding and the switch. The alternate view avoids another encoding step.

CODE.copy[d] If the eligible sRGB destination exists but the plain view fails, replay can allocate a matching UNORM intermediate. Opaque rendering clears the scratch. Transmission and effects must first copy in the completed picture. All three copy back on exit when destination is retained. eyeCopiesSaved describes the bypassed operations on the successful alias route.

CODE.own[a,b,e] When no separate scene is provided, the own-picture switches, lighting mode, resolution support and grading capability can select private scratch. WorldSurface accepts the two supported 8-bit sRGB families, creates typeless storage with typed views and shares one layer for equal sizes. A failed same-configuration request is remembered until the refusal counter reaches 400.

## Resolve at the right stage

CODE.curve[a,e] finish requires successful lighting, separation and a display curve. A separate scene goes to resolveWorld even without a curve. The in-place finishEye route validates the seven-by-one float4 curve, target type, dimensions and scratch identity, copies the finished material, then uses the same resolve. A rejected in-place finish returns false.

CODE.codes[e] Scaled lookup blends the fractional coordinate toward its cubic smoothstep by 0.38 and filters in linear light. Without scaling the shader loads a texel. With grading it encodes saturated RGB, rounds exact unfiltered sRGB inputs to byte codes, applies display delta and optional scattered light, then rounds at an 8-bit sRGB output boundary. Values above one have a separate additive term.

CODE.edges[a,f,g] Within Eyes.draw a separate smaller picture gets smoothing before enlargement. Otherwise permitted smoothing runs after resolve or in-place finish. The worker passes its own chosen world size as the output of this call. Enlargement by the later head warp is separate. The outline runs after smoothing when outlined and finish both hold.

CODE.thin[f] EdgeSmooth copies the color input and runs detection, following and mixing. The detection uses luminance of square-rooted clamped RGB. A matching R32_FLOAT depth enables a separate response to narrow peaks or troughs with positive depths on both sides. Missing or mismatched depth can leave the ordinary color route available.

CHECK.transfer[a,d,e] Hold material inputs and final curve fixed and compare typeless and fixed-type targets at equal size. Check raw codes immediately after native replay, then after resolve. Extra brightening already in native output points to a view mismatch. A one-code change only after scaling warrants checking whether filtered samples were rounded as exact texels.

# EYE-10 | Depth images that cross the world device boundary
> player | reversed depth WorldPair nearest solid clear EyeWarp HeadView labels reached R16 | EYE-03 EYE-11 FX-01 BUS-01 XR-01
@a P tests/NativeStereo.h 2588-2602,2849-2873,2907-2917
@b P src/WorldThread.h 61-84,275-326
@c P tests/LabEyes.h 1471-1476,1878-1882,1917-1923
@d P src/EyeWarp.h 16-25,41-49
@e P src/EyeWarp.cpp 27-39,205-221,340-364,367-373
@f P src/HeadView.h 32-68,218-255
@g P src/Settings.h 115-115
@h P src/Session.cpp 1557-1588,2092-2099

## Separate full depth from summaries

CODE.source[a,d] NativeStereo creates a single-sample R32_TYPELESS image with D32_FLOAT depth and R32_FLOAT sampling views. Its depthView returns the member named linearInput_. Despite that name ordinary eye depth is 0.08 divided by axial metres. A zero clear means no positive depth was written. Whether empty space represents known sky depends on separate evidence.

CODE.export[b,g,h] This transfer applies to an active Smooth head motion worker. Direct rendering is the default. WorldThread creates independently shared textures with one mip, one array element and one sample. Each eye gets color in the pair format, full-resolution R16_FLOAT depth and R32_FLOAT nearest at tile resolution. Images persist when size and format match. Reallocation changes pair.images, which is a resource revision separate from the scene sequence.

MATH.tiles[d,e] Each tile covers 16 by 16 source pixels. The summary shader gathers four depths at a time over eight rows and eight columns of gather positions and takes the maximum across all lanes. The clamp sampler handles partial tiles. Store performs this reduction from the original depth before copying depth into the half-float export.

CODE.failure[b,e] A missing depth source, invalid extent or uninitialized warp prevents a successful store. The ordinary worker throws Keep world depth when that mandatory operation fails. A full-color image without its required depth and summary cannot stand in for a complete pair.

## Follow the optional opaque depth

CODE.solid[b,c] World labels can install beforeWater for one eye. At the named coverage branch, just before native transmission, the callback lazily creates an R16_FLOAT solid image, increments the revision when created and records the depth copy result in clear. The worker resets clear at each draw and releases the callback on scope exit.

CODE.open[b,f] HeadView reopens both eyes on a revision change and discards the opened set on failure. An allocated solid texture can survive a picture that does not use it. The eye's clear bit decides whether to pass its view. The display path can share one output-depth image between equal-sized eyes because their names are drawn in sequence.

CODE.reached[c,e,f] With a reached target and solid input, the warp samples the selected source pixel's solid depth. If it is farther than the regular surface and projects in front, reached uses that distance. Color still follows the original hit. HeadView pairs the reached view with the pose actually used and the dome completeness bit.

CHECK.tile[b,d,e,f] A 33 by 17 picture needs a 3 by 2 summary. Place a single 1 metre pixel among 10 metre pixels in the last partial tile. Predict a tile maximum near 0.08. For a nearer water layer, toggle clear while keeping the allocation and compare reached at zero translation. The label depth should change without a corresponding color change.

# EYE-11 | Reprojecting a finished eye at display time
> player | EyeWarp HeadView temporal warp parallax disocclusion spread Catmull-Rom edge | EYE-02 EYE-10 XR-01 TIME-01
@a P src/HeadView.h 218-255
@b P src/EyeWarp.cpp 40-81,241-280,367-401
@c P src/EyeWarp.cpp 141-204
@d P src/EyeWarp.cpp 82-140,205-222
@e P src/Session.cpp 883-891
@f P src/WorldThread.h 1-5,301-316
@g P src/Session.cpp 1151-1176,1557-1588,2092-2099
@h P src/Settings.h 115-115

## Map one fresh ray into the drawn picture

CODE.inputs[a,b,f,g,h] This path requires a separate world worker and a pair accepted for display. The default direct path does not depend on these exported textures. HeadView starts from the placed eye and reinstates its widened lens limits. EyeWarp uses the fresh axes and displacement expressed in the drawn eye basis. Both frusta must have widths and heights above 0.001 in tangent units, bounded endpoints, finite positions and quaternion squared norms within 0.01 of one. Ordinary translation must be strictly under 1.5 metres, or under 3 with orbitMotion.

MATH.line[b,c] The ray interpolates fresh horizontal tangents and top-to-bottom vertical tangents at the output pixel. In the drawn basis let slope be direction.xy divided by negative direction.z. The far source pixel comes from slope minus the drawn upper-left tangent times the signed pixel grid. For inverse drawn axial distance d the pixel becomes far + delta·d, where delta=(origin.xy+slope·origin.z) times that grid.

CODE.bound[b] Spread follows the two tile boundaries through inverse distance, bounding the swept rectangle at each step. It gathers maxima from the nearest grid and limits each contribution to the interval it can reach. Translation along the optical axis affects both edges. Equal grids can reuse scratch allocation, but the spread pass repaints contents on every draw.

## Select depth before filtering color

CODE.search[b,c] The warp rejects directions with forward component at most 0.05. Path length is maximum absolute delta component times the local inverse-distance bound. Below 0.3 source pixel the shader uses one adjusted lookup and resamples depth. Otherwise it takes up to 40 intervals from near to far, including both endpoints.

CODE.confirm[c] A plausible candidate must project in front and satisfy the step-dependent error. Reprojecting at the sampled depth must agree within 2 percent plus 1e−5. Bilinear footprint coverage of depths at least about 85 percent of the candidate must reach 0.55. These checks keep a grazing foreground tap from winning a ray through background.

CODE.gap[c] Without a confirmed hit the shader remembers the lowest sampled inverse distance and a background candidate just behind a search step. If the latter would project behind a nearer occluder, with the specified positive-depth and 1.1 ratio tests, it can replace the filler. The selected source location snaps to a clamped texel center.

CODE.filter[d] Four matching taps within 7 percent plus 1e−5 allow five-read cubic sharpening clamped to local RGB extrema. Under one percent matching support uses a direct lookup. Mixed footprints ease the weights, attenuating mismatches by projected slip, with more allowance for farther taps. Outside the picture the image fades over 0.035 tangent units.

## Locate the boundary of responsibility

CHECK.retry[a,b,e] At exactly 1.5 metres without orbit permission, expect the first warp to refuse. HeadView retries with the drawn position while retaining requested orientation. Persistent failure clears the target to black in Session. A successful retry can therefore retain rotation while losing translation.

LIMIT.time[a,b,e,f] This application draw samples an already rendered eye, before the front layers. A different result at the new pose can coexist with an unchanged scene and unchanged animation. These functions alone establish neither runtime compositor behavior nor how many distinct game updates reached the display.
