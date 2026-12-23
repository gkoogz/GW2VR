# Sky recovery and GPU timing in 0.9.50.14

The x64 Release build passed all 93 selected CTest cases, including 48 offline VR cases, and 126 Python tests. The busy HUD fixture timed out once while a separate full-resolution software replay was running. It then passed three isolated runs and the complete serial rerun with unchanged thresholds. This release has not had a live headset test.

## What happened in the headset on 0.9.50.13

The last Heart of the Mists session used the [visibility and lighting build](Release5013.md) in Fixed Mode. The add-on reported a 3,036 × 3,036 world and display per eye in every sampled window. That was the full OpenXR recommendation in this session. The table covers 53 complete reports over 266.12 seconds.

| What advanced | Rate | What the count means |
| --- | ---: | --- |
| GW2 posts | 29.89/s | 52 windows that also reported the game clock |
| True VR stereo pairs | 24.80/s | 6,600 pair intervals. Both eyes count as one update |
| Observed character changes | 16.75/s | 4,457 changes divided by total elapsed time. The rate during movement was 15.57/s |
| Full scenes | 8.03/s | 2,136 scene updates. Camera motion and animation can advance independently |

These rates measure different events. They cannot tell how often the headset displayed a new image. The longest measured character hold was 405 ms. There was one backwards change, zero mixed character samples and zero disagreement between eyes. There is no matched session on the preceding version to establish a frame rate gain.

In the 42 windows reporting retained geometry, each eye considered 108,670 draws. Only 360 had valid bounds available and 240 were wholly out of view. That skipped 1,951,200 of 695,105,919 candidate indices in each eye, **0.281%**. The index count excludes primary geometry, triangle rejection on the GPU and reflection savings. It cannot measure the contribution of those other optimizations. More aggressive removal based on an unverified bound risks visible holes.

The mean times for 2,135 reported imports were 67.41 ms from sealing to readback, 4.67 ms to decode, 23.92 ms in the delivery queue and 3.44 ms to upload. These are elapsed intervals for the captured scene and include scheduling. The renderer can show subsequent headset poses while that work finishes. Adding those intervals to the render time would overstate the cost of a stereo pair.

## Why GPU adaptation could stall

The whole session returned **four** usable GPU timing samples. A device can report a valid timestamp frequency while the timestamps themselves are still pending. The old code released the query set at that point, so the following sample could overwrite a result before anyone had read it. This device ordering is reproducible. There was also a separate issue during this capture. Arming the scene recorder held the world at full resolution even though the adaptive preference showed as enabled. The log alone cannot establish how many samples would have been useful without the recorder.

[StereoGpuTime](../src/StereoGpuTime.h) keeps a single in-flight query set until the frequency and both timestamps are ready. It checks once on a later pair, retains the original map and resolution tags and ignores invalid or stale measurements. [GetData](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-getdata) uses `DONOTFLUSH` throughout. No extra synchronization or wait is added to drawing either eye.

With the existing adaptive setting enabled, the controller now gets a chance to reduce the internal world size under sustained load. It still requires repeated over-budget samples and sustained headroom for recovery. The selected output, interface and field of view stay unchanged. With adaptation disabled, the chosen eye size remains fixed. The recorder now accepts different world and output dimensions. Capturing a frame still has a one-time cost.

| Isolated timing test | First poll | Meter delivered | Stale map rejected | Failed |
| --- | --- | ---: | ---: | ---: |
| Radeon, 1,821 × 1,821 | 32/32 timestamps pending after frequency was available | 31/31 | 1 | 0 |
| Software D3D11, 160 × 160 | 8/8 frequencies pending | 7/7 | 1 | 0 |

The [timing test](../tests/GpuSamplesTests.cpp) first checked the query ordering directly, then repeated the workload through the production meter. It deliberately changed maps on one interval. The device trial used short, paced offscreen clears and copies. It measures query delivery. It does not predict an in-game frame rate.

## What caused the black shapes

A headset eye sees past the edges of objects that obscure the original camera. On a floating island, that can expose sky **below** the horizon. [The lighting pass](../tests/LitStereo.h) previously looked for proof of distant sky along only the far half of the projected line between a viewing direction and the eye. A nearby obstruction could cover every probe. The surviving black shape then followed the foreground object as the headset turned.

The precise probes still run first. For an unresolved empty pixel with the eye projected inside the game camera, the shader can check the remaining line against a 64 × 40 coverage field. Each positive cell needs far depth at a probe and its four neighbors in the same source frame. The search stops short of the point where all the lines converge. It uses the existing sky colors. There is no scene-specific color, material ID or map rule. This adds rows to the shared sky texture and uses its existing draw. It adds no readback. The search is bounded to 32 filtered samples and leaves finite eye depth alone.

### The new capture

The local recorder saved both finished eyes before the HUD and the intermediate passes for the left eye. The full-color replay used the same left-eye input, depth, lens and pose at 3,036 × 3,036. The original program reproduced the same 551,672 empty black pixels as the recorded recovery pass. The new program left **zero**. All depth values were identical and all 4,897,037 finite-depth pixels kept their original RGB. One additional partially covered background pixel changed. This comparison ends before later transparent effects and color grading.

A separate check rendered an empty depth target with the real camera depth and both recorded eye transforms. It asks which viewing directions can obtain sky if uncovered. All 527,365 pure-black pixels in the recorded final left image and all 884,501 in the right image fell on directions that changed from unsupported to fully supported. This is a directional test. The right eye lacks a saved intermediate geometry buffer for a complete color replay.

### Other viewpoints

[The per-eye results](Sky5014.csv) cover seven archived sweeps of eleven poses each. The [aperture test](../tests/SkyRays.inl) replaces color with sentinel values while preserving the original depth and stereo transforms. It excludes previous sky history to test the evidence in one frame. The columns `open_before` and `open_after` count empty pixels still showing the unlit sentinel, `partial` counts incomplete sky coverage, and `other` counts other output on clear pixels. The `finite` column counts nonzero native depth. Each hash covers that eye's resulting finite-depth colors.

| Input | Eyes | Unresolved before → after | Partial before → after |
| --- | ---: | ---: | ---: |
| Two Mists sweeps | 44 | 213,744 → 0 | 609,251 → 434 |
| Five other sweeps | 110 | 942,107 → 942,102 | 221,652 → 60,700 |
| Total | 154 | 1,155,851 → 942,102 | 830,903 → 61,134 |

No previously fully covered sample lost coverage. All 154 finite-depth masks and color checksums matched across 638,737,054 protected pixels. In group C, pose 10 the source camera saw no far-depth pixels at all. That single pair accounts for 942,098 unresolved directions. The remaining four were in group D, pose 3. Neither pair had black gaps at those positions in its archived finished eyes. Source coverage alone is an incomplete test of the final image.

Ten additional full-color left-eye replays preserved every depth and finite-depth color value. One removed another 265 empty black samples. Some partial sky edges also changed. The synthetic two-eye test recovered 504 of 504 samples through an opening near the eye and 502 of 504 with one solid sample per eye. A closed wall, the floor and a small opening exactly at the convergence point stayed protected.

## Cost of the sky change

The device trials compared the lighting programs compiled for 0.9.50.13 and 0.9.50.14. All 27 baked shader identifiers in each test executable matched its corresponding release DLL. Both versions used the same 12 archived left-eye inputs at 1,821 × 1,821 with identical source textures and sampling. The second run reversed both the order of the scenes and the order of the versions within each scene. Each trial used two warmups and eight timed samples per lighting program, with a pause between eyes. The tests isolated lighting and excluded game simulation, geometry and streaming.

| Comparison | Median paired change, 24 pose trials | Faster trials |
| --- | ---: | ---: |
| 0.9.50.14 vs 0.9.50.13, specialized path | −0.0027 ms (−0.08%) | 12/24 |
| 0.9.50.14 vs 0.9.50.13, general path | −0.0172 ms (−0.57%) | 15/24 |
| 0.9.50.14 specialized vs general, before refraction | −0.1754 ms (−5.02%) | 23/24 |

These are medians of per-pose differences. The specialized path's advantage survived the sky fix. Color and depth comparisons between general and specialized programs on each version matched. There is no convincing speed change from the sky fix itself. These trials do not measure the worst-case cost on the new Mists frame, which lacks reference textures for this timing fixture.

## Reproducing the checks

Build the x64 Release targets with tests enabled. The headset and game are unnecessary. The hardware timing probe is opt-in.

```powershell
cmake --build build --config Release --target GpuSamplesTests LitStereoTests LightingCost
ctest --test-dir build -C Release -R '^(GpuSamplesSoftware|OccludedSkySoftware|SceneRecord|EyeResolution)$' --output-on-failure
$bin = (Resolve-Path "build/Release").Path
& "$bin/GpuSamplesTests.exe"
```

From a local capture with camera and eye tables, source depth and both visible depth surfaces, use `--study-sky`. Choose a separate existing output directory and substitute pose numbers from the capture. To compare an earlier renderer, build that renderer with the same aperture test harness. Use the same input folder, distinct tags and a matching log beside each mask set.

```powershell
& "$bin/LitStereoTests.exe" --study-sky $out after 1 2 3 > "$out/after.log"
python "$repo/tools/MeasureSky.py" $out before after
```

[MeasureSky](../tools/MeasureSky.py) needs NumPy. It rejects malformed or mismatched pairs, dimensions, counts, native masks or finite checksums. A lost fully covered direction returns a nonzero exit code after printing the CSV. The report above used 0.9.50.13 as `before` and 0.9.50.14 as `after`. For the separate full-color check on an ungraded native eye, use `--study $out after 0`. The [lighting trials](Release5013.md#reproduce-and-interpret-the-checks) require additional reference textures.

The normal add-on logs `GPU query totals` alongside `Stereo work`. Run [MeasurePlayer](../tools/MeasurePlayer.py) with the Nexus log and `--stalls`. Under `inputs.latest_gpu_queries`, submitted and delivered are cumulative for the active runtime and waiting counts are polls. The reader uses the last complete window only for those counters. Compare this with the per-window spans, actual world size and movement rates. Report a missing measurement separately from a zero time.
