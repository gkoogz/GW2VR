# How often does the view change?

True VR Mode uses three different clocks. Updates run automatically. The renderer chooses the work it can do safely for each frame.

* **Stereo pairs** use a new headset pose for each pair. Both eyes draw the world from their own viewpoint. Slow updates of scenery data should never freeze head tracking.
* **Full scenes** describe what the desktop renderer submitted. Each one updates the draw list, visibility, placement, lighting inputs, material bindings and effects. The builder still processes each visible object, even when the mesh can stay in video memory. A turn can reveal new scenery on the next full scene.
* **Pose samples** carry fresh vertex shader constants on intervening game frames. They can change a character, creature or moving prop while the next full scene is in progress. The eyes use one sample together. These are game samples. There is no predicted animation between them.

## What stays in memory

[MeshResidency](../tests/MeshResidency.h) reuses a private vertex page and validated, rebased indices only after a successful transfer. The game must issue the draw again with the same immutable vertex and index buffers, input range, stride and index width. The producer holds those buffers to prevent address reuse. Neither a retained buffer nor an old pose grants visibility. A changed, instanced, transient or unsupported input follows the full capture path. Two bounded sets of ranges rotate as the world changes. A gap, recalibration or teardown clears them. Existing texture, shader and layout caches have independent checks.

[AnimationFrame](../tests/AnimationFrame.h) checks the camera in each intervening sample and early scene handoff. Repeated instances sharing a binding count once. The producer checks up to 96 constant ranges and collects up to 64 votes. A validated correction applies only to this sample and cannot steer the avatar or the full scene. See [scene registration](Scenery.md#what-prevents-a-jump).

The [scenery history](Scenery.md) has a different job. It can supply a previously visible stationary object near the edge of the game view. There is no character history for that purpose.

## How a pose reaches the eyes

[AnimationCapture](../tests/AnimationCapture.h) observes the game’s indexed draws. It checks immutable bindings, vertex program, layout, ranges, pixel shader, first texture, depth writes and render target. The extra path copies only the vertex constants. Its three staging slots have a 6 MiB payload limit each. There is no wait for a query or a busy readback. When the full list of eligible draws is available, unrelated static objects are skipped.

[PoseMatch](../tests/PoseMatch.h) compares corresponding landmarks on repeated skinned models. The closest match must be unambiguous in both directions. Group overflow, overlapping actors, missing evidence or an excessive jump can prevent a refresh. This is an estimate using submitted geometry. GW2 provides no authoritative character identifier to this path. Replacing one actor with another identical actor at the same position may still be ambiguous.

[AnimationFrame](../tests/AnimationFrame.h) and [AnimationPair](../tests/AnimationPair.h) connect a sample to the current scene and at most its immediate predecessor. A newer pose can appear while the matching full scene is being built. If that happens, the incoming scene can carry forward its own already displayed pose. A new pose must arrive within 120 ms of its scene. If the scene is already over 120 ms old when the eyes use it, the pose needs its own calibrated camera, at least 12 agreeing bindings and a pose age of at most 120 ms. Expiry blocks new stale poses. It does not rewind an already presented pose to an older one during a stall.

Each eye uses the sample’s capture camera for the affected draws. The desktop reference, saved scenery, shadow, reflection and screen-space inputs retain their original timing. Transparent wing effects can therefore lag the animated mesh. The fast path cannot introduce a missing enemy, repair a culled object, or guarantee every piece of a character updates together.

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

```powershell
cmake --build build --config Release --target ReplayBindings
build/Release/ReplayBindings.exe path/to/eyes/animation-eyes.tsv
```

The replay uses synthetic constants with known contents. It checks the upload offsets and camera choice independently for every recorded draw. It does not simulate missed capture deadlines or estimate frame rate.
