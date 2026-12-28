# Developing GW2VR

Use the [Windows build instructions](../README.md#build-the-headset-add-on) first. The main add-on target is `GW2VRLab`. The `tests` folder also contains production headers shared with the graphics tests. Keep the full source tree together.

## Trace a frame

1. [Addon.cpp](../src/Addon.cpp) registers the Nexus entry points, sets up the menu and selects the renderer. [Session.cpp](../src/Session.cpp) manages OpenXR frame timing and the eye images.
2. [Bridge.cpp](../src/Bridge.cpp) pairs the world color and depth supplied by Good Render with the camera that produced them. [LabControl.h](../tests/LabControl.h) handles capture, mode transitions and recovery.
3. [LabEyes.h](../tests/LabEyes.h) adopts each complete scene, latches the pair settings and calls [NativeStereo.h](../tests/NativeStereo.h) to draw the mesh packets. [LitStereo.h](../tests/LitStereo.h) handles light, sky, depth recovery and compositing. The renderer submits later effects against the depth of the corresponding eye.
4. [StereoFraming.h](../src/StereoFraming.h) computes the angular limits used by [LabHeadInput.h](../tests/LabHeadInput.h). [ViewHistory.h](../tests/ViewHistory.h) decides which earlier directions can extend a turn. Keep movement independent of headset orientation when testing any change here.
5. [RigidScene.h](../tests/RigidScene.h) checks agreement between world transforms and the reported camera. [SceneryCatalog.h](../tests/SceneryCatalog.h) tracks stationary placements through consecutive captures. [Scenery.md](Scenery.md) explains how to check actual image motion and interpret the log.
6. [HudExtract.cpp](../src/HudExtract.cpp) compares the world and the native UI on the GPU. [HudQuads.cpp](../src/HudQuads.cpp) checks range data from native label draws. [HudLabels.cpp](../src/HudLabels.cpp) checks visibility and estimates ranges on a smaller grid for other text. [HudDraw.cpp](../src/HudDraw.cpp) draws panels and words for each eye. See the [interface checks](Interface.md#automated-checks).

## Diagnostic storage

Before saving full-size frames or replay output, [configure one shared data folder](RecordingStorage.md) on a separate drive. Developer recorders default to off and their output no longer goes in the build directory.

## Local checks

With a configured build directory, build these targets and run CTest from the source root.

```powershell
$targets = @(
  'GW2VRLab', 'HostTests', 'LabTests', 'StreamReplayTests', 'InstanceTests',
  'WalkAnchorTests', 'WorldTransitionTests', 'HeadHoldTests', 'StrafeTests',
  'MaterialTests', 'LitStereoTests', 'AuditRunTests', 'RegistrationTests', 'ObserverTests', 'PacingTests'
)
cmake --build build --config Release --target $targets
ctest --test-dir build -C Release --output-on-failure -R '^(LabHost|LabRetry|LabLightStart|StreamReplay|Instance|WalkAnchor|WorldTransitions|HeadHold|Strafe|Material|LitStereo|AuditRun|Registration|Observer|Pacing)$'
```

`MenuShots <folder>` draws every page of the menu, the icon and the quick menu into PNG files. Look at them after changing `src/VrMenu.cpp`.

Some checks need a D3D11 hardware adapter. Separate skipped tests from passed tests. For the complete offline group, build the test targets and run `ctest --test-dir build -C Release -L offline-vr --output-on-failure`. For the Python comparisons, install NumPy, SciPy and Pillow in a local Python environment and run `python -B -m unittest discover -s tools -p "Test*.py"`.

## Read a comparison

* Compare the same pose, eye and game capture. The default camera orbits a character, so a screenshot after turning cannot serve as a pixel reference for a headset view.
* [VisibilityAudit.py](../tools/VisibilityAudit.py) projects desktop depth points into both eye images. Outside the current lens it requires observations from two other poses. [CompareVisibility.py](../tools/CompareVisibility.py) checks the same points in repeated runs. It rejects mismatched camera paths. A nearer surface can occlude a sample. Empty depth, disagreement and occlusion have different meanings.
* [AuditBackground.py](../tools/AuditBackground.py) measures when a transparent draw sampled scene colour and returned a sample to its exact pre-pass value. Run `python tools/AuditBackground.py <take-directory> --pose 11` on a local frame audit with material stages and the `late-trace` marker. The tool checks the measured rows against that eye’s before and after images. A trace that reached its memory limit reports `complete: false` and omits the final comparison. A reset is a lead for investigation. It can be intentional. A skyline motion take can also include a `probe-10` file next to `late-trace` in its numbered directory. This selects pose 10 for the trace and its full material references, even during a `revolution` run. Use `--pose 10` to analyse the pair. Poses 1 through 11 are supported. The first valid number wins, replacing one of the two existing samples without increasing the image budget. A `visibility` take still reserves that space for depth.
* Add `--original` to compare the same frame at GW2's lens and position. This uses the 384 × 216 diagnostic replay and samples 32 rows. Both the measured game and replay use identical desktop texel centres. The initial image includes any early refractive draws. Only complete traces report changes missing or unexpected in the replay and changes present in both that differ. Resolution, derivative, and raster edge differences can affect the result. Check the full image before assigning a cause.
* Add `depth-control` beside `late-trace`, then run `python tools/AuditBackground.py <take-directory> --pose 10 --compare-depth --threshold 8` for pose 10. The audit replays the late draws into a private copy of the left-eye colour buffer with the old depth convention. The tool rejects different draw lists or initial samples. It reports which draws became active or disappeared on the sampled rows. Only a complete pair reports a final difference.
* The optional `background-trace` marker in the frame audit root also records `background.tsv` on captures 55 and 181. Each row lists the capture, draw ordinal, element count, whether a scene colour sampler was staged, a resource ordinal and two RGB checksums. Compare the target and texture checksums to distinguish a new image from another read of the same one. This extra audit never runs in the headset DLL.
* [CompareLight.py](../tools/CompareLight.py) compares exposure across nearby receivers. Inspect the images as well. A real shadow or a change of material can also cause a difference.
* [RenderLedger.py](../tools/RenderLedger.py) counts observed material families, staging and eye submissions. See [local observation](Review49.md#optional-local-observation). A submitted draw does not prove any pixel was visible.
* Report how often GW2 supplies new scenes, how old a scene is when displayed, and how often both eyes finish. Test menu transitions, fast head turns, a held right drag with strafing, free look with a left drag, and the world cursor separately. Headset simulation cannot validate comfort or physical input.

Keep the simulated display DLLs, recordings, game resources and local logs outside the repository. Test builds that take snapshots can briefly stall. Use the real OpenXR add-on for play.
