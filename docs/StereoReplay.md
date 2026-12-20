# Replaying geometry for two tracked eyes

**A hidden strip of geometry reappeared in one eye when we replayed its draw.** The center camera could see none of the strip. The left eye saw 248 pixels and the right eye saw none. Omitting that draw up front lost all 248 pixels. This distinguishes a surface hidden by a depth test from a surface the original renderer never submitted.

[The test](../tests/StereoReplayTests.cpp) runs offline on two single-threaded D3D11 WARP devices. It uses only synthetic geometry and shaders. No GW2 process, headset, shader capture or graphics context swap is involved. Run `StereoReplayTests.exe` from the Release build.

## How the comparison works

1. The source device renders two animation frames into a 1000 × 600 object-ID target with a 32-bit floating-point depth attachment. Geometry is in metres, looking down +Z. The projection uses 40 synthetic source units per metre and near and far planes of 0.1 and 1,000 metres. One reused vertex buffer and joint matrix change between draws. The test copies their authored input values by value for each draw.
2. After both source frames finish, a separate device uploads those copies. [ShaderLink](../src/ShaderLink.cpp) reflects the synthetic vertex shader with position in output register 4, following four ordinary interpolants. Its generated triangle geometry shader applies the [eye transform](../src/Observer.cpp) before clipping and perspective division. A flat ID shader and a fresh depth test resolve visibility for each eye.
3. For each comparison the second device also renders the scene again from the authored geometry. This independent camera path uses DirectXMath, a direct world-to-eye transform and an off-center right-handed perspective projection. It bypasses the generated geometry shader and the source projection. Both paths use the same skinning code.
4. The test compares every pixel's object ID and compares depth on matching foreground samples. After each pair it checks the source images, viewport dimensions, vertex and index bindings, input layout, topology, shader stages, constant buffers and render targets. The source images stayed identical, the checked bindings stayed intact and both devices reported healthy status.

## Release measurements

Five poses cover neutral alignment, asymmetric lenses, a 24° right turn, a 15 cm sideways lean with yaw, pitch and roll, and a 45° right turn with translation. Eye separation is 64 mm along the head's rotated horizontal axis. Across two poses of the animated mesh, five head poses and two eyes, **all 20 renders had zero object-ID differences**. Maximum absolute depth error was 2.38 × 10⁻⁷ in normalized D3D depth. The regression allows eight edge pixels per render and a depth error below 5 × 10⁻⁶.

| Lens | Distance | Raw left minus right | After correcting optical centers |
| --- | ---: | ---: | ---: |
| Centered | 2 m | 16 px | 16 px |
| Centered | 8 m | 4 px | 4 px |
| Asymmetric | 2 m | −11 px | 16 px |
| Asymmetric | 8 m | −23 px | 4 px |

At a 500 px focal length, the expected disparity is 500 × 0.064 divided by depth in metres. The asymmetric pair places the horizontal optical centers at 490 and 517 px. Their 27 px difference explains the negative raw values.

The moving vane blends identity and a rotating upper joint. Its tip also changes width. Its left-eye centroid moved from 725.80 to 676.91 px. Deliberately reusing only the old joint matrix changed 10,116 pixels. Reusing only the old vertex stream changed 720. The test fails if these mistakes go undetected.

## What remains open

The fixture owns the complete draw list, mesh inputs, unit scale and depth convention. It demonstrates geometric agreement for opaque surfaces under those assumptions. It cannot establish how to obtain changing GW2 resources, transport them to another device within a frame budget, or reconstruct materials, shadows, transparency and post-processing. A real renderer may also omit the strip before it reaches the GPU. See [the visibility experiment](Replay.md) for the 90° turn case and [the live investigation](Live.md) for the separate graphics-driver failure.

