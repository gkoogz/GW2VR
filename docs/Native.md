# GW2 VR 0.4.0 · Textured stereo in Heart of the Mists

**The renderer sent real GW2 triangles and their texture-dependent materials to two simulated headset eyes.** The broadest successful capture contained 306 textured draws. It lit 21.3% of the left eye and 24.5% of the right at center. A later run refreshed the geometry four times. A turn directly behind the observer exposed no geometry in either eye. Full-scene native VR and unrestricted fresh views remain open.

[Lab setup and controls](MaterialLab.md) · [TexRip and camera analysis](Pipeline.md) · [Camera history tests](Turns.md) · [Build instructions](Engineering.md)

## Four Steam runs on 17 December 2026

Third person, stationary character in Heart of the Mists. The game ran at 2560 × 1440 with Nexus and Good Render 1.14.1 on a Radeon RX 7900 XT. A temporary test DLL ran a local simulated OpenXR headset. Its stereo projection used two 448 × 400 targets on a separate hardware D3D11 device. The simulator supplied poses without installing a runtime or steering the character. All four reports ended with XR validation OK. A completed test means the harness finished, even if the material path was empty.

| Run and raw report | Observation | What changed |
|---|---|---|
| 1 · Calibration | 48 vertex replays. No accepted scale among 36 candidates. Both material images were black. | Requiring a majority missed a tight cluster in mixed depth data. |
| 2 · Small batch | 12 of 35 candidates agreed at 39.360 clip units per metre. The 12 draws used 17 texture views. | A tight group can supply a scale. Equal competing groups remain rejected. Only 1.25% and 1.08% of the eyes were lit. |
| 3 · Wider batch | 308 source snapshots, 97 depth-supported draws plus 209 with matching clip-depth transforms. 306 textured draws used 590 texture views. | Increased the draw budget and admitted partially occluded objects whose clip-depth relation agreed with the visible group. |
| 4 · Turns and refreshes | 222 initial material draws and four later batches of 31, 36, 36 and 36. Initial scale 39.364 units per metre. | Reused validated projections selectively, gathered fresh vertices, indices, constants and textures, and measured 180°, 270° and 360°. |

The runs used different client frames and different builds. Their draw counts vary with scene content and when the hooks observed shader creation. Run 4 counted 1,830 world callbacks with depth, 2,556 projection submissions and one flat fallback. Most submitted frames reused a source image or a material capture. These counts do not measure new native world frames per second.

## What the textures contributed

The original vertex shader and input layout run before an added geometry shader. It preserves the shader outputs, converts clip coordinates into the tracked eye and uses a common reversed depth buffer. The original pixel shader receives its supported 2D textures, sampler states and constants. The test first rendered the same geometry with pixel textures unbound. It then rendered the textured pair before submission. A separate comparison projected the final pre-HUD image onto a depth-validated subset of the geometry.

| Run 3, first centered material pair | Left | Right |
|---|---:|---:|
| Lit pixels out of 179,200 | 38,116 | 43,946 |
| Pixels changed with textures unbound | 38,114 | 43,945 |
| Distinct lit colors after 5-bit quantization | 2,487 | 2,516 |
| Lit pixels with projected world color on the smaller calibrated mesh | 15,621 | 15,217 |

Here lit means any sRGB channel above 8 of 255. Changed means any channel differed by more than 8. Compare the full-image rows at the end of each report. The earlier 48 × 32 sampled summary uses a different green threshold. Lit pixels indicate coverage of visible output. They cannot establish accuracy, final lighting or the percentage of the game's objects captured.

The 97 depth-supported draws in run 3 produced 406,936 accepted triangles. All 1,220,615 measured in-frustum vertex samples showed positive left-minus-right displacement with the test baseline. These samples include repeated vertices. An independent patterned-panel test at 64 mm eye separation measured 8 px at two metres and 4 px at four metres, with the closer panel occluding the other one. This test checks direction and scale independently of the live image differences.

## Head turns and fresh geometry

| Run 4, same frozen material batch | Lit left | Lit right |
|---|---:|---:|
| Forward | 37,203 | 43,014 |
| Turn 15° | 28,055 | 37,355 |
| Lean 15 cm right | 37,161 | 43,085 |
| Turn 90° | 12,788 | 14,698 |
| Turn 180° | 0 | 0 |
| Turn 270° | 16,409 | 6,684 |
| Turn 360° | 37,201 | 43,014 |

The camera watch counted 900 valid world views in 900 Nexus posts. It saw no second view. The game camera stayed at its original heading. The measured source field of view was 102.46° horizontal by 70.02° vertical. A headset rotation changes the eye transforms. It cannot submit missing objects behind the observer. A supported camera pose before visibility selection or an extra world view is still needed to show fresh unseen scenery. [The pipeline investigation](Pipeline.md) describes the public interfaces reviewed.

The four new batches were requested about 950 ms apart. Capture to measured eye pair took 63, 63, 46 and 63 ms using a coarse millisecond clock, including readback. Initial material preparation alone took 266 ms. The 25,437 ms entry for batch 1 includes the deliberate pose sequence before the refresh test. The normal player path does not run these readbacks. New captures can lose geometry because the cache discards shader programs with conflicting fits. Reuse assumes the same program has the same projection and rejects changed dimensions, lens and far plane.

Two independent offline tests explore known directions. Material Lab brought a second rear-facing textured panel into the initial observer's frame. At 180° it lit 27.1% of the sampled eye region, matching the panel in front. With the forward panel alone the rear was empty. Separately, [the scenery-history test](Turns.md) recovered 99.7% of a wide rear view in a static courtyard after a sweep and two tilted views. Neither result establishes live 360° coverage in Tyria.

## Boundaries and next work

- The renderer uses Nexus to observe DrawIndexed, input layouts, vertex shaders and [pixel shader creation](https://learn.microsoft.com/en-us/windows/desktop/api/d3d11/nf-d3d11-id3d11device-createpixelshader). It performs bounded [staging copies](https://learn.microsoft.com/en-us/windows/desktop/api/d3d11/nf-d3d11-id3d11devicecontext-copysubresourceregion) and leaves the game's draw arguments intact. The initial fit uses an independent software D3D11 device. The XR worker uses a separate graphics device.
- Capture is limited to eligible single-stream opaque indexed triangle lists, a simple vertex program using b0, and supported pixel shader resources. The upper limits are 768 draws, 3.6 million indices, 192 MiB of geometry staging and 160 MiB of texture staging per batch. Only one mip per texture is kept. In run 3, 506 of 590 views used a reduced mip. These limits exclude some input and additional temporary allocations are needed.
- The output represents the first material target. Deferred lighting, other targets, full-resolution mip chains, view-dependent constants, transparency, water, fog, shadows, postprocessing and the game HUD have yet to be reproduced as a complete eye pipeline. A useful next measurement is to classify the missing draw families by pass and compare the center material target with its corresponding source target before attempting a continuous GPU path.
- New captures after the initial one are diagnostic samples. A playable renderer would need to avoid the CPU staging and re-upload cycle for each game frame. Keep the earlier [shared-context driver failure](Live.md) in mind when designing the GPU transfer.
- The normal DLL uses live depth reconstruction. The separate Lab DLL uses the OpenXR loader with an opt-in frozen material view. Its menu and multiple-angle mode were added after the live simulator runs. Offline tests covered its rendering worker and lifecycle. Live multi-angle capture and physical Quest 3S or Steam Frame use remain unverified.

## Cleanup

The client exited normally after the fourth test. The temporary Good Render and simulator DLLs and the simulator report folder were removed from the game. SHA-256 hashes matched the originals for ArcDPS, Fast Load, Mouse Highlight, AddonConfig.json, Settings.json, InputBinds.json and imgui.ini. Ordinary game and Nexus logs may show the launches. The four attached reports contain aggregate measurements only. No game shaders, texture files or geometry are packaged.
