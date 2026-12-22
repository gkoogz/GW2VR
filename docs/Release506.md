# True VR interaction in 0.9.50.6

### What the ring means

The [original solid wedge](../src/Wedge.hlsli) sits near the headset. A [gold beam](../src/GoldRay.hlsli) connects its point to the center of the ring. Both ends have separate left and right projections. The beam uses a screen-space width to remain visible at long range.

* **Controls** take priority at the original client pixel. The two eyes use the same curved panel placement as the interface. Enclosed gaps in a window, such as an empty inventory slot, stay on the panel.
* **World** aiming maps the mouse area into the current game camera and estimates a surface using GW2's depth. The wedge's back edge turns silver when depth is uncertain. The game can select a different surface behind glass, at the edge of an object or where several hitboxes overlap.
* **During a turn** the [mouse handler](../src/DragAxis.h) refreshes the free hover when the game pixel changes, even when the physical mouse stays still. The native press and release retain their original screen coordinates. A pending world tap can use fresher depth before delivery. A physical drag, changed panel or changed camera generation cancels the adjustment.
* **Right drag** previews the first horizontal motion while waiting for free look. It still requires confirmation before turning the character. During held pans, the display can use a bounded lead. [The controls guide](Desk.md) covers bindings and handoff.

GW2 makes the final hit test. The beam visualizes a point that the active game view can address. It does not query an independent collision mesh. A location visible only in retained scenery may be unreachable. The shipping DLL starts VR manually.

### Drawing and transfer

The [HUD and label pipeline](Interface.md) preserves the render state needed for GW2's next compass pass. The HUD and shadow kernels use a [scoped set of compute bindings](../src/ComputeBindings.h). The bridge skips unchanged interface copies and limits secondary copies to the regions that the eyes sample. Supported names have private glyph copies so that overlapping names can move apart. Combat numbers can retain their own pixels under a later window.

For compatible light-space depth textures, [ShadowDepth](../src/ShadowDepth.cpp) takes a private snapshot at the source draw. A single dispatch at the completed world boundary converts the sampled R24 channel into R32 float. This avoids a CPU read and upload of 16 MiB for a 2048 × 2048 map. It leaves the original comparison sampler in use. No extra dispatch runs between label draws. A busy shared surface uses ordinary staging for that capture, and a later frame can resume GPU transfer. If the receiver fails to import a required shadow during a refresh, both eyes retain the last complete scene.

### Checks and limits

The following observations come from separate tests. They measure different parts of the pipeline.

| Check | Result |
| --- | --- |
| GW2 at practice golems with simulated head turns | GW2 selected a heavy golem and the stereo ring landed on that model. The hover and mapped point agreed at the delivered press. A separate ground click also agreed. Ground-targeted skill impact still needs a placement test. |
| Stereo pointer at different world scales | On the software renderer, the pointer pixels matched at 0.5×, 1× and 2× when physical distances were held constant. Both asymmetric views covered the skill bar and surfaces at 1, 2, 12 and 28 metres. |
| Combat text during one recorded fight | 8,549 of 8,576 captured digit observations joined world-space hits. The count includes repeated frames. It cannot detect a digit the extractor never saw. |
| Fixed observer replay of 11 stationary names | Relative to the previous version, same-tick resets fell from 594 to zero. Steps over two pixels fell from 158 to 24 at a reference focal length of 1,028 pixels. Initial range estimates can still drift. |
| Recorded timing in the steering replay | The 95th percentile difference between requested and presented yaw fell from 3.61° to 3.16°. Physical mouse feel still needs a headset check. |
| Private depth transfer | The 2048 × 2048 pattern matched the direct loads bit for bit and filtered comparisons to within 0.00001 on the tested hardware and software devices. The final recorded run imported 551 of 551 shared shadow images. |
| Short simulator sample | Three consecutive five-second intervals produced about 75 stereo presentations and 32 new full scenes per second at 1,821 × 1,821 per eye. Head pose and actor updates can advance between scenes. |

The last live session was interrupted by a system restart. Treat those figures as a short sample. Sustained stability, streaming latency and comfort on a physical headset remain unverified. The shipping build excludes the local simulator and capture probes.

### Reproduce the focused checks

Build the [Release targets](../README.md#build-the-headset-add-on) with tests enabled. From the checkout, point CTest at the build directory. The first group exercises mouse handling, the software renderer and add-on startup.

```powershell
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure -R '^(MouseHandoff|HeadHold|Strafe|DisplayPan|DragRecovery|LeftDrag|CameraAim|DrawBatch|SharedLightSoftware|HudSoftware|LabHost|LabRetry|LitStereo)$'
```

The second group includes GPU tests. Use a stable system. These tests do not launch GW2.

```powershell
ctest --test-dir build -C Release --output-on-failure -R '^(Bridge|HudHardware|Material|SharedLight|PlayerCaptureHardware)$'
```
