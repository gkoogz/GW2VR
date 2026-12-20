# GW2 VR · 0.2.1 live renderer investigation

**Historical report.** The newer [0.3.0 investigation](Progress.md) replaced the shared-context experiment with isolated geometry replay.

**The Steam client successfully fed two simulated eye views. Native stereo world rendering and unrestricted look remain open.** On the last run the simulator received 479 camera and depth pairs, copied 473 game frames, and submitted 687 projection frames in eight seconds. It used the latest available game image more than once. Neither run measured headset frame rate, input latency or comfort.

Final measurements · [Geometry experiment](Replay.md) · [TexRip and renderer sources](Pipeline.md) · [Build instructions](Engineering.md)

## Test conditions

17 December 2026. Steam launcher build 211823, Nexus 2026.12.8.1165, [Good Render v1.14.1](https://github.com/HasKha/gw2-good-render/releases/tag/v1.14.1) and a Radeon RX 7900 XT. The selected character remained stationary in Heart of the Mists. There was no match, steering, combat or character input during measurement. The test operated from the current third-person game view.

The separate GW2VRSim build links a simulated OpenXR peer to the same Session, Bridge and projection renderer used by GW2VR. It publishes synthetic poses at a nominal 90 Hz, with 64 mm eye separation, asymmetric fields of view and 448 × 400 pixels per eye. Both simulated eyes use the physical GPU. No active OpenXR runtime or headset is involved. The world images stay in GPU resources except for transient test readback. The report contains aggregate numbers. The HUD and cursor were off in the simulated view.

## What a turn actually revealed

| Head pose | Estimated source overlap | Samples differing between eyes | Projection frames |
| --- | ---: | ---: | ---: |
| Center | 71.88% | 29.10% | 79 |
| 15° yaw | 60.45% | 25.98% | 88 |
| 30° yaw | 49.66% | 21.68% | 87 |
| 60° yaw | 31.10% | 17.25% | 88 |
| 90° yaw | 8.69% | 1.24% | 85 |
| Lean 15 cm right | 71.88% | 32.29% | 87 |
| Lean 15 cm left and pitch up 10° | 71.19% | 35.55% | 86 |
| Center again | 71.88% | 30.34% | 87 |

Overlap estimates the fraction of the simulated eye image whose directions intersect the original camera frustum. It uses 32 × 32 rays per eye before translation and ignores occlusion and edge fade. At 90° most of the view has no source. More pixels or more frequent reprojection cannot restore that missing scenery.

The second percentage compares the first image pair at each pose on a 48 × 32 grid of shared directions. A change means at least one channel differs by more than 8/255. Different pixels establish only that the two images differ. They cannot prove accurate depth or two independent world renders. The brightness metric in the raw report depends on scene lighting and is unrelated to angular coverage.

## What TexRip helped establish

TexRip intercepts pixel resource binding. The research DLL uses the same Nexus hook service to observe D3D11 DrawIndexed and vertex shader creation. The final observer reads descriptors for one short interval before the first After opaque callback. It always forwards the original call. It records no shader bytecode, constants, mesh data, player coordinates or images in the results.

- **757 DrawIndexed calls** reached the observer. 754 were full-viewport triangle lists. 714 had both color and depth targets bound and a vertex shader without a separate geometry, hull or domain stage. Those 714 referenced 3,216,588 indices. The render device reported single-threaded creation.
- **714 of 714 bound vertex constant buffer b0.** None also bound b1 through b3. There were 23 bindings of 208 bytes and 38 of 16,464 bytes. Both sizes appear in [independent GW2 character research](https://github.com/wilssola/GW2Enhanced/blob/348ac087c7409ff3fe3ba3e65a5a5aab3b137028/graphics/docs/shell-fur.md#L1315-L1326). The most common sizes here were 16,656 and 16,448 bytes. Sizes alone identify neither a draw's subject nor a camera transform.
- **A fixed shader output register is a poor assumption.** Of 211 observed vertex shader creations, 15 passed the position-first check. The other 196 exposed position in registers 1 through 8 or 10, including 45 in register 4. None of the 714 draws matched a known position-first shader. Shaders created before the observer started remain unknown. A per-signature adapter needs the actual output register, mask and semantics for each program.
- **By the first Good Render callback most geometry was already submitted.** A separate frame's [pipeline statistics](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_query_data_pipeline_statistics) counted 3,212,957 input primitives from Nexus PostRender to After opaque, then 64,609 between After decals and Surface end. These intervals can include shadows, support passes and other add-ons. Primitive counts are distinct from call counts. The observer covers only DrawIndexed on the sampled immediate context, excluding instanced and non-indexed methods.

## Camera transforms

Good Render reported 70.02° vertical and 102.46° horizontal at 16:9. Its left-handed axes, view, projection, combined matrix and five test rays at four metres agreed. Nexus MumbleLink independently agreed on the vertical FOV. Its up hint was missing on the last run, so the synthetic heading check used world up. No game projection constants were decoded. Internal matrix agreement cannot establish exact frame alignment against the actual geometry.

All six Good Render callbacks exposed 2560 × 1440 BGRA8 color and R32F linear depth. The reported depth scale was 1170.4 m. The final swapchain was 2560 × 1440 RGBA8, single sample. The virtual observer rotates around the existing camera. At an assumed four-metre camera boom a 90° character orbit would translate the observer by 5.66 m. This is why driving ordinary mouse orbit from head yaw would feel different from looking over one's shoulder.

## What failed and what shipped

1. The initial in-world simulation completed 688 projection frames from 480 world callbacks. The separate replay experiment rejected the device before submitting geometry. [D3D11 deferred contexts](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11device-createdeferredcontext) are unavailable on a single-threaded device.
2. A test using a separate [D3D11.1 context state](https://learn.microsoft.com/en-us/windows/win32/api/d3d11_1/nf-d3d11_1-id3d11devicecontext1-swapdevicecontextstate) encountered an unrecoverable graphics driver error and GW2 exited. There was no completed report for that run. The failing operation and driver cause are unknown. A state swap still uses the same device. WARP and an isolated Radeon triangle both passed the synthetic test, including the expected 16 px centroid separation and original output check. Those results do not establish safe replay inside GW2.
3. The final live diagnostic excludes the replay implementation. It completed 687 projections, zero screen quads, zero empty submissions and a normal client exit. Only one busy game copy was skipped during active capture. Startup and shutdown also account for a difference between world callbacks and copies.

The ordinary GW2VR.dll has neither the simulator nor the draw observer. It adds the camera consistency check to Survey one frame. The simulator and synthetic geometry tests are available in the source tree. No game replay code is linked into either DLL. The temporary simulator and Good Render files were moved out of the game. The original add-on DLLs, AddonConfig.json, InputBinds.json, Settings.json and imgui.ini matched their saved hashes. Normal game and Nexus logs may reflect the launches.

## Next technical decision

**The output register problem has an offline proof of concept.** [LinkageTests.cpp](../tests/LinkageTests.cpp) generates eleven synthetic vertex layouts with position in registers 0 through 10. It reflects each signature, generates the matching geometry shader input, checks the link and draws a triangle with varying clip W. In all eleven cases WARP measured centroids of 56 and 72 px around a 64 px center with unchanged coverage. This test uses a deliberate constant screen offset to isolate linkage. The separate [perspective test](Replay.md) verifies disparity with depth. The test leaves actual GW2 shader semantics and resources that change between draws unverified.

For near-field stereo, start from known synthetic geometry and validate different shader output layouts, foreground occlusion, skinning, changing buffers and per-eye depth on an isolated device. Require correct disparity at two measured distances and an unchanged original render. An eventual game experiment needs a verified shader interface, resource lifetimes, unit conversion and a reliable account of device errors before considering another live replay.

For turning, pursue a way to provide the head orientation **before the engine selects visible objects**, or to request a new scene view. No such setter or second-view request was found in the reviewed Nexus or Good Render APIs. The decisive test is a stationary turn revealing a landmark initially outside the view with correct occlusion, without moving the observer or steering the character. The [offline test](Replay.md) passes this only with fresh visibility selection. The live client has yet to pass it. First person inherits this constraint and adds body clipping and camera collision.
