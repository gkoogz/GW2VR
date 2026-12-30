# NAT-01 | System boundary before the installer runs
> base | GuildWars2 Gw2-64 BGFX DX11 pipeline baseline source time model | NAT-02 BOOT-01 SRC-01 TIME-01

@a W anet.dx
@b W anet.req
@c W ms.pipeline
@d W ms.present
@e P docs/Pipeline.md 5-23
@f P src/host/Present.cpp 21-46
@g E PKG26

## Start with a game that can present by itself

SPEC.client[b] The game vendor announced retirement of DirectX 9 in favor of DirectX 11. That sets the client generation relevant to this analysis. An operating system that also exposes DirectX 12 can run this path. The newest API installed on a machine does not identify the interface the process calls.

RECORD.lineage[a] ArenaNet's account of its DX11 beta describes simulation-side work, conversion of render data on workers, draw collection through bgfx and execution on a render thread. Treat this as dated architectural evidence. The exact engine fork, current worker count, shader generator, partition of passes and location of visibility decisions need separate proof on each target build.

SPEC.endpoint[c,d] At the public graphics boundary, a draw depends on its bound inputs, programs, fixed function state and outputs. The application also presents a swap-chain image with a synchronization interval and flags. A thread recording those calls need not see the pixels completed when a call returns.

INFER.before[a,c,d,g] Before adding GW2VR there is a view selected for the desktop, work describing its surfaces, results for those surfaces and a presentation path. The installer supplies no replacement client renderer or server. The add-on can observe some of the work, retain independently usable inputs, render additional views and return to the normal present path. This distinction determines which class of missing information is recoverable.

## Trace four independent questions

LIMIT.identity[e,f] Call the image the user sees on a monitor the desktop result. Call the game's pre-interface color the source image. A final swap image can include in-game UI, windows or work added by another component. A monitor photograph can also include display processing. The source image is neither a dump of world assets nor a composited user screenshot.

INFER.test[a,e] Separate four questions for one landmark. Did the client choose content for the desktop camera? Did a relevant command reach the observed API? Did its pixels survive that target's tests and subsequent passes? Did the display present that result? A single dark pixel answers none of the intermediate questions without additional evidence.

CHECK.reference[d,e,f] Identify the game build and map, view position and orientation, actor movement, zoom, window/client and actual render dimensions, sampling and postprocessing settings, refresh policy, other loaded add-ons and wall-clock interval. Preserve a normal-game negative control when attributing a fault to the add-on. A simulator run with the diagnostic DLL active is a different condition.

OPEN.observability[a,f] Without a contemporaneous capture of the specific client, internal decisions before the graphics boundary remain partly opaque. The comparison baseline in this edition is the operating environment as observed at supported endpoints. Pinning the player add-on does not pin a live service game's executable.

# NAT-02 | From game updates to a stream of device calls
> base | update rendering thread bgfx command ordering culling submit job render | NAT-01 NAT-03 OS-01 CAP-01

@a W anet.dx
@b W bg.api
@c W ms.threads
@d W ms.draw
@e P docs/Pipeline.md 25-31
@f P docs/Visibility.md 5-21,38-40

## Several orders coexist

RECORD.parallel[a] In the engine team's historical explanation, job work can be prepared concurrently and consumed on the graphics side after collection. An observed draw does not carry the timestamp when an entity was simulated. An animation pose, a combat event and a camera orientation may have different ages before any VR work occurs.

SPEC.sort[b] Upstream bgfx documents views and sort keys. Program, view mode and ordering policy can affect the order the renderer executes. This supplies a plausible mechanism for grouping related work. It cannot identify a Guild Wars 2 build's exact sorting policy, key layout or uniform register assignment.

SPEC.threads[c] Direct3D 11 separates the device from contexts. Device operations can support multiple threads. Each context requires single-threaded use or serialization. Independent application producers can ultimately funnel into one ordered immediate-context stream. Observing that stream is compatible with parallel engine preparation.

SPEC.instancing[d] One indexed instanced call describes indices per instance, number of instances, start index, base vertex and start instance. It may represent many visible items. One visible actor can instead require multiple separate calls. Neither a call count nor an instance count alone enumerates objects.

## Which equality survives a new frame

INFER.identity[b,d,e] Two consecutive draw ordinals can refer to different meshes after sorting, a visibility change, a presentation change or a different scene. A reused address can be overwritten. A matching pixel-shader identifier can identify a program family while material resources and per-draw constants differ. Treat order as context and dependency, not a persistent object key.

MATH.capacity[d] With 2,400 indices and 64 instances, a call requests 153,600 index references across the instances. With triangle-list topology and no invalid primitives the input describes 51,200 triangles. Vertex reuse can lower shader invocations. Clipping, pixel coverage, depth rejection, blending and later full-screen work decide how expensive the image is. Record all denominators before using counts for cost.

CHECK.reorder[d,e,f] Hold the game camera still. Group commands by source target family, actual data interval, primitive identity, shader, instance layout and a verified content identity. Vary one visible object or one camera direction. If equal ordinals exchange identities while independently identified meshes remain stable, discard the ordinal association and rerun the test.

OPEN.fork[a,b,e] A generic upstream backend may bind distinct constant buffers to the vertex and pixel stages. Only the bindings and use sites in the target trace constrain which data must change for an extra camera. No universal camera byte offset follows from the renderer's name.

# NAT-03 | A draw is a transaction over prior state
> base | pipeline IA VS PS rasterizer viewport blend stencil bindings resources DSV RTV SRV | NAT-02 NAT-04 OS-01 CAP-01

@a W ms.pipeline
@b W ms.draw
@c W ms.uniform
@d W ms.raster
@e W ms.om
@f W ms.blend
@g P docs/Pipeline.md 7-11,25-31

## Read the state at the draw boundary

SPEC.geometry[a,b] The input assembler interprets streams through their strides, offsets, layout, topology and index format. Instancing introduces a separate progression of instance inputs. Programmable vertex work can depend on resource reads and generated identifiers. Later stages may change the primitives again. Replaying a triangle list requires establishing which stages were actually active.

SPEC.ranges[c] A constant buffer allocated once can expose a different range to a vertex shader on each call. Where the 11.1 range contract applies, track the first constant and number of constants alongside buffer identity. The unit is the 16-byte constant. Treat a full-buffer binding separately from a subrange. Keep pixel-stage and vertex-stage slots in independent namespaces.

MATH.address[b,c] A buffer interval starting at constant 32 begins at byte 512. If the shader addresses register 4 in that interval the byte offset is 576 relative to the allocation. A draw with index offset 24 in a 16-bit index buffer adds 48 bytes to the bound index offset. A signed base vertex affects the resulting vertex index, not that byte address.

SPEC.coverage[a,d] Clip position precedes homogeneous division, viewport mapping and rasterization. A valid mesh can generate no samples because of clipping, facing, subpixel coverage or scissoring. A fragment can still fail depth, stencil, sample coverage or a program's own discard. Distinguish an absent input from an input with zero surviving samples.

## What binds the effect to the original view

SPEC.output[e,f] Active render-target views select resource subranges for writes. Simultaneous reads of overlapping output storage are restricted. The output merger can combine incoming values with previous target contents and selective channel writes. A later draw may read a result computed early in this frame or a result carried from an earlier one.

INFER.repeat[a,e,f,g] Redirecting the final color target and changing a projection matrix leaves every screen lookup, prior depth test, scissor, copied scene, independent pixel-stage matrix and blend dependency in question. A rendering discrepancy can survive even when two projected vertex silhouettes align to subpixel precision.

CHECK.minimal[b,c,d,e] Choose a draw family. Record its effective buffer intervals, bound input and output subresources, viewport/scissor, program identifiers, raster state, depth/stencil behavior and draw arguments together. Reconstruct in one original-camera target. Check depth and coverage before material color. Then perturb only the viewing origin. A failure at the original camera points to missing state or order before stereo enters the diagnosis.

# NAT-04 | One observed frame from shadows to final copy
> base | frame4500 pass fixture shadow cascade AO linear opaque exposure bloom UI | NAT-03 NAT-05 SRC-01 LIT-01

@a W ge.fix
@b W ge.frame
@c P docs/Pipeline.md 13-23
@d P docs/Rendering.md 12-21
@e W ms.om

## Interpret the fixture as a dependency graph

RECORD.basis[a,b,c] The outside recorder groups changes of output bindings into 21 segments for frame 4500 at 3440 by 1440. Its boundary rule is part of the result. A recorder grouping by render phase, shader, event annotation or target clears could produce a different count from the same graphics work.

RECORD.early[a,b] Segments 0 through 2 are consistent with shadow and helper work. A depth-only atlas can contain several light-space views. Segment 3 contains 932 draws into full-size BGRA color with depth. The next two segments produce full and reduced single-channel float targets. A reduced occlusion stage and full-size reconstruction follow.

RECORD.middle[a,b,c] An additional lighting stage precedes a block of 728 draws associated with transparent and effect work. A surface can be forward shaded and still participate in a later screen-dependent lighting operation. The trace alone cannot prove a universal deferred renderer or guarantee that a recoverable material buffer exists for every pixel.

RECORD.tail[a,b,c] Downsampling and an exposure statistic precede adjustment, bloom-related work, combination, later edge processing and a copy. Interface rendering and a smaller offscreen target precede the final swap result in this sample. This leaves several legitimate candidates for the colloquial phrase game image. Name the desired boundary before acquiring a resource.

## Reconcile apparently incompatible findings

RECORD.alternate[d] Earlier GW2VR investigation compared two sets of instanced work with matching expanded counts. The early material was largely normal-like. A later depth-writing color pass recovered usable scene appearance. That observation belongs to a particular capture method and history. Equality of instance counts did not imply equality of outputs.

INFER.classifier[a,b,d,e] A robust classifier joins evidence from target dimensions relative to the current scene, format and selected mip, order of writes and reads, availability of depth, geometry density, program families and known semantic callbacks. A hard-coded ordinal would treat an inserted reflection or a missing optional pass as a permanent phase shift.

CHECK.patch[a,c,d] After a game update, vary one feature and keep the camera pose stable. Reconstruct the dependency chain for opaque depth, readable depth, color before and after effects, UI and final copy. A change in event count with the same causal edges can preserve classification. An unchanged count with a different consumer requires revalidation.

OPEN.version[b,c] This external fixture cannot certify current render order in a competitive map, a cutscene, a preview, an underwater scene or a configuration with additional add-ons. Keep such classes explicitly unobserved until traced.

# NAT-05 | The depth sample and its missing information
> base | R32_FLOAT opaque axial zfar near depth normalized sky mask DSV metric | NAT-04 NAT-06 DEP-01 EYE-01

@a P third_party/good_render/good_render.h 47-66,108-139
@b W ms.depth
@c W ge.frame
@d P docs/RearVisibility.md 5-16
@e W gr.doc

## Name the representation

SPEC.test[b] Depth and stencil functions compare incoming samples with existing storage according to state. The depth storage used by the pipeline for visibility can have a different representation and lifetime from a readable single-channel texture exported for a later effect.

CODE.observer[a] When the external game is observed through the bundled service, the interface defines linear_depth as a normalized opaque view-depth surface. Its metric scale is the moment's z_far. The sky marker is one. The documented camera projection has its own near and far planes. It is unsafe to apply those planes to the exported texture as though it were raw hardware depth.

MATH.axial[a] For a valid normalized sample d and same-frame scale F in metres, axial distance Z equals d times F. With d = 0.02 and F = 1,000 m the axial distance is 20 m. For a ray with signed slopes (0.6, 0.8) relative to positive forward, view position is (12,16,20) m and path length is 28.284 m. Treating the 20 as a radial range moves this surface toward the observer.

MATH.separation[a] An eye displaced horizontally by 0.032 m sees an approximately 0.0016 change in horizontal tangent for a point 20 m forward under parallel axes. At 2 m this becomes 0.016. With a 1,500-pixel focal scale the corresponding magnitudes are 2.4 and 24 pixels. These illustrative values explain why a small depth classification error becomes particularly obvious on nearby silhouettes.

## Negative space

INFER.overlap[a,c,e] If the nearest depth writer was a rock and the subsequent color included glass and a particle in front of it, attaching that color to the depth writer transports several distances as one. Separating them requires additional observations. A blur, depth dilation or safety border may reduce a seam without identifying the transparent layer's world position.

LIMIT.disocclusion[a,d] A source ray usually provides at most one opaque depth here. A camera move can uncover parts of a road, cliff or canopy absent along every recorded ray. Additional scene draws, history or another real viewpoint can supply evidence. An extra arithmetic transform on the single sample cannot.

CHECK.fixture[a,b] Verify three independent regions with a near occluder, a textured back plane and a clear sky. Validate the depth tag and metric scale, then compare the two eye outputs during translation. Foreground that follows the back plane suggests layer attribution. An error increasing toward the edge at fixed axial distance suggests an axial-versus-radial or tangent error.

# NAT-06 | Camera, lens and observer are independent variables
> base | aspect ratio FOV parallax zoom angular solid angle vertical horizontal tilt | NAT-05 NAT-07 CTL-01 EYE-01

@a W anet.camera
@b P third_party/good_render/good_render.h 47-66,108-120
@c P src/Project.cpp 12-39
@d P docs/CameraControl.md 12-40,42-57
@e P docs/Pipeline.md 33-37

## Geometric contract

RECORD.controls[a] ArenaNet has described independent camera settings including field of view and collision sensitivity. A zoom or obstruction can move the source origin. Changing field of view can change the footprint of the visible world at constant origin. A similar looking composition at one distance does not make the two operations interchangeable.

MATH.lens[b,c] Given symmetric vertical field v in radians and actual scene aspect a, the tangent half extents are tan(v/2) and a times tan(v/2). Horizontal angle is 2 atan(a tan(v/2)). At illustrative v = 75 degrees the horizontal angle is 107.512 degrees at 16/9, 91.309 at 4/3 and 75 at 1. Holding v fixed and squaring the actual projection can remove over sixteen degrees at each horizontal edge.

MATH.offset[b,c,e] With equal centers, zero roll and symmetric 100-degree target width, the first example leaves approximately 3.756 degrees of pure yaw margin per side at the central row. Other rows, asymmetric eyes, canted axes, displaced centers and retained overscan change this. A point at range r seen from a laterally displaced eye b moves by atan(b/r) in the simple on-axis case. The correction is depth dependent.

CODE.coverage[c] The rotation-only estimate samples a 32 by 32 lattice of directions. This is a lens-overlap proxy before translation and occlusion. A pixel-weighted rectangle, a distribution weighted by solid angle and a visible-lens region can yield different percentages for the same orientation.

## A stronger impossibility test

MEASURE.axes[d] A prior simulator study measured a source-to-eye-midpoint distance of 7.342 m during a 30-degree test turn in Fixed and 0.042 m in Orbit. The larger Fixed gap grew to 25.375 m in the 120-degree condition. These are location and zoom specific. They establish that a successful change in direction can coexist with large positional disagreement.

MEASURE.visibility[d] Even with origins and directions matched in that investigation, the measured desktop lens covered 40.55% of the submitted left rectangle and 63.26% by solid angle. A separate saved-view test counted depth-bearing pixels in the proposed lens. The denominator determines which number answers a coverage question.

CHECK.counterfactual[c,d] First match full view transform including roll, then vary only the four lens tangents. Next hold tangents and change only origin. Record missing edge rays separately from occluded interior surfaces. A one-source-eye design has to pass both checks before it can replace a native eye.

# NAT-07 | Where visibility is lost and how to locate it
> base | culling visibility frustum occlusion LOD terrain gateway coverage pop-in | NAT-06 NAT-08 SRC-01 HIST-01

@a P docs/Visibility.md 3-21,23-40
@b P docs/RearVisibility.md 5-17
@c W ms.raster
@d W ms.depth
@e P third_party/good_render/good_render.h 30-44,108-139

## Observable checkpoints

INFER.stages[a,c,d] Possible losses include eligibility or streaming in the engine, camera-dependent selection, omission from monitored API families, add-on admission or staging, transformation, clipping, face rejection, coverage and depth. Later color operations can also conceal intact geometry. Search from earliest independent observation toward final output. The first absent evidence bounds the investigation.

MEASURE.gate[a] The Lion's Arch four-direction investigation tracked two mesh families across selected early, color, eligible and staged windows. The gate and road were present near 182.56 and 98.18 degrees, absent in the three initial forward windows and absent again after returning to 0.21 degrees. The selected camera and direction changed while the avatar stayed put.

MEASURE.surface[a] In the saved two-eye comparison the rear gate region went from 0 to 240,000 samples of native depth out of 240,000. The road already had 188,104 out of 198,400 samples, yet none were closer than 50 m. The combined sources supplied 151,624 near road samples. A binary test for nonempty pixels would have hidden most of that failure.

LIMIT.attribution[a,e] Absence before the add-on's observed admission point is consistent with upstream visibility selection. It cannot distinguish a CPU frustum from an occlusion list, a distance decision, a resource issue or an unobserved command path. The service's after-opaque callback is already downstream of opaque submission. Changing the pose attached to a finished image cannot request omitted game draws retroactively.

## Preserve the distinction in future tests

CHECK.material[a,b] Capture the same landmark from a source view where it is definitely visible and one where it falls out. Identify its contribution in depth and color. Record whether the command, identity, instance bounds and transformed eye coverage survived at each stage. A matching index count alone can collide. Keep independent class and position evidence.

CHECK.temporal[a,b] Repeat at rest, during a turn and after translation. Inspect newly exposed areas by angular sector, distance and depth error against an actually facing source. Include the upper half, lower half and close and far bands separately. Report how long the gap lasted and whether it closed only after another turn.

LIMIT.history[a,b] Frozen extra directions demonstrate recoverability when a compatible draw was supplied elsewhere. They cannot show current animation, newly spawned objects or unseen geometry after a walk. Dynamic content requires a more recent observation than static scenery.

# NAT-08 | Four image sizes and why savings do not multiply
> base | render sampling subsample supersample desktop resolution client swapchain eye viewport | NAT-06 NAT-09 ENV-01 DEP-01

@a W gw.options
@b P third_party/good_render/good_render.h 55-65,108-139
@c P docs/DisplayCompatibility.md 5-56
@d W ms.om
@e P docs/CameraControl.md 42-55

## Compare equal quantities

RECORD.sampling[a,c] The game's Render Sampling option changes the resolution at which the world is rendered before display. The source that reaches the add-on can be softer even while menu glyphs remain sharp. The option is different from both the operating system's display scale and the per-eye request.

CODE.spaces[b] Distinguish client pixels, scene target pixels through WORLD_FINISHED, later UI target pixels and each service mask's actual dimensions. The service publishes pixels_per_window_pixel and a scene aspect. A scene-depth sample used by an interface overlay may require conversion by screen fraction. A texture's bound mip and sampled rectangle are part of its identity.

MATH.pixels[b,c] A 2560 by 1440 scene has 3,686,400 pixels. A 1792 by 1008 scene has 1,806,336, exactly 49% of that count. Two 1821-square eye targets still contain 6,632,082 pixels in either condition. These counts are active image areas. They exclude overdraw, extra surfaces, format width, sample count, reuse and compression.

MEASURE.study[c] In six private-instance runs with a stationary avatar, 80 Hz simulated views at 60%, Native versus Subsample produced 49.93 versus 52.08 new pairs/s and 47.93 versus 51.39 distinct scenes/s. The 95th percentile pair ages were 40.72 versus 38.22 ms. These are means of run statistics for the turn interval. A pooled tail percentile would answer another question.

## Why aspect ratio belongs in a separate experiment

INFER.square[b,c,e] A surface with fewer texels over the same angles alters sampling density. A changed aspect can change the angular domain and the set of draws selected upstream. A floating panel can change perceived layout without forcing either change in the original scene. A square client, square HUD projection and square eye allocation are therefore three different experiments.

CHECK.edges[a,b,d] Record dimensions at scene generation, UI composite, depth lookup, swap and both eyes independently. Test a thin leaf, a high-contrast cast boundary and a cursor near a ledge. Check for one-pixel offset, filtering differences and jumps between depth layers. Keep native source and identical presentation settings as the quality control.

LIMIT.scale[c] The historical result excludes the headset transport, physical wearer and crowded combat. A reduction of 51% of source pixels giving about 4.3% more pairs is evidence against scaling total throughput directly with the desktop pixel count.

# NAT-09 | Screen coordinates are dependencies, even on a mesh
> base | SSR SSAO projection light stencil silhouette water depth alpha sorting | NAT-04 NAT-05 LIT-01 FX-01

@a W ge.post
@b W ms.blend
@c W ms.sample
@d P third_party/good_render/good_render.h 30-44,122-139
@e P docs/Pipeline.md 17-23,27-31
@f W ms.srgb

## Different origins leave different residuals

RECORD.evidence[a,e] The documented desktop chain contains work that reconstructs spatial information from screen measurements and work that processes color at multiple resolutions. The existence of a texture attached to a mesh does not establish the coordinate system of all its inputs. Exposed reflected scenery, screen depth, projected shadow lookup and a uniform per-surface color can coexist.

CODE.tags[d] The provider distinguishes the copied prepass mask from later radiance. In the documented mask, alpha times 255 has examples including zero, one, three and five. Their meanings include ordinary surfaces, decal exclusion, foliage and characters. These codes describe this input. An unrelated image can instead carry opacity or another quantity in alpha.

SPEC.sample[b,c,f] Sampling combines a resource interpretation with coordinates and sampler state. Blending can use the existing destination. Color-space conversion can be implicit in a view. A test that reports only the final RGB lacks the provenance to identify which operation moved the edge.

MATH.disagreement[d,e] For an illustrative source camera displaced sideways by b, two points that line up in the eye at depths z1 and z2 disagree in source tangent by b times (1/z1 minus 1/z2) in a parallel-camera model. At b = 0.25 m and depths 2 and 20 m that difference is 0.1125. Projected through a focal scale of 1,200 pixels it spans 135 pixels. This can look like a cast shadow although the construction has no light source.

## Find the first inconsistent space

CHECK.trace[a,d,e] Pick a near silhouette crossing a far surface. For the same eye sample, record eye pixel, reconstructed world point, source UV, expected and observed axial depth, tag, material owner and destination before and after the suspected operation. Vary translation alone. Then change only yaw. Look for an orphaned edge following source projection rather than the new geometry.

CHECK.order[b,d] Verify whether transparency depends on the old scene depth, a prior resolved color or a freshly drawn eye target. Inspect the removal of a single effect only in isolated replay. If turning off that draw reveals a hole already present behind it, classify the earlier hole separately.

OPEN.alias[a,e] A bright contour is insufficient evidence of screen-space reflection. Alternatives include an occlusion tag, cross-frame color transfer, an invalid history read, copied coverage or a second blend. Names for visual symptoms belong in the search index. The responsible pass needs evidence.

# NAT-10 | What independent observers can report
> base | MumbleLink SharedMemory camera pose timing service GoodRender ABI Nexus device | NAT-01 SRC-02 SRC-06 BOOT-08

@a W gw.link
@b W gr.doc
@c P third_party/good_render/good_render.h 9-18,30-66,108-140,289-323
@d P src/MumbleUi.h 4-16
@e P docs/Pipeline.md 7-11,25-31

## Four observation points, four clocks

SPEC.telemetry[a] The game publishes live positional and contextual data through a named MumbleLink mapping. Process identity, a changing tick, viewport-relevant camera vectors, map information and UI flags answer questions about the writer and game state. Reading the mapping does not select a draw or wait for its GPU work.

CODE.flags[d] The reader treats bit masks 1, 8, 16, 32 and 64 as map-open, focus, competitive, text and combat. A focused competitive map is possible. The helper tests map, absence of game focus, then text. It does not infer text entry from being in combat. Missing or stale telemetry still requires a policy at the caller.

SPEC.moments[b,c] Good Render supplies phase-specific observations on the game's rendering path. The interface exposes a camera, dimensions, depth scale and views for the associated moment. Its copy of the camera applies to the rendered frame. The service is additional software, even if another add-on already supplied it before GW2VR started.

RECORD.binding[e] The earlier TexRip technique inspected resource bindings on the immediate context and managed an overlay. This is a useful ancestry for obtaining a device and observing material changes. Seeing a texture view being bound does not give the later contents of that view, a complete camera or final UI ownership.

INFER.present[b,c] Normal late add-on presentation provides a place to submit an overlay. Waiting until the composed image exists forfeits direct access to some underlying colors. Reconstructing nameplates under a later window benefits from observations made before windows. No amount of precision in a late screenshot can invert an arbitrary opaque replacement.

## Classify source age

CHECK.pair[a,b,c] Compare writer identity, current link tick, render camera, target epoch and application pose at their individual acquisition times. With a moving camera, a newer live transform applied to an older image can create apparent wobble. Repeat while stationary to separate a temporal mismatch from a fixed registration error.

LIMIT.source[c,e] Availability of a service binary, success subscribing, receipt of a callback, validity of the camera and compatibility of an individual resource are separate conditions. A useful incident report identifies the first condition that failed. The bundled header is a service contract. It is not documentation of privileged access to the game's internal visibility database.
