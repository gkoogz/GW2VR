# Material Lab 0.7 · GPU transfer and camera turns

Two stationary Steam runs in Heart of the Mists used the Nexus simulator DLL, Good Render 1.14.1 and the private D3D11 replay renderer on 17 December 2026. The source view was 2560 × 1440. Each simulated eye was 1120 × 1000. Neither the Quest 3S nor Steam Frame was connected. The interactive Lab has separate host and synthetic runtime tests.

## Measurements

The second run completed all 472 batches, including initial calibration. The simulator validated 5,257 projection submissions. Some reused the most recent scene with a new head pose. Fresh scene rate counts each newly delivered pair once, divided by a 4.7-second request window with 0.3 seconds to drain. The final two windows were consecutive. Medians are per capture, with the upper middle value used for even samples.

| Measurement | CPU staging | GPU transfers |
|---|---:|---:|
| New scene pairs | 114 | 134 |
| New scenes per second | 24.26 | 28.51 |
| Native draws | 361 | 345 |
| Geometry staging maps | 10 | 2 |
| Geometry payload copied on CPU | 18.00 MB | 2.62 MB |
| Producer staging | 1.91 ms | 1.83 ms |
| Producer read and unmap | 1.55 ms | 0.82 ms |
| Worker geometry and texture copies | 4.93 ms | 0.39 ms |
| Worker index unpack | 0.51 ms | 0.61 ms |
| Private resource preparation | 9.13 ms | 5.85 ms |
| Capture to eye commands | 45.58 ms | 41.50 ms |
| 95th percentile capture to eye commands | 64.08 ms | 51.95 ms |

The GPU interval had 4.4% fewer draws. As a second check, the alternating controls had 361 median draws each, 25 captures per path. Worker copies fell from 4.92 to 0.43 ms. Alternation hurts reuse in the staging path, so prefer the consecutive windows for overall timing. An earlier uncapped GPU window in this session delivered 123 pairs at 26.17 Hz with 386 median draws. No-timer diagnostics can exceed the interactive cap. Timings overlap. Command submission excludes GPU completion, runtime composition, display and motion-to-photon delay.

The first run used the same transfers before the scheduling change, at 18.30 Hz with 450 median draws. The final version publishes the transfer at world completion and tests its fence at further render callbacks without forcing a flush. When the last imports complete between PostRender and the game's next linear-depth marker, an eligible automatic capture gets another opportunity to begin. This happened 328 times in the second run. Both workload and scheduling changed between sessions.

Run `python tools/MeasureCapture.py docs/Live070-second.txt` from the source tree to check sequence coverage and reproduce timings. Build the simulator with `GW2VR_SIM_COMPARE=ON` and `GW2VR_SIM_EYE_PAIRS=ON` to repeat the second protocol. For the manual camera test, enable `GW2VR_SIM_PAN` in place of the comparison switch.

## What stays on the GPU

- The first WARP calibration still needs CPU vertices and depth. A refresh can pack vertices in a GPU buffer, use D3D11.2 CopyTiles through local tiles and share an ordinary keyed texture. The XR device reverses this into private vertex data. The receiver validates each rebased index and byte range.
- The 0.7 measurements above used a 32 MiB stream. The current limit is 48 MiB. The two linear buffers, two tile pools and one shared texture together reserve about 240 MiB, an increase of 80 MiB. The 64 MiB validation ceiling applies to each stream allocation. Each retained packet also holds a private vertex buffer sized to the packed data, up to 48 MiB. The existing history limits still account for these bytes. Additional ranges use ordinary staging within the geometry budget.
- BC1 through BC5 mip data can travel through keyed integer texture pages. The XR device reconstructs private textures without decoding or recompressing the blocks. Byte checks cover ten typed views, changing data, selected mip levels, old-view survival and resource reuse. A separate hardware test compared eight full eye renders with CPU input. Both color and depth matched exactly.
- The second run's last window transferred 14.17 MB of useful vertices in a 16.18 MB packed stream and 31.47 MB across 541 compressed views per refresh. An additional 14.75 MB lighting surface already used GPU sharing. The window logged no failed vertex, block or lighting imports. CPU work remains for index validation, instance and constant buffers, calibration and unsupported resources.
- The game context issues copy and synchronization commands. It receives no new rendering or compute dispatch. Before acknowledging a batch, the XR thread imports the shared data used by both eyes. Transfer switches are under **GPU transfers** before initial capture. Unsupported or busy exports can use staging. A failed vertex import preserves the previous pair and lets the next capture revert to staging. Failed material inputs can still cost draws.

## What the eyes see

The new multi-view shader checks observed depths in the source cameras and uses the eye's own depth buffer for occlusion. A saved view cannot supply geometry GW2 never submitted. The frozen mode can combine up to five observations, within the memory limits described in [Material Lab](MaterialLab.md). Recent lighting in automatic mode is optional. The original live camera stayed at zero rotation through two mouse drag attempts. Only one direction was observed. Real game-camera merging remains unverified. Synthetic tests exercised translated and rotated views, occlusion, asymmetric lenses and stale data.

The forward, 40°, 90°, 180°, 270° and 320° GIFs use the same final packet, number 472, with 345 native draws and 1,407 instances. The 15 cm lean is from the earlier control interval. Raw and lighting comparisons use the first calibrated scene. Each GIF alternates the complete left and right images every 400 ms. The comparisons scale two views side by side before encoding. No missing geometry was painted in.

The forward pair had 0.14% and 0.16% pure black pixels. At 270° the figures were 7.61% and 7.57%. These are image statistics, not a measure of correct geometry. The new distant haze affected about 23% of pixels at 270° by at least one byte. It left the fraction of black pixels unchanged. Sky extension uses measured color, and off-camera surfaces can still have incorrect lighting. Full surroundings during locomotion and physical-headset comfort remain open.

Both sessions shut down normally. The test DLLs and diagnostic directory were removed from the game. The four original Nexus preference files and three unrelated add-on DLLs matched their pre-test SHA-256 hashes. These packages do not include Good Render, the simulator or any game textures.
