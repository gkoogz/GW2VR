# GW2 VR 0.5.0 · Stereo geometry in Heart of the Mists

The experimental **GW2VRLab.dll** captures the game's opaque color pass and renders its supported geometry from two new eye poses. A stationary simulated observer could look all the way around, lean, and look up and down. The image still has holes where the game omitted scenery. The standard **GW2VR.dll** uses continuous reconstruction from the game camera.

[Installation and controls](MaterialLab.md) · [Build notes](Engineering.md) · [Previous version](Native.md)

## What changed during the live investigation

Seven separate Windows Steam launches used Nexus, Good Render 1.14.1 and a test-only OpenXR simulator on a Radeon RX 7900 XT. The game ran at 2560 × 1440 in third person. The test did not move the character or steer the camera. Each report contains numeric observations from that version of the experiment. Each launch sampled a slightly different scene.

| Run | Finding |
|---|---|
| 1 · Draw census | The older path ignored instanced draws. They accounted for 6.46 million of 8.25 million eligible input elements on the sampled frame. Per-vertex calibration and shared color/depth improved the smaller replay. |
| 2 · Instancing | Added a step-rate-one stream in slot 1. The first capture replayed 422 draws with 1,391 instances. The rear went from black in 0.4 to 95.6% lit. This was an intermediate surface buffer. |
| 3 · Geometry check | Restored original face culling and added cross-eye depth checks. About 99.3% of shared rear samples agreed. The optimized path delivered 50 fresh batches in the refresh window. |
| 4 · Visual check | A temporary mirror showed an arch, wall, tree, lights and characters. Raw bright colors represented surface data. Scene color transfer hid this within much of the original field of view. |
| 5 · Matched frame census | Exactly 95 instanced calls with 3,230,499 expanded indices each pass. The first target used mostly normal data. The second used a different color target, changed textures and the same depth resource. The callback used as the old cutoff fell between the two groups. |
| 6 · Color pass | Selected depth-writing scene draws after the full-size R32F depth conversion. Replayed 196 original material draws. Stone, foliage and strings of lights appeared outside the original camera view. Some characters lost their materials. |
| 7 · Final recording | Added simplified texture sampling for unsupported pixel programs, corrected double color conversion and recovered foreground surfaces and sky. The sky reached 1.000078. None of 306,924 distant depth samples equaled exactly 1.0. |

Runs 1–4 used 448 × 400 asymmetric views. Runs 5–7 used 1120 × 1000 symmetric views to compare eye images directly. The simulated eye centers are 64 mm apart. In the final run the camera monitor observed 897 views in 897 posts, with 0° of measured camera turn. The source lens measured 102.46° horizontally and 70.02° vertically. Testing is limited to this stationary scene.

## The final stereo pair

Each 1120 × 1000 image contains 1,120,000 pixels. A pixel counts as lit when any sRGB channel exceeds 8/255. Shared depth measures agreement among valid source points projected inside the opposite eye. Each point must match a depth in a 2 × 2 neighborhood within 2 cm or 2%, whichever is greater.

| Raw material pose | Left lit | Right lit | Depth agreement L→R | Depth agreement R→L |
|---|---:|---:|---:|---:|
| Forward | 91.60% | 91.54% | 99.69% | 99.68% |
| Lean 15 cm | 91.46% | 91.40% | 99.67% | 99.68% |
| Turn 90° | 98.15% | 98.30% | 96.33% | 94.78% |
| Turn 180° | 91.19% | 91.13% | 99.19% | 99.19% |
| Turn 270° | 68.84% | 69.22% | 99.76% | 99.92% |
| Turn 360° | 91.60% | 91.54% | 99.69% | 99.68% |
| Pitch up 35° | 57.66% | 57.58% | 99.52% | 99.49% |
| Pitch down 35° | 98.69% | 98.69% | 99.24% | 99.25% |

The initial 397 material draws included 86 instanced calls with 1,390 instances. Of 620 texture views, 508 used a reduced mip. The camera scale fit was 39.365 clip units per metre. The fallback generated 57 simple shaders for 186 staged draws before final eligibility checks. It samples the first supported texture using the original coordinates where recoverable, assumes the first texture is diffuse, and approximates explicit cutouts. The fallback cannot reconstruct custom dye, gloss, lighting or effect math.

With all pixel textures unbound, 954,327 left pixels and 953,631 right pixels differed by more than 8 in at least one channel. After a full turn only 14 left pixels and 33 right pixels exceeded that threshold against the original center pair. A 15 cm sideways lean while looking behind the camera changed 614,748 and 617,039 pixels against the unshifted rear pose. These tests use frozen geometry. They establish repeatability, texture dependence and geometric self-consistency. A misidentified surface could still agree with itself in both eyes.

The forward hybrid view reached 97.35% left and 97.31% right. Scene lighting borrows final pre-HUD color from a paired frame only when depth agrees. Depth fill also accepts a closer reconstructed surface or fills empty pixels, including validated sky inside the source lens. It cannot supply unseen sky behind the camera. The two full-image rows in each report use different criteria from the simulator's small green-channel sample grid near the top. The raw material metrics precede optional presentation lighting on the recording poses.

## Timing and limits

The simulator submitted 2,578 projections, one flat fallback and four empty frames. The initial batch needed 747 ms of private rendering preparation alone. The later 4.7-second window delivered 50 fresh stereo batches, around 10.6 updates per second. All 50 had a matched color/depth pair. Typical costs were 2.4 ms to stage, 9.9 ms to read back and 24.5 ms to prepare. The median time from the first staging work to queuing both eye draws was about 62 ms. The simulator prepares in its rendering loop. The Lab uses a separate builder and swaps complete pairs. None of these values measures headset display latency or comfort.

The private renderer uses bounded buffers and exact byte comparisons to reuse resources. It still moves tens of megabytes per update. Current limits include 1,200 calls, 10.5 million expanded indices, 192 MiB of geometry staging, 160 MiB of texture staging and one selected mip per texture per batch. Additional working memory is needed for GPU resources and caches. No original draw arguments or GW2 camera values are overwritten.

A headset can rotate independently through a full circle within the submitted geometry. New visibility decisions still come from one game camera. Some objects, roofs, sky, characters and effects are absent, especially high above and toward 270°. Screen-space lighting can be wrong on unseen surfaces. A full-speed version needs a GPU path for dynamic input, broader visibility and per-eye lighting. Camera motion, live multi-angle merging, map changes and headset performance remain unverified. The controls and lifecycle have separate offline tests. Neither physical headset was connected.

## Recordings and cleanup

The GIFs alternate the two eyes of one frozen capture at 400 ms per eye, with matching crops and no artificial displacement. Forward shows the hybrid view. Native shows the same pose without lighting transfer or gap fill. The 90° view uses the hybrid path. At 180° there is no overlap with the forward camera and the image comes from the replayed geometry alone. The empty areas are visible. Recording was enabled only in the test DLL. No game assets are included in the software packages.

All seven tests used temporary files. GW2 exited normally after the final run. The temporary simulator and Good Render DLLs and report folder were removed. SHA-256 matched the saved originals for ArcDPS, Fast Load, Mouse Highlight, AddonConfig.json, Settings.json, InputBinds.json and imgui.ini. The usual Steam, game and Nexus logs may reflect the launches.
