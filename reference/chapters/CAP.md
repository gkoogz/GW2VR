# CAP-01 | Hooking the device does not arm every draw
> player | D3D11 immediate context device hooks registration DrawIndexed | BOOT-01 BOOT-06 SRC-02 CAP-02 CAP-03
@a P CMakeLists.txt 173-190
@b P src/Addon.cpp 112-118,1325-1337,2782-2821
@c P tests/LabControl.h 372-400,1094-1099
@d P tests/DrawSurvey.h 38-80,103-123,638-692
@e P tests/DrawSurvey.h 693-718,784-799,818-851
@f P tests/DrawSurvey.h 339-383,384-396
@g P tests/CapturePipelineTests.cpp 737-751
@h P tests/CaptureRing.h 190-215

## Trace installation from the actual player

CODE.owner[a,b,d] The standalone core compiles GW2VR_LAB. Its Addon owns a drawsurvey::Graphics and control object. Graphics installs a single active pointer, rejects a second active object and clears it at destruction. The historical test-only comment on DrawSurvey does not decide whether these hooks ship. The player's compile definitions and call graph do.

CODE.init[b,c,d] On control tick, a swap chain and false initialized flag lead to load. The flag is set before load tries the hook API, device and immediate context. Missing API functions or failure to attach the required DrawIndexed method at context slot 12 returns early. No loop retries that installation on each tick merely because installed stayed false.

CODE.optional[d] After that first success installed becomes true. Context slots 13, 21 and 20 are separately attempted for Draw, DrawInstanced and DrawIndexedInstanced. Dispatch, End and SetPredication in this loader have additional rig or simulator conditions. The player's installed bit cannot certify coverage of every draw form or every optional hook.

CODE.device[d,f] Device slot 12 is CreateVertexShader, distinct from context slot 12. Only after its attachment succeeds does load publish watching and try device slots 11 and 15 for input layouts and pixel shaders. The creation wrappers call the previous implementation first and return its HRESULT. Successful objects on the watched device can populate the registries.

## Distinguish learning from collection

CODE.arming[c,e,f] Pending startup checks that the device obtained from the chain matches watching. start uses the most recent scene dimensions when known, otherwise swap dimensions, initializes the census and records the current render thread. Only a successful batch arm reaches Pending and stores the immediate context into arming. Primary inspection also tests thread and reentry.

CODE.stop[e] stop clears the pending retry, armed context, phase and opaque flag. With unloading false it deliberately keeps the watched device for shader registration while geometry is stopped. The owner thread cancels pending batch capture. A new shader observation is consequently weak evidence of active stereo work.

CODE.retire[b,c,e,h] Full unload follows the session join. It stops capture, joins batch workers, disables and removes the recorded hooks, releases exports and census references and clears queued batches. This lifetime differs from the permanent Present interception.

CHECK.partial[c,d,g] In an isolated host reject only the vertex creation attachment. Verify installed can already be true while watching fails the device check. In a separate reload case retain a shader externally as in CapturePipelineTests and verify that a fresh Graphics does not inherit the previous signature association.

# CAP-02 | Arm, open and close one recording interval
> player | capture Pending WaitingForDepth Color poll overlap retry scene | SRC-03 SRC-10 CAP-01 CAP-03 BUS-01
@a P tests/LabControl.h 526-538,567-568,586-647
@b P tests/LabControl.h 648-689
@c P tests/DrawSurvey.h 124-163,384-449
@d P tests/DrawSurvey.h 693-718,733-783,300-317
@e P tests/DrawBatch.h 1569-1625,2676-2706
@f P tests/CapturedBatch.h 102-114
@g P tests/CaptureRing.h 90-123,148-182
@h P tests/DrawCensus.h 25-43

## Decide whether a new scene can begin

CODE.request[a,f,g] Control can clear waiting when the current nonzero capture ID exactly equals the imported or consumed ID. During normal walking it can also ask for an overlapping capture while waiting if the source is ready, the deadline is due, the ring admits overlap and exclusions such as parking, learning, shadows and scanning are absent. A pacing decision can defer otherwise eligible automatic work.

CODE.start[a,d,e] The initial request records starting marker and eligibility counters and calls start. Later requests use refresh. arm resets per-scene state, chooses the single-threaded effects path from device creation flags and creates a D3D11 event query. A failed extra overlap attempt polls and returns. Failure of an ordinary requested refresh can instead trigger fallback.

CODE.time[a] Accepted control work increments captures, updates pacing, sets effect permission, marks waiting, assigns a timeout and schedules the next scene before the regular drawsurvey poll. This counter leads the first scene draw and may advance even when the subsequent interval yields no publishable scene.

## Enter Color precisely once

CODE.poll[c,d,h] start and refresh set Pending. On its owner context poll clears the retry and opaque marker, services the batch, ages the ring, polls animation, prepares effects, advances the census and converts Pending to WaitingForDepth. All other current phases become Off. This closes an incomplete interval even if SURFACE_END never arrived.

CODE.marker[c,d] WaitingForDepth permits prelight and shadow sampling before the qualifying depth marker. The marker admits prior normal data and switches to Color. At surface end the producer disables the active effects pass and changes phase to Off. Closing geometry admission is separate from the later matched-image and completion steps.

CODE.late[b,c,f] If otherwise eligible and within 18 ms of earliest, control can schedule a one-use retry for a marker encountered while Off. The callback rechecks that the scene is due. In P it requires canRecapture, no late deferral and a successful refresh. The alternate marker-overlap call is inside a motion-audit branch.

LIMIT.reentry[c] A driver query can synchronously trigger a moment. markerStillOpen snapshots the retry function and owner and validates both again, along with phase, opaque flag, context and thread. The chance is consumed before invoking the retry. An attempted late start cannot be assumed to have succeeded.

CHECK.missed[a,c,d] Compare a valid marker, no marker and a marker whose query raises AFTER_OPAQUE before returning. Preserve separate counts for intervals, markers, lateStarts and eligible. A first scene with a marker and no eligible growth can enter recovery. A missing marker is a different condition and should not be diagnosed from eligible alone.

# CAP-03 | Follow a draw through the admission filters
> player | Draw DrawIndexedInstanced topology viewport depth blend forwarding | CAP-01 CAP-02 CAP-04 CAP-05 CAP-10
@a P tests/DrawSurvey.h 103-123,384-400,449-499
@b P tests/DrawSurvey.h 237-295,501-540
@c P tests/DrawSurvey.h 542-592,604-628
@d P tests/DrawCensus.h 25-84,86-95
@e P tests/OverlayCapture.h 10-41,74-111
@f P tests/DrawBatch.h 2228-2269,2283-2309,2597-2618

## Count calls before interpreting aggregates

CODE.calls[a,c] The four wrappers retain their native count, start, base and instance arguments. The indexed path first offers panel and six-index HUD observations outside self-drawing. The primary inspect path then has first refusal for world work. For the ordinary player passed returns the original count. The rig-only suppression route is a separate compile branch.

CODE.window[a,d] The census admits only frames equal to one after restart and up to 20,000 attempts in that frame. Its counter advances before topology or viewport filtering. It accepts a triangle list divisible by three or a reported triangle strip with at least three elements. Thus even the report's full viewport triangle lists label requires care.

CODE.state[d] The reported viewport must be singular, at zero origin and exactly match expected world dimensions. Both RT0 and depth-stencil view must exist. A vertex shader is required, with geometry, hull and domain stages absent. The accumulated indices value adds the supplied count once before the acceptance callback. It does not expand instance counts.

CODE.color[b] eligibleSceneDraw requires depth enabled, a pixel shader and BGRA8 UNORM or its sRGB view. Null depth state is treated as enabled with full writes. A full depth writer can establish the overlay target pair. A format valid for a final screen or matched image can still be ineligible here.

## Distinguish a route decision from successful storage

CODE.blend[b,e] With overlays enabled, a zero-write depth state can notify onBlend. Ordered surfaces then leave the primary path. The simpler overlay gate instead requires matching color and depth identities, LESS_EQUAL, no stencil, supported blending and compatible raster and scissor state. Disabling the gate excludes the zero-write candidate here.

CODE.count[a,d,f] eligible increments before batch.sample verifies the shader directory, input layout, budgets or streams. The descriptor-only statistics are disabled for P. A zero linked-position counter does not imply that no native mesh was captured. Compare accepted state, program hits, layout hits and actual queued work.

CODE.route[a,b,c] inspect can return true for a verified depth-writing path in single mode regardless of whether sample appended a packet. This prevents duplicate admission as read-only surface work. When inspect returns false the wrapper may offer a surface or intervening effect copy before forwarding the original call.

CHECK.classify[a,b,d,f] Hold an indexed mesh constant and vary viewport origin, RT0 format, depth write mask and registration of its vertex shader separately. Record the first counter that diverges. An unknown shader can still increase eligible. An offset viewport should fail before the color-state rejection counter. Both should retain the game's original invocation.

# CAP-04 | What identifies a shader or input layout
> player | DXBC shader directory layout semantics D3DDisassemble alias | CAP-01 CAP-03 CAP-05 CAP-08
@a P tests/DrawSurvey.h 318-383
@b P tests/DrawBatch.h 118-155,1469-1533,1534-1568,2273-2334
@c P tests/VertexInput.h 10-43,44-72,74-101
@d P tests/DeviceDirectory.h 12-59,64-114,115-126
@e P tests/PlacementInput.h 32-49
@f P tests/CaptureRing.h 65-85
@g P tests/VertexMapTests.inl 16-34

## Classify the program at creation

CODE.record[a,b] A successful watched-device vertex creation without class linkage registers the program before optional descriptor diagnostics. Only non-null bytecode from 32 through 262,144 bytes enters this path. The renderer's program directory is separate from the bounded diagnostic position-first array.

CODE.parse[c] classifyVertex requires DXBC, successful disassembly, a vertex program marker and exactly one declared constant buffer at slot zero. It rejects markers for generated system inputs, vertex or instance IDs, calls, unordered access and several interface or function declarations. Resource use additionally requires accepted position-read declarations and no loop.

CODE.read[c] The narrow position path permits a float Texture2D and at most one default sampler with parsed slots below 16. Slot values in the temporary VertexRead encoding are incremented by one. A resource-free looping shader otherwise passing classification is ExactOnly. Non-loop candidates can carry projection-row and joint-address evidence into calibration.

CODE.lookup[b,c] The registry lock covers lookup, releases for classification and is taken again for a second reuse check before insertion. ExactOnly has a separate directory consulted on surface-only draws. An ordinary opaque draw cannot substitute that directory for the calibratable one.

## Distinguish content from COM identity

CODE.alias[b,d,f] The shared directory key for code combines byte length with an eight-byte prefix read at offset four. It narrows a search. Reuse verifies all stored bytes. Layout matching checks placement kind and extent plus ordered semantics, indices, formats, offsets, slots and normalized steps. Multiple device objects can point at the same retained description.

CODE.hot[d,b] The default hot array has 2,048 entries. Layouts specialize it to 512. On displacement the directory can place a numeric index on the outgoing object using private data under its own GUID. Cold lookup checks tag size and bounds. If tagging fails, the old hot reference can be retained and the new object's association attempted separately.

CODE.capacity[b,d,e] ProgramStorage permits fewer than 32,768 existing entries and at most 96 MiB of counted bytes after insertion. Ordinary and exact-only vertex directories track these tests independently. Layouts accept one to 32 elements with at least one slot-zero field, fewer than 8,192 prior entries and an 8 MiB descriptor and name allowance.

CHECK.collision[b,c,d,g] Compare identical code on two objects, then two different programs with the same key prefix and length. Only the first pair should share content. Vary a second input's semantic without changing its format and offset. Confirm the equality test keeps it distinct. Test the unsupported vertex-resource declarations independently of directory capacity.

# CAP-05 | Bounds, topology and negative base vertices
> player | indices DrawShape strips R16 R32 vertex base budgets | CAP-03 CAP-04 CAP-06 CAP-07 BUS-04
@a P tests/DrawBatch.h 2228-2269,2335-2369,2436-2458,2597-2618
@b P tests/DrawBatch.h 209-216,1750-1796
@c P tests/DrawShape.h 8-48
@d P tests/GeometryBudget.h 5-25
@e P tests/GeometryPages.h 101-126,267-317,318-334
@f P tests/DrawCensus.h 37-48

## Charge the normalized work

CODE.shape[a,c] The private draw shape records direct versus indexed, strip versus list and a shift for negative BaseVertexLocation. Valid input counts run from 3 to 192,000, with multiples of three required for lists. The initial strip charge is 3 × (n − 2) per instance, counting at least one instance. This conservative charge precedes removal of degenerate triangles.

CODE.ceilings[a,d,f] The main geometry gate requires at least six expanded elements even though the census allows a three-element triangle. It rejects a single stream above 1,200,000 normalized elements and limits non-surface queue admission at 1,200 plus the current surface count. The ordinary overlay path has tighter gates including 128 staged overlays, 320,000 expanded elements and queue length below 960.

CODE.refresh[b,d] Calibration charges total invocations against 10,500,000 and at most 1,200,000 per admitted draw. A non-recalibrating refresh separates a 10,500,000 stream budget and 21,000,000 repeats with at most 2,400,000 total per draw. Count, payload bytes and actual GPU allocation must be tracked separately.

## Establish the source range before submitting a copy

CODE.offset[a] Slot zero requires a nonzero vertex stride at most 256. Indexed draws accept R16_UINT or R32_UINT. The index start adds first index times index size to the bound byte offset. Vertex start adds first vertex times stride for direct draws or the nonnegative part of base times stride for indexed draws. A 16-bit shift at least 65,535 is rejected.

CODE.prefix[a] Direct draws require the complete range within the source and at most 2 MiB. Indexed capture starts with the lesser of remaining bytes, 2 MiB and stride times a row count clamped between 2,048 and 65,536 from n plus 512. It rounds down to whole rows. Only a restricted dynamic geometry inspection path can request enlargement.

CODE.rebase[c,e] The worker validates index bounds against captured rows. For a negative base on an indexed list, raw extrema are checked with the shift before selecting the vertex span. Private indices are rebased by the raw minimum. Direct lists generate indices. Strip expansion alternates winding, handles all-ones restart indices and advances winding through degenerates.

MATH.rebase-example[a,c,e] For base minus five and raw indices 7, 10 and 8 repeated twice, the addressed rows are 2, 5 and 3. Store rows 2 through 5 and rebase to 0, 3 and 1. Subtracting five a second time after rebasing would corrupt valid input.

CHECK.edges[a,c,e] Replace one raw index with four to test shift underflow, then with the first uncopied row plus the shift. Both should reject the draw. Add a degenerate followed by a valid strip triangle and inspect winding. Check the private result separately from the unchanged game arguments.

# CAP-06 | Slot one can carry placements or a second vertex stream
> player | input layout instance stride step rate placements splitVertices | CAP-04 CAP-05 CAP-07 BUS-04
@a P tests/PlacementInput.h 7-49,50-76
@b P tests/DrawBatch.h 1540-1568,2273-2334,2370-2409
@c P tests/DrawBatch.h 2464-2488,2574-2609
@d P tests/GeometryPages.h 149-154,245-265,276-279,318-325
@e P tests/Snapshot.h 80-104,130-146
@f P tests/VertexInput.h 56-65,88-101

## Read the layout, then read the binding

CODE.layout[a,b] Slot zero must be per-vertex with zero instance step. Slot one can describe per-vertex attributes, step-one instance attributes or fixed step-zero instance data. Mixing these kinds within the second slot fails. Higher slots or a step above one fail. Slot-one format size, append alignment and explicit offsets determine an extent no greater than 256 bytes.

CODE.defaults[b,e] A snapshot starts with one logical instance. If the layout has no slot-one placement and a call supplied exactly one explicit copy, capture removes that explicit count. If the layout does expect a second stream but both count and start are absent, capture synthesizes one record. Any remaining disagreement rejects the sample.

CODE.fixed[a,b] A required second buffer must actually be bound and have no miscellaneous flags. For a single repeated record with zero stride, the captured stride is the computed extent. Non-instance kinds cannot take a nonzero first instance. Multiple placements require the instance kind and a nonzero stride.

CODE.range[a] The placement start is the bound offset plus the original stride times first instance. The private byte count uses normalized stride times count. Each row must cover the extent, stride cannot exceed 256 and the whole read must fit both the source allocation and 8 MiB. Validation uses widened arithmetic.

## Keep parallel vertex rows aligned

CODE.parallel[a,b] A per-vertex second slot with positive stride takes the splitVertices route. This requires one logical copy and zero instance start. The secondary stream advances from the same first vertex as the primary, clips both prefixes to a common row count and requires full coverage on direct draws. The copied attributes' step fields become zero.

CODE.resolve[d,e,f] After index validation the worker slices both parallel arrays over the same inclusive low and high rows. Snapshot validation checks row counts and layout steps. Private input layout creation reconstructs per-vertex or per-instance class from the normalized step. The earlier classifier's generated-ID exclusion matters when normalizing a call.

CODE.reuse[b,c,d] Split streams are marked transient. Immutable mesh reuse is a separate optimization that can still stage fresh placement rows on every accepted explicit instance draw. The reuse validator refuses split vertices and singlePlacement, and checks instance length against count times stride.

CHECK.variation[a,b,d] Use identical slot-zero geometry and vary only slot one. Test a zero-stride fixed row, a positive-stride instance range starting at row three and a per-vertex stream one row shorter than the primary. Verify actual copied offsets, normalized layout and rejected out-of-range indices. A repeated transform on a changing instance buffer points to stale placement data.

# CAP-07 | Freeze constants before the next game draw
> player | VS PS b0 constants readback D3D11_1 Map staging pages | CAP-03 CAP-05 CAP-08 BUS-02
@a P tests/DrawBatch.h 2335-2369,2483-2504,2536-2573
@b P tests/MaterialCapture.h 58-90,1371-1410,1738-1749
@c P tests/ConstantReadback.h 15-48,57-83,99-137,139-159
@d P tests/DrawBatch.h 466-487,505-538,552-575
@e P tests/DrawSurvey.h 468-499,618-627
@f P tests/StagePool.h 14-32,35-85,88-110
@g P tests/DrawBatch.h 806-827,838-870

## Inspect the actual bound range

CODE.vertex[a,e] Before forwarding the game draw, capture queries vertex b0. With ID3D11DeviceContext1 it requests first constant and count using VSGetConstantBuffers1, otherwise the older whole-buffer call. It rejects a missing buffer, nonzero start, zero byte width, more than 65,536 bytes, miscellaneous flags or a nonzero returned count covering less than the allocation at 16 bytes per constant.

CODE.pixel[b] For pixel data the material's declared mask drives queries of slots zero through three. These have analogous start, width and coverage checks. An intervening effect interval also charges its own limit. Missing or partial constants can prevent this material from becoming ready without proving the vertex inputs were rejected.

CODE.order[a,c,e] A retained source-buffer reference cannot freeze its contents for a later draw. The copy is issued during observation. The page route uses CopySubresourceRegion with a null source box and a destination byte offset. The source covers the full resource. The fallback requests a private staging buffer and uses CopyResource.

## Keep offsets and lifetime distinct

CODE.page[c] Each ConstantReadback has up to sixteen 1 MiB read staging pages. Ranges must be nonempty multiples of 16 up to 65,536 bytes. Allocation advances by the source length rounded up to 256 bytes. A 208-byte binding consumes 256 bytes of page capacity but the reader returns only 208 bytes.

LIMIT.budget[a,b,c,f] Vertex and pixel page sets are separate. Reaching a page cap can trigger dedicated staging. StagePool's default 64 MiB and 4,096 object checks constrain cached returns. Live checkouts are accounted separately. Allocation reuse depends on resource description and device. Each checkout still needs a fresh copy.

CODE.reader[c,d] PairedReader uses one mapping reader for the first page and another for later pages. This accommodates alternating early normal and later color data. Each reader closes a mapping on page change or scope exit. A successful read copies exactly the recorded range into private storage.

## Follow a busy result through the next poll

CODE.defer[d,g] stageInputs advances stagedRows across completed work. WAS_STILL_DRAWING on a required constant stops that poll. Already copied fields remain private for retry. Other pixel read failure clears material data. A busy calibration-depth read clears the temporary depth vector before deferring. launch requires inputs and image reads ready before starting the worker.

CHECK.overwrite[a,c,d] Submit two draws reusing one dynamic b0 with different matrix sentinels. Force the second pixel range busy on the first poll. On retry compare both private constant vectors and ensure no partial packet escaped. Repeat with a nonzero first constant. A correct whole-buffer copy in the first case must not justify accepting that shifted binding.

# CAP-08 | What a captured pixel shader can reproduce
> player | DXBC material diffuse polished refraction ViewportUse SceneMark | CAP-04 CAP-07 CAP-09 CAP-10 BUS-07 EYE-01
@a P tests/MaterialCapture.h 295-370
@b P tests/MaterialCapture.h 767-769,897-950
@c P tests/DeviceDirectory.h 115-121
@d P tests/MaterialCapture.h 1209-1264,1312-1370,1823-1826
@e P tests/MaterialCapture.h 1016-1043,1411-1459
@f P tests/MaterialCapture.h 1460-1512,1738-1761
@g P tests/MaterialCapture.h 1763-1809

## Establish the possible programs at creation

CODE.declarations[a] describe processes 32 through 262,144 bytes beginning with DXBC, disassembles the code and looks for a pixel program. It records masks for sixteen textures, sixteen samplers and four constant buffers. The ordinary pass permits Texture2D. A second mode admits cubes. Arrays, volumes, loops, depth output, calls, UAV declarations and unsupported material inputs can reject the program. Discard or coverage output instead clears fixedCoverage.

CODE.plain[a,d] Textureless programs need no declared sampler, exactly one floating point target output on register zero covering RGB, and no read of system position. This sets colorOnly, which sampleOnce admits only on the surface route. A texture Load, by contrast, can declare a texture without a sampler.

CODE.directory[b,c] program checks reuse both before disassembly and after reacquiring the directory lock. A failed description becomes a diffuse candidate with texture and sampler zero, no pixel constants and preserved source. A successful second description with cubes can coexist as a separate surface candidate. Rewritten background code may require retaining the original. The final charge includes extra copies, subject to 32,768 entries and 96 MiB per stage.

## Decide again from the actual bindings

CODE.polished[d] On solid draws with ownMaterial enabled, tryPolished can try the cube candidate first when it does not sample soft depth. A missing input falls back to the ordinary attempt. Three consecutive misses restrict further trials of that shader to once per capture until success. Surface draws reject a remaining diffuse-only program.

CODE.refractive[a,d,e] For the opaque route sceneReader tests the sample markers for t12 and t14 together. Both must be noncube render targets covering the single viewport at origin zero, at most 4096 per dimension, single level, sample and slice. It verifies R32_FLOAT depth and eligible color. This can select the scene-reading program even where the polished trial was ineligible.

CODE.alias[e,f] The sampler and texture loop visits t14 before t13 to preserve provenance on aliases. A refractive t10 render-target input must fit the mirror checks and remain the same view once selected. Eligible surface or refractive t12 and t14 become screen inputs. A primary surface t14 can receive a version ticket. Other bindings require individual cube or image staging.

## Distinguish a staged material from a final one

CODE.finish[f,g] take validates image and constant availability and resolves background metadata. finishDiffuse later needs compatible texture zero, original source and vertex shader. Its 512-pair cache includes failed replacements. New code must be nonempty, supported and at most 32 KiB. Failure leaves geometry without that material. Shared material state is cloned before changing the program.

CHECK.pair[d,e,g] Give two draws the same unsupported pixel program and different vertex signatures. Check the replacement cache and each draw's final program separately. Then add a valid paired depth and color input to a scene-reading candidate and shift just the viewport origin. A continued refractive classification would contradict the registration check.

# CAP-09 | Charge a material image from the view through its last reuse
> player | texture mip BC1 BC7 atlas light immutable memory budget | CAP-08 CAP-10 CAP-11 BUS-03 BUS-07
@a P tests/MaterialCapture.h 281-293,371-390,881-889
@b P tests/MaterialCapture.h 563-625
@c P tests/MaterialCapture.h 625-664
@d P tests/MaterialCapture.h 665-749
@e P tests/MaterialCapture.h 1810-1846
@f P tests/ImmutableImages.h 9-36,37-69

## Classify before spending another plane

CODE.view[b] stage accepts a two-dimensional view. A simplified diffuse read also requires slot zero and a compatible format. Selected R24 views in lower slots go to comparisonMap. An R32G32_FLOAT atlas requires t15, a square single-level DEFAULT shader-resource-only texture and an eligible pass. After freezing one atlas, a different atlas view fails.

CODE.roles[b,c] Primary and surface tile caches are separate. A DEFAULT shader-resource-only color chain or qualifying block texture can be reused within its pass. Single-level BGRA8 UNORM bindings at t13 or above enter the light path. The code separately records whether t14 qualifies as lighting and whether t13 is a compatible render-target view. Equal slot numbers across draws carry no guarantee of equal contents.

CODE.level[c] For a fresh ordinary plane, check the 2,048-plane count and reject depth, UAV, multisample or array resources. Start at MostDetailedMip and advance while another visible level exists and either dimension exceeds 256. The selected dimensions must fit 4096 for a light or 2048 otherwise. A single-level 1024-square ordinary texture can therefore remain 1024-square.

MATH.pitch[a,c] A BC1 or BC4 plane uses eight bytes per four-by-four block. BC2, BC3, BC5, BC6H and BC7 use sixteen. Both block counts round up independently. A 257 by 129 single-level BC1 image therefore costs 65 × 33 × 8 = 17,160 bytes before transfer-specific adjustments.

## Follow the different budgets

CODE.capacity[a,c,d] The initial fit includes previously charged images and immutable savings against 160 MiB. A non-atlas surface can reserve 32 MiB until its atlas exists. Ordinary overlay staging also tests 16 MiB overlay and 128 MiB combined. An interval uses its own limit including constants and rejects the atlas. These checks apply at different branches.

CODE.transfer[a,d,e] A compatible light can obtain a GPU publication and optional matched normals. Atlas publication is separate. For other images, low pressure and room under a 112 MiB test permit detail or longer chains. Tail requests are five for diffuse or preserved refraction, four for other t0, two for detail and one otherwise. A block success charges its actual bytes. Fallback copies one level into a read staging texture.

LIMIT.pressure[d,e] The initial fit precedes a possible block upgrade. The scene figure alone cannot bound every allocation or even establish the final charged total. restartSurface clears mutable lookups and versions while prior copies remain charged. The next pressure estimate discounts extra detail bytes.

## Retain only eligible images between captures

CODE.cache[b,c,f] ImmutableImages keeps exact views alive with completed pixels, subject to 1,024 entries, 48 MiB of pixel data and a separate 384 MiB estimate of original resources including mip chains. First reuse in an interval spends the saved bytes once. advance clears a referenced flag or evicts an already unreferenced entry.

CHECK.eviction[c,e,f] Reuse one immutable view twice, skip it for a full interval, then request it again after advance. Check hit and saved-byte counts before and after each advance. Repeat with a DEFAULT texture updated between captures. Persistent reuse of that image through ImmutableImages would be a classification error.

# CAP-10 | Order blends around a background that can reopen
> player | transparency surface effects background stencil blend BetweenFrames | SRC-03 SRC-04 CAP-03 CAP-08 BUS-02 EYE-01
@a P tests/DrawBatch.h 1588-1590,1870-1919,1962-2016,2638-2647
@b P tests/EffectLayer.h 184-199
@c P tests/DrawBatch.h 1932-1955,2023-2046,2070-2139
@d P tests/DrawBatch.h 2140-2227,2244-2259,2454-2458
@e P tests/OverlayCapture.h 20-73
@f P src/SurfaceMesh.h 9-21
@g P tests/DrawBatch.h 2536-2560,2610-2618
@h P tests/BetweenFrames.h 15-45,124-162
@i P tests/DrawBatch.h 345-385,408-423

## Establish incident color before asking for a material

CODE.route[a,b] Device creation flags set layer_.single. On the single-threaded route orderedSurfaces needs a frozen opaque color, allowed effects and enabled unsealed capture. The alternative onBlend route checks the exact color and depth pair and at least 32 retained nontransparent draws before layer_.begin. Applying that threshold to observeBlend would misclassify a sparse sky view.

CODE.freeze[a] The single-threaded route can freeze from AFTER_OPAQUE after witnessing targets or on an eligible blend. observeBlend requires RGB contribution, sample zero, the recorded color, a bound depth view, read-only LESS or LESS_EQUAL and a full zero-origin viewport spanning depth zero to one. It requires the prior depth identity to exist but does not compare it to the current pointer here.

CODE.before[a] surfaceTarget copies the single-level, single-sampled color into a reusable private texture at begin. End submits a before and after pair with the camera and sequence. Without a verified beginning it uses the ending image twice. A visibly unchanged difference can therefore mean either no changed pixels or no trusted baseline.

CODE.reopen[b,c,d] Qualifying blend candidates reset a counter. When the same target resumes for 32 opaque observations, observeOpaque clears marks and the boundary, invalidates mutable surface lookups and removes pending surface-only rows. Count and candidates restart. Stored elements, expanded work and bytes already spent remain charged.

## Decide what can be replayed in order

CODE.state[c,d,e] Candidate filtering checks triangle shape, comparison, viewport, raster, geometry shader and scissor. An unblended replacement additionally needs the same depth view, a pixel shader, RGB writes and independent stencil. A queried logic operation disqualifies it. The replacement uses ONE and ZERO. Other recognized factors include alpha, premultiplied alpha, additive and validated captured pairs.

CODE.writer[c] A depth-writing surface needs an untaken draw, detected by comparing queue length before and after the primary route, and blendedWriters enabled. blendedWriter needs a replayable blend and nonzero destination factor. This avoids duplicating a solid draw.

LIMIT.capacity[d,f,g] Surface limits separately bound 1,024 draws, two million stored elements, three million invoked elements and 48 MiB of input. There is a 1.2 million per-draw expanded check. A position record can survive without an overlay material if factors or raster bias fail. A staged count alone cannot establish reproduced color.

## Recover a flash between complete packets

CODE.gap[d,h,i] A key combines shaders, texture zero and blend factors. Reject duplicates from the previous or next complete set and from an earlier intervening group. The gap has up to six intervals, 32 draws, 65,536 elements, 4 MiB geometry and 3 MiB texture allowance. closeBetween requires complete boundaries and both matched and effect color. Acceptance checks target completion, camera compatibility and age up to 125 ms.

CHECK.edge[b,c,h] Place a supported flash before 31 same-target opaque observations, then repeat with 32. Inspect pending surface rows and charged bytes. Separately check a completed intervening group at ages 125 and 126 ms. Visibility also requires a nonzero first-pair time and strictly less than 24 ms elapsed from that pair.

# CAP-11 | Freeze a displacement field at the vertex read
> player | VertexSample displacement vertex texture mutable generated mips | CAP-04 CAP-05 CAP-07 CAP-09 CAP-12 BUS-07
@a P tests/DrawBatch.h 2400-2432,2437-2444,2574-2592
@b P tests/MaterialCapture.h 1044-1097
@c P tests/MaterialCapture.h 1098-1157
@d P tests/VertexMap.h 13-27,28-68,70-90
@e P tests/BlockTicket.h 19-30,46-52
@f P tests/CalibrationCache.h 59-75,199-216

## Begin at the consumer of the texture

CODE.trigger[a] A vertex program with an active resource read makes this geometry transient and excludes the surface-only and overlay routes. prepare attempts a snapshot at most once per invocation. If selected for probing, the same sample can serve the ordinary path. A new program can stop after the probe. The fast eye transfer requires a regular draw outside recalibration with stream transfer enabled.

CODE.slots[b,d] VertexRead stores one-based indices so zero can encode absence. The resource is required and both indices are bounded by sixteen. The capture asks VSGetShaderResources and, if needed, VSGetSamplers for the corresponding zero-based slots. A missing or comparison sampler fails. Sampler state belongs to this read even when an existing map is reused.

CODE.generated[b,e] A render-target or UAV bind marks generated data. For that route the actual flags must then be exactly render target plus shader resource, ruling out a UAV. Require DEFAULT usage, one level, identical typed texture and view, no miscellaneous or CPU flags, zero sample quality and a transferable format. Examples include R16G16_FLOAT, R32_FLOAT and RGBA8 UNORM.

## Preserve the visible levels

CODE.view[b,c,d,e] The general checks require a 2D view, one slice and sample, and a first mip inside the resource and below 15. Preserve one through twelve visible levels. The sum of position planes, staged field count and new levels must fit 192. Authored explicit LOD reads make the color image's 256-pixel selection rule inappropriate here.

CODE.field[c,d,e] An eligible generated eye read tries stageField first. A successful four-byte-per-texel field has its own allowance. Failure after any staged field returns empty, avoiding a sudden shift to readbacks when pages fill. With no field staged it can try CPU capture.

CODE.map[b,c,d] CPU staging validates each level's shape up to 2048 per dimension and charges both a 16 MiB position budget and scene room. It obtains all staging textures before issuing per-level copies. Only IMMUTABLE views enter the position map lookup. An update to a DEFAULT resource can therefore affect a later draw through the same view.

## Verify completion at admission

CODE.ready[d,e,f] validStreams requires a complete vertex sample where the shader reads one. A CPU map needs matching mip dimensions, format, pitch and exact byte lengths with no pending copies. A GPU field requires a ready or done matching ticket, handle, valid field page, four-byte stride and no competing pixels, tails or light payload.

CHECK.change[a,b,c,f] Hold index and vertex buffers constant. Draw with two successive values in a DEFAULT single-level typed field, updating through the same view. Compare per-draw snapshots and resulting calibrated parts. Repeat with the sampler removed and with an otherwise identical pixel-stage binding. Either fallback restoring the missing vertex input would invalidate the capture model.

# CAP-12 | Learn a clip projection and decide when to trust it again
> player | WARP depth fit calibration ClipSource survey unknown projection | SRC-05 SRC-08 CAP-04 CAP-11 BUS-03 NAT-01
@a P tests/DrawBatch.h 1098-1110,1130-1141,2620-2653,2665-2672
@b P tests/WarpReplay.cpp 31-31,90-92,314-361,622-684
@c P tests/WarpReplay.cpp 485-523,685-731,742-785,786-817
@d P src/Observer.h 13-29
@e P tests/CalibrationCache.h 13-80,88-133,137-181,199-216
@f P tests/CaptureProjection.h 7-24
@g P tests/DrawBatch.h 645-705,706-770,2292-2299,2425-2431
@h P tests/WarpReplay.cpp 554-561,852-875

## Infer scale from measured overlap

CODE.inputs[a,b] Full recalibration stages AFTER_OPAQUE linear depth alongside the reported lens and far distance. The private WARP path links the captured vertex program, binds the snapshot and evaluates a center pass. Budget, input validation, failed linkage and replay errors can all reduce the eligible set before scale estimation.

MATH.sample[b] The center raster is 512 by 288. Sample nearest centers on grids capped by the smaller extent of each axis. For positive inverse clip w and normalized depth strictly between zero and one, the proposed units per metre equal 1 divided by the product of inverse w, depth and zFar. Ratios outside the open interval from 0.00001 to 1,000,000 are excluded. Read-only overlays supply no depth vote.

CODE.draw[b] Without a fixed reference, require at least eight ratios. Keep those within five percent of the median. At least eight inliers and a strict majority yield a new median for this draw. Values within half a percent of that result contribute tight support.

CODE.consensus[c,d] Across draws a three-percent agreement test needs a strict majority around the initial and refined medians. Fallback clustering needs three draws, at least 32 weighted votes with a cap of 96 per draw and a score over 1.25 times the competing score. wholeInch snaps only scales within 0.75 percent of 39.3700787 units per metre.

## Separate an inferred camera from a reusable shape

CODE.projection[c] Direct fits require accepted faces and a nonplanar fit. Median depth slope and bias propose a common projection. At least three direct draws sharing the camera must support it and constitute a strict majority. An occluded candidate can later use that result. A wholly behind-camera candidate additionally needs a shape verified by forward evidence and rearProjection approval.

CODE.cache[a,e,f] learn collects consistent fits from at least three distinct draw indices across programs. Binding identity checks vertex and instance strides, constant length and each ordered attribute including slot and step. Width and height must match exactly. Lens tangents and far distance use finite relative checks with tolerance 0.00001. Camera translation and rotation are absent from this key.

CODE.refresh[e] apply starts with an empty mesh and needs material, camera, program and valid input rows. A known shape with incompatible projection contributes to changedLens when requested. A compatible program with an unfamiliar nonoverlay shape instead contributes to unfamiliar. A completely absent program is skipped before either count.

## Add evidence without changing a prior fit

CODE.probe[g] Unknown regular programs can be sampled separately before the ordinary return. A scheduled round permits up to sixteen pending draws, 24 attempts, 96,000 elements per draw and 196,608 total. The optional depth copy at WORLD_FINISHED caps the source at nine times 1,048,576 texels. The CPU reader samples a reduced grid and passes private data to an asynchronous survey.

CODE.verify[b,e,g,h] With a frozen reference the survey checks the original dimensions and camera projection. A qualifying draw needs at least four depth matches within one percent, at least a fifth of samples, a supported nonplanar projection and accepted faces. A validated addition can merge alone. Without a reference at least three draws are required. Conflicting merges leave existing shapes intact.

CHECK.split[b,e,f,h] Feed eight inliers and eight outliers to the independent majority test. Separately give an anchored candidate four matches out of twenty, then twenty-one. Finally change only constant length, then only width, on a known binding. Compare scale support, new-shape counts and changed-projection counts independently.
