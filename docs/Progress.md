# GW2 VR 0.3.0 · What worked in Tyria

Historical results. See [0.4.0 material replay](Native.md) for the newer live tests.

**A separate renderer produced left and right silhouettes from real GW2 draws.** The headset path still uses the game's rendered color and depth. The experiment proves that selected geometry can be transformed independently for two eyes. It has yet to render a complete, shaded, continuously updating scene.

Raw measurements · [Original TexRip investigation](Pipeline.md) · [Earlier driver failure](Live.md) · [Build and verification](Engineering.md)

## Steam test on 17 December 2026

The character remained stationary in third person in Heart of the Mists. GW2 ran at 2560 × 1440 with Nexus, Good Render 1.14.1, a Radeon RX 7900 XT and a temporary GW2VRSim build. The simulator ran both experiments below in the same client. Each had its own output.

| Headset simulation on the GPU | Result |
| --- | --- |
| World callbacks with camera and linear depth | 1,618 of 1,618 |
| Game images copied | 1,607 |
| Simulated OpenXR projection frames, including the neutral hold | 2,319 at 448 × 400 per eye |
| Flat screen submissions / empty submissions | 0 / 0 |
| Current camera coverage at 0°, 15°, 30°, 60°, 90° yaw | 71.88%, 60.45%, 49.66%, 31.10%, 8.69% |
| Right lean, left lean with upward pitch, return to center | All produced distinct eye images |
| Peak number of recent camera views | 1 |

The headset reused game images between updates. These counts cannot establish physical headset frame rate, latency, stability or comfort. Coverage estimates count rays inside the source frustum. They exclude occlusion and historical scenery. The camera reported a 102.46° horizontal and 70.02° vertical field of view. Its basis, matrices and projection of five four-metre test rays agreed.

The test attempted a camera pan but recorded only one distinct direction. It established that the heading option activated. It did **not** establish that the heading stays fixed through a real orbit or that multiple recent views improve the live image. A separate GPU test used a synthetic striped scene, a 90° source camera change and a stationary simulated head. Remembering the forward view increased the fraction of bright samples from about 7% to 69%. That result is specific to the test scene.

## A 60° right turn in the desktop preview

These three GPU renders use the original courtyard at one fixed observer position. The recent-views demo supplies five previous directions. GW2 never supplies those automatically. The extra directions recover the fountain here. Near objects, stale motion and a moving observer remain harder cases.

| One forward view | Recent views | Fresh geometry |
| --- | --- | --- |
| Dark edge after turning | Fountain reconstructed using previously seen directions | Fresh render of the fountain |

## Replaying real geometry

TexRip's pattern of observing a Direct3D binding and forwarding the original call transfers to draw observation. The diagnostic samples a single interval through Nexus. It leaves the original shaders and rendering targets in place. It uses [staging copies](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-copysubresourceregion) for a bounded set of per-draw inputs, then releases them after testing. It saves no textures, shader bytecode, vertex streams or player identifiers to disk.

Of 580 indexed draws observed, 538 passed the viewport, triangle, color/depth and shader stage filters. None of those 538 was linked to a known vertex shader with position in output register zero. A shader expecting position in the first register would miss that sample. ShaderLink builds a matching geometry shader input signature for each accepted vertex program. A separate worker executes the original vertex program on the Windows software renderer and reads clip positions through [stream output](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11device-creategeometryshaderwithstreamoutput). It fits clip depth against W and estimates units per metre against Good Render's opaque depth. The estimate can be wrong when another object obscures the sample.

| Private software renderer | One batch |
| --- | ---: |
| Selected draws linked and replayed | 12 of 12 |
| Triangle count | 10,403 |
| Draws producing visible silhouettes in both eyes | 10 |
| Visible pairs with a depth-based scale estimate | 8 |
| Visible pairs using a synthetic scale or lens | 2 |
| Direct3D failures reported by the worker | 0 |
| In-frustum indexed vertex samples with positive disparity | 27,621 of 27,621 |
| Mean left minus right displacement at 512 × 288 | 2.770 px |
| Mean horizontal silhouette centroid displacement | 1.650 px |

Each draw was tested individually with a 64 mm baseline. The counts include repeated vertices and synthetic scale estimates. Silhouettes omit materials, alpha tests, lighting and inter-object occlusion. The diagnostic never sent these masks to the headset. CPU staging and WARP are suitable for this bounded test. Their cost at full game scale is unknown.

An [independent synthetic scene](StereoReplay.md) compared 20 eye views with fresh renders. All object IDs matched. The left eye recovered 248 pixels of a strip hidden behind a post. Removing its draw before replay lost all 248 pixels. This is why expanding the visibility set matters even with accurate transforms.

## Watch for a second view

The [Nexus input list](https://github.com/RaidcoreGG/Nexus/blob/39131f77fc53ff1fbcb789ae91902969a4f4af20/Nexus/Host/GW2/Inputs/GameBinds/GbEnum.h#L101-L111) and [GW2 controls](https://wiki.guildwars2.com/wiki/Controls#Screenshot) identify a stereoscopic screenshot action. The [December 2023 update](https://wiki.guildwars2.com/wiki/Game_updates/December_2023) removed the old continuous stereo graphics setting. Neither establishes a current API for a second live view.

The ordinary add-on now includes **Setup and diagnostics → Watch camera for 15 seconds**. With Good Render present, use one stationary run for a baseline. In a separate run, try a manual camera turn or Look Behind and compare the angle and origin shift. If a stereoscopic screenshot key is already assigned, a separate watch during a manual screenshot can check for extra world callbacks. The diagnostic sends no keys, captures no images and changes no bindings. The game itself saves screenshots when requested.

Two callbacks with a lateral offset in the same Nexus post interval merit investigation. Duplicates could come from other passes. A single callback leaves open the possibility that the engine rendered another view internally. The watch was tested with synthetic camera events only.

## What still blocks native VR

1. **Shaded stereo** needs synchronized per-eye visibility, material and depth tests, lighting, transparency, post-processing and HUD composition. The next comparison should use a small opaque batch on a separate GPU device, measure color and depth agreement at the original camera, then change the eye positions and measure time per frame.
2. **Unrestricted turns** need a camera direction before the engine selects geometry, or a second view request. The public interfaces reviewed so far expose observations. No supported call was found to request fresh off-camera geometry. A decisive test would reveal a moving landmark behind the observer on the first turn, without moving the observer or steering the character.
3. **Real hardware** needs PC OpenXR sessions on the Quest 3S and Steam Frame. Verify lens alignment, frame timing, leaning, recentering, map transitions and comfort separately. First person also needs tests for body clipping and camera collision.

## Test cleanup

The client shut down normally. The simulator and temporary Good Render installation were removed. The three existing add-on DLLs and four Nexus configuration files matched pre-test hashes. Ordinary game logs may record the launch. The release ZIP contains only the normal add-on DLL, standalone tools and documentation. The live test preceded the final stale-frame, memory, camera-watch, scenery sampling and desktop-preview updates. Those updates were verified outside GW2.
