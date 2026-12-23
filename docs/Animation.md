# How often does the view change?

True VR Mode can refresh four parts of the image independently. Updates run automatically.

* **Stereo pairs** use a new headset pose for each pair. Both eyes draw the world from their own viewpoint. Slow updates of scenery data should never freeze head tracking.
* **Full scenes** describe what the desktop renderer submitted. Each one updates the draw list, visibility, placement, lighting inputs, material bindings and effects. The builder still processes each visible object, even when the mesh can stay in video memory. A turn can reveal new scenery on the next full scene.
* **Pose samples** carry fresh vertex shader constants and selected player vertex ranges on intervening game frames. They can change a character, creature or moving prop while the next full scene is in progress. The eyes use one sample together. These are game samples. There is no predicted animation between them.
* **Particle samples** replace the geometry and constants of compatible transparent draws between full scenes. Both eyes share a sample. A new material, a changed texture or an incomplete group needs a full scene. The game still determines which effects reach the renderer.

## What stays in memory

[MeshResidency](../tests/MeshResidency.h) reuses a private vertex page and validated, rebased indices only after a successful transfer. The game must issue the draw again with the same immutable vertex and index buffers, input range, stride and index width. The producer holds those buffers to prevent address reuse. Neither a retained buffer nor an old pose grants visibility. A changed, instanced, transient or unsupported input follows the full capture path. Two bounded sets of ranges rotate as the world changes. A gap, recalibration or teardown clears them. Existing texture, shader and layout caches have independent checks.

[AnimationFrame](../tests/AnimationFrame.h) checks the camera in each intervening sample and early scene handoff. Repeated instances sharing a binding count once. The producer checks up to 96 constant ranges and collects up to 64 votes. A validated correction applies only to this sample and cannot steer the avatar or the full scene. See [scene registration](Scenery.md#what-prevents-a-jump).

The [scenery history](Scenery.md) has a different job. It can supply a previously visible stationary object near the edge of the game view. There is no character history for that purpose.

## How a pose reaches the eyes

[AnimationCapture](../tests/AnimationCapture.h) observes the game’s indexed draws. It checks immutable bindings, vertex program, layout, ranges, pixel shader, first texture, depth writes and render target. Most updates copy only the vertex constants. Three normal staging slots each accept up to 384 rows and 6 MiB of constants. If all three are busy, two smaller slots can still capture the protected character group. Each of these slots holds up to 96 rows and 2 MiB of constants, including at most 48 independent camera checks from unambiguous immutable meshes. Space for the character is reserved first. The extra slots stay idle when there is no protected group or the group cannot fit. The game device batches whole constant buffers into [readback pages](../tests/ConstantReadback.h). The CPU maps each populated page once per successful read. On a busy page it resumes from the first unread draw. A GPU marker after decals can release a completed set of opaque character draws early. A later part of that same character forces the entire sample back to the final marker. Verified dynamic pieces have a separate limit. There is no wait for a query or a busy readback. When the full list of eligible draws is available, unrelated static objects are skipped.

[PoseMatch](../tests/PoseMatch.h) compares corresponding landmarks on repeated skinned models. The closest match must be unambiguous in both directions. Group overflow, overlapping actors, missing evidence or an excessive jump can prevent a refresh. This is an estimate using submitted geometry. GW2 provides no authoritative character identifier to this path. Replacing one actor with another identical actor at the same position may still be ambiguous.

[AnimationFrame](../tests/AnimationFrame.h) and [AnimationPair](../tests/AnimationPair.h) connect a sample to the current scene and at most its immediate predecessor. A newer pose can appear while the matching full scene is being built. If that happens, the incoming scene can carry forward its own already displayed pose. The normal admission interval is 120 ms. The full-scene post can also supply its own small pose packet. If a subsequent update is available while the scene has still not been read after 96 ms, the producer can check the live pieces against the preceding table. A saved early packet can enter the new scene only after the new table confirms the body, attachments and all links again. A pose shown on an older scene needs its own calibrated camera with at least 12 agreeing bindings. There are separate limits for the time between capturing a mesh and sampling its pose, and for the age of that pose on its first display.

* A complete, verified group of skinned and streamed parts may advance up to 240 ms from a linked scene. If the group comes from the exact same mesh table with the same start time, it may advance up to 360 ms. The travel allowance stops growing at 120 ms. A new sample normally has to be at most 120 ms old.
* An independent live draw with its own measured projection and a complete group can use a resident table for up to 1 second. Across a scene boundary, this requires the immediate successor and a second identity check against the old table. An early packet includes only linked nearby pieces. Camera witnesses are removed from the packet after verification. The same pose and travel limits apply.
* The first headset check across the 120 ms deadline can take a complete, verified pose up to 160 ms old. The prior check must have been on time. On the exact same mesh table or a verified live transfer this also covers the first check after the GPU returned the sample if the previous check could not have seen it. The original capture time never changes. An ordinary linked scene must still be within 240 ms. Only a direct handoff can preserve the previous check time. A draw that arrived in the same clock tick as the previous poll can qualify only when the renderer has never inspected that live scene and draw number. A second look at a rejected packet cannot use that exception.

These checks preserve the same projection, travel and mesh constraints. A separate slot protects the last complete player update when a bystander draws later. Expiry closes admission for a new sample. Both eyes can keep a previously displayed pose until its scene changes. No interpolation or movement prediction is applied to body parts. The [current timing comparison](Release5011.md) and [earlier pressure tests](Release5010.md) include the measured stalls and limits.

Each eye uses the sample’s capture camera for the affected draws. The desktop reference, saved scenery, shadow, reflection and screen-space inputs retain their original timing. Some transparent wing effects can therefore lag the animated mesh. The fast path cannot introduce a missing enemy, repair a culled object, or guarantee every piece of a character updates together.

## Keeping light on a moving surface

The renderer records the projected corners of each eligible triangle on the GPU, once from the reference draw and again for the current eye. It uses the correspondence to find where the visible point on a moving triangle was shaded. The source must belong to the same tagged draw at a matching depth. The destination must still own the eye depth. Anything uncertain keeps the ordinary shading. This uses the actual vertex shader, including animation and clothing deformation. It cannot provide reference shading for a surface hidden from the game camera.

The stream holds up to 393,216 vertices per view, with nearby player parts first. It stays on the renderer device. No mesh or pixel readback is needed for this step.

## Refreshing effects

The capture thread compares dynamic indexed transparent draws to the active scene, including their shaders, resources, layout, constant buffer sizes and draw state. It copies bounded geometry and constants into a three-slot staging ring without waiting on the GPU. The renderer validates every index, group size and camera before updating existing draws in the original transparency order. It cannot add another copy of the effect. A missing or ambiguous match keeps the scene version. Expired updates cannot cross into a new map.

Run `python tools/MeasureParticles.py path/to/eyes` on a simulator recording with `particle-pair.tsv`. Each new packet counts once, regardless of the number of effects inside it. The tool checks both eyes and compares the pair sequence with `animation-eyes.tsv` when present. It rejects lost lines. A packet rate cannot establish the rate of a particular bullet trail.

## How the player gets priority

[PlayerGeometry](../tests/PlayerGeometry.h) measures the location of possible character parts relative to the current player. Space for nearby parts is reserved within the existing 384-row queue before ordinary draws can fill it. If a visible model has several identical instances, the producer must capture the candidates as a group and match them before applying selection. A depth-only or otherwise incompatible pass cannot use up the main pass’s place.

An attachment needs evidence from a nearby animated body sharing the same source texture view, a supported vertex layout, a bounded zero-based index range and positions close to the player. The capture thread groups original Direct3D shader resource views while their references are held. It sends only scene-local numbers to the worker. Changing how a texture is copied, cached or shared between devices cannot affect this comparison. No names, shader lists, item numbers or specific triangle counts identify the character. A neighbor can also receive priority, and an unsupported attachment can still update only with a complete scene.

An index count alone cannot predict the last vertex referenced by a piece of clothing. For sparse indices on a small dynamic binding, [PlayerGeometry](../tests/PlayerGeometry.h) can inspect the rest of that binding. The whole piece must fit in 256 KiB. The additional data across all pieces must fit in 768 KiB and in the existing scene and inspection budgets. Actual indices and position checks still decide how many vertices belong to the player.

When GW2 replaces a dynamic buffer, the producer copies the ranges used by that draw before the game can discard them. It compares the complete index sequence and checks the new positions before admitting the piece. A changed or ambiguous match waits for a full capture. A missing piece holds its connected group at the last matching pose where possible. A handoff into an older scene must also cover that scene’s selected members. If the entire group cannot fit, the complete scene supplies it. The two eyes share one upload and the same sample camera.

The inspection pass can stage at most 48 candidate ranges totaling 12 MiB in a full scene. The pose path accepts up to 16 pieces, 256 KiB each and 768 KiB of vertices combined, plus the index data needed for comparison. The limits bound work. They do not guarantee that every attachment or actor will qualify.

## Why a moving character can appear twice

The game image can still show a body at its previous position after both eyes have drawn the next pose. A gap-filling pass can mistakenly bring those old pixels back. A successful pose update alone cannot detect this.

[PoseCoverage](../tests/PoseCoverage.h) labels the visible source draw during the neutral depth pass. There are 255 nonzero stencil labels per scene. Player draws have priority, followed by other animated characters and moving props. Stationary foreground geometry clears the label wherever it wins the depth test. If the scene lacks a separate lighting pass, the renderer uses the first eye as scratch before drawing its normal image.

The [repair shaders](../tests/LitStereo.h) check the label, the old surface depth and the set of updates actually bound for this eye. Only an old sample that passes all checks is excluded. A fresh scene, unsupported stencil format, unmatched draw or exhausted label budget leaves the ordinary repair path available. A matching depth at the center takes priority over neighboring labels at a silhouette.

The log's **Repair tags / updates** counts show how many updated parts in verified player groups had this protection in each eye. They cannot measure how many pixels were visible or whether a headset user saw a trail.

## Checking player updates in a game session

The regular add-on writes one `Actor` line per stereo reporting window when the renderer receives both eyes. To inspect an existing Nexus log, run the following from the source directory.

```powershell
python tools/MeasurePlayer.py "path/to/addons/Nexus/Nexus.log" --windows --stalls
```

Use `--stalls` to compare the slowest movement window with the longest individual hold. They can happen at different times. The report uses windows that record movement, contain an assembled actor in at least 90% of measured pairs and have no split, reversed or mismatched poses. A five-second average can hide a 200 ms hold. Older logs without hold measurements show `null`. The window number counts completed reports in this file, while the serial can restart with a new session.

During a hold, repeated pairs mean the headset received additional submissions with the same pose. A long gap between submissions can occur in that same hold. The desktop post rate uses its own clock. A slow game post in the same window may have happened before or after the hold. The timing report cannot establish which component caused it.

The tool reports stereo pairs, full scenes and observed changes in the newest grouped pose timestamp per second. Coverage shows the fraction of measured pairs that included both types of part. If no group qualified, the player rate is unknown. A repeated pose can serve multiple stereo pairs. The draw counters count submitted pieces in one eye after comparing both eyes. A fresh binding uses the latest packet, which may already have been used for a previous pair. Retained draws use an older sample.

The `Game posts` line measures the time between Nexus PostRender callbacks while VR is projected. It starts after a complete reporting boundary. Its clock runs on the game thread, so its elapsed time can differ slightly from the duration reported by the headset. An interruption, missing boundary or VR restart discards the partial interval. These callbacks measure the supply of source frames while the mod runs. A separate measurement with the mod off would be needed to isolate its cost.

Look at `by_motion.movement` in the summary. Compare `game_posts.per_s`, `stereo_per_s` and `pose_changes_per_s`. A low game rate limits how many distinct poses are available. A large `longest_hold_detail.peak_pair_gap_ms` close to the length of a hold points to a gap in stereo delivery. Many `repeated_pairs` during the same hold indicate that the renderer kept submitting the same character pose. Multiple causes can overlap. Older builds lack some of these fields.

A backward timestamp, a mixture of sample times within a group, or a disagreement between eyes flags that reporting window. A change in which nearby character qualifies can also affect the newest time. These counters measure submitted draws. They cannot establish pixel visibility, identify a particular character or measure the motion a person sees through the headset. The normal log contains no mesh data, coordinates or images from this check.

## When an update is incomplete

[PoseContinuity](../tests/PoseContinuity.h) can keep a previously presented draw on its most recent pose when the next sample has no update for it. Each row keeps the camera used to draw that pose. The renderer checks the slot and constant-buffer size, then uploads the missing rows alongside the new sample in one transfer. New data has priority under the 6 MiB limit.

The full scene controls visibility. A missing update cannot create another copy of a mesh. On a scene change only an update originating in the incoming scene can follow it. Its slot correspondence, time, player position and lens must still match. The eye transform is recomputed from the original capture camera. A changed channel, pause or map reset discards pending rows.

## Measuring a simulator recording

Run the following against the folder containing `animation-eyes.tsv` from a local frame audit.

```powershell
python tools/MeasureAnimation.py path/to/eyes
```

The tool checks matching left and right rows before skipping the first five scene numbers for timing. Rates use the number of changes over elapsed time. A newer sample shown on two successive scenes counts once. A pair with no skeletal draws provides no evidence of a character pose. The reported rate is for the aggregate stream whenever at least one skinned draw uses a pose. Use the separate coverage, age and reversal counts as well. None of these counters measures what the headset compositor ultimately displays.

With `motion-survey` and an extended per-draw recording, use `--shape N` for a shape label in column 3 of `structure.tsv`. Match the visible character back to its scene and draw using the optional owner pass. Only unique shapes within a scene can be tracked this way. The low bit of each extra eye column flags animation constants and bits 1–15 give the source draw index. For a held update the remaining bits encode the time gap plus one in milliseconds (16–23), the difference in scene numbers (24) and the original ordinal (25 and up). The same label across maps or runs has no meaning. Keep recordings local.

The `bindings` result counts drops in the timestamp of the same skinned draw within a full scene. It reports held rows separately. Use `--skip 0` to include startup. For older extended recordings without held rows, the offline replay checks the same draw and time sequence with the new selection code.

With individual draw records, `pose_age_ms` uses the newest pose actually applied to a skinned draw in each pair. `oldest_skin_age_ms` reports the other extreme. An update that only moved a rigid object leaves the skinned clock alone. Older traces without draw IDs can only estimate age from packet timing.

```powershell
cmake --build build --config Release --target ReplayBindings
build/Release/ReplayBindings.exe path/to/eyes/animation-eyes.tsv
```

The replay uses synthetic constants with known contents. It checks the upload offsets and camera choice independently for every recorded draw. It does not simulate missed capture deadlines or estimate frame rate.
