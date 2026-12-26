# What the renderer can keep during a head turn

[0.9.51.7](Release517.md#try-a-different-scenery-limit) adds an adjustable rolling scenery limit. [0.9.50.23](Release5023.md) describes reuse of still surfaces between wide views.

In [0.9.50.13](Release5013.md), the renderer can exclude a retained mesh from one eye while keeping it in the other. Skipping a submission leaves the mesh in the catalog for the next head movement. The eligibility and expiry rules below remain in effect.

The headset can see past the edges of GW2’s desktop view. A previous capture sometimes contains the missing geometry. Starting with 0.9.49.5, **True VR Mode** can select individual stationary objects during a small turn, before a whole saved angle would normally be useful. Live players, creatures and mounts continue to use the current world capture. They can still pop out if GW2 culls them.

This is local visual history. The renderer has no authoritative entity IDs or notification when an object disappears. It cannot draw something the game has never submitted. It never asks the game to reveal entities, changes a target, or changes the game’s visibility rules. It stores no persistent object library.

## Repeated scenery in 0.9.49.13

GW2 often issues one draw for several placements of one mesh. A camera turn can remove one placement while keeping the rest. [InstanceHistory](../tests/InstanceHistory.h) compares the placement rows across successive world captures. It ignores their order. It will extend a **current** draw only when it can establish all of the following.

- The shader has an independent placement stream with three rigid rows and an optional fourth attribute. Each row advances per instance. A shader reading `SV_InstanceID`, a screen input, a refractive pass, a blend, a skinned draw or a transient mesh is ineligible. An opaque cutout may qualify.
- The recovered projection maps into a common world space. A missing member was seen inside the source view, byte-identical at a stable location on at least three captures spanning 150 ms and a change of camera direction. A stable sibling is still present. A change of membership that introduces an unknown pose invalidates missing rows. Ambiguous groups are skipped.
- The pivot is now outside the source frustum. It is over 5 m from the avatar and over 3.25 m from known actor pivots. A new placement within 35 cm can veto a prior detail level. A sequence gap, invalid camera or long capture break resets the history.

The eye pass appends a private buffer tail and keeps the mesh, material, light, depth test and order of the current draw. The original count still controls source depth, camera clearance and saved views. A returning matrix group with different membership retires its older whole group, even when a single member returns. There is no additional draw call for the tail. The budget is 384 placements, 480,000 additional indices per scene and 1.6 seconds since the last true observation. A frame held past expiry cannot extend the budget.

These checks use draw evidence. They cannot determine gameplay identity or guarantee that an offscreen object still exists. They can leave gaps if the entire draw disappears, the camera turns too far, the missing member was never observed, or a nearby actor blocks reuse. The old whole-view history still has its own limits.

## Which individual props are eligible

1. The capture worker looks for a perspective matrix consistent with the measured lens and depth equation of each accepted draw. It uses the existing private constant buffer. An unplaced batch, a shape hash or a buffer address cannot establish a stationary object.
2. A candidate must be a single opaque, rigid model with at least 12 indexed triangles and a shader with fixed coverage. Skeletal input, dynamic or CPU-writable geometry, cutouts, glass, effects and screen-dependent materials are excluded from this new path. The player and every located skeleton exclude nearby props within 3.25 m. The body check continues through the packet after the camera fit reaches its limit. A rigid accessory with an unrecognized owner or a distant pivot can still be misclassified.
3. The catalog checks world position, orientation and scale across at least three observations spanning 150 ms or more. The camera must change by more than 18 cm or about 0.69 degrees. The pivot must have been observed inside the desktop view. Displacement is checked against the original placement, so slow motion cannot accumulate through a chain of small steps.
4. An object can reappear at the edge only while the new capture permits it. A current observation wins, including a replacement mesh near that pivot. A missing object inside the source view, a moved copy, an incompatible draw or the arrival of a nearby character can revoke permission. The renderer does not force an earlier level of detail over a new one.
5. Outside the source view the renderer can keep a confirmed object for at most 1.6 seconds and 5 m of travel from the last observation. The retained draw has its own age check at the start of each stereo pair. The object may briefly remain if it is removed out of sight. A gap over 400 ms, a sequence break, a map restart or an avatar jump greater than 6 m clears recognition.

[Catalog](../tests/SceneryCatalog.h) tracks up to 2,048 placements in memory. The extra path admits at most 128 retained draws and 500,000 indices. It shares the three wide views, 3,840 draw records and the current rolling budget in [NativeStereo](../tests/NativeStereo.h). There are also four narrow slots. The default ceiling is 768 MiB when memory allows. Each adoption includes the current view and surviving resources. Exact shared owners can count once. Hidden draws can still hold resources. A permit alone cannot restore an evicted resource.

Terrain batches with only a common world transform and verified instance groups still use the earlier [view history](../tests/ViewHistory.h). Those views can last up to 12 seconds and 25 m of travel. The per-object lifetime applies only to the new catalog. Earlier manual angles also suppress recognized skeletal draws, writable meshes and objects requiring a current permit. Original captures are also used for rendering the current pair at headset cadence between game refreshes. That can show an older character pose briefly even though it is excluded from the catalog.

## What prevents a jump

[Scene registration](../tests/RigidScene.h) checks captured matrices against the camera. For a direct world projection at least four distinct draws must agree. For a model-relative correction it takes at least eight, using three separate origins. Both paths require two vertex programs, a three-quarter majority among plausible candidates and a rotation consistent with the existing orbit pivot. Relative correction alone is limited to three consecutive captures. A correction changes the private scene and its lighting metadata for both eyes. It never adjusts the input pose, the game camera or the player’s heading.

The projection test checks the calibrated depth relation, then measures optical scale from the lengths of the perpendicular X, Y and W columns of a uniformly scaled perspective matrix. The measured slopes must be within 0.2% of the source lens. This matters far from the world origin. A small rounding error previously changed which headings passed the test and introduced about 18 cm of apparent translation in one city view.

When a direct pose already agrees with the reported axes, the two positions can establish the exact metric scale. A later swing can then use this measurement while the native arm changes length. Only a direct match with an independent scale and at least twelve distinct agreeing inputs can use the wider turn allowance. A short change along the orbit arm is allowed. An unexplained lateral jump, roll disagreement, unrelated rotation or unsupported vote preserves the original report. Camera updates for the two eyes share one decision.

During a walk, the game camera report can lead or trail the submitted draws by one frame. [WalkTravel](../tests/WalkAnchor.h) measures a single step from the last complete world callback. A calibrated projection with at least twelve agreeing inputs can use that step to explain a change in pivot, including a strafe with no turn. A gap over 85 ms, a discontinuity, a new world or a vertical movement alone gives no such evidence. The step is only a check on the camera measured from the draws. The renderer never adds it to the seat or extrapolates the character.

Before drawing older meshes, the solid surface renderer can reuse the depth from its current reference render. The two private depth targets exchange roles. This costs one additional 32-bit depth surface per active renderer, roughly 14.9 MiB at 1,973 pixels square, without a CPU readback or an extra scene render. The [material geometry shader](../src/ShaderLink.cpp) checks triangles wholly inside the current source view. It drops an old triangle if the center and three interior positions agree with current depth, within 0.25 percent of distance bounded to 6–75 mm. Partial coverage, a closer occluder and triangles crossing the edge retain their normal depth test. This is a sampled check. Very narrow details and intersections can still be ambiguous.

The same shader reconstructs the homogeneous coordinate before applying the camera translation. A finite point inside the rounding interval of its measured depth equation uses exactly one. Directions and custom depths retain their measured values. Base surfaces and effects share this calculation so equal-depth blending remains consistent.

## What the measurements mean

The [image check](../tools/MeasureRegistration.py) projects textured points from a recorded left eye with valid depth into a second stereo pair. A two-parameter fit uses alternating tiles from the second left eye. Remaining left tiles and the corresponding right tiles are held out. Matches are chosen before fitting. The image check runs offline. The add-on uses matrix evidence at runtime.

In an earlier Lion’s Arch turn, two independent source frames singled out the same jump. These are held-out median errors in destination pixels, with depth edges excluded. They measure the part of the recorded motion a rotation about the game pivot could explain.

| Reference → sample | Left as recorded | Left with fitted orbit | Right as recorded | Right with fitted orbit |
| --- | ---: | ---: | ---: | ---: |
| 5 → 7 | 10.31 | 0.58 | 10.10 | 0.57 |
| 11 → 7 | 10.42 | 0.68 | 10.54 | 0.67 |
| 5 → 6 | 0.08 | 0.08 | 0.07 | 0.07 |
| 5 → 8 | 0.23 | 0.28 | 0.25 | 0.34 |

Across nine earlier recordings, 174 of 198 comparisons had enough matches. The two source frames per recording reuse target frames, so several comparisons can reflect a single incident. Another take had roughly nine pixels of displacement in both eyes. A third contained neighboring surfaces with different motion. Some mismatches remained after fitting a single rotation. None of these numbers establish the new build’s performance or comfort in a headset.

Run the check on a local simulator recording with eye images, native depth, and matching pose files. Only frames with saved native depth can serve as the reference. Use a stationary avatar and a fixed zoom.

```powershell
python -B tools/MeasureRegistration.py path/to/eyes/series/01 5 6 7 8 --smooth
```

[RegistrationTests](../tests/RegistrationTests.cpp) checks object identity, camera evidence and expiry. [StreamReplayTests](../tests/StreamReplayTests.cpp) compares both eye images and the depth buffers against an uncropped control. The fixture moves a live actor and culls a post during a small turn, then turns back after the post has been removed. A stationary bystander and its separately drawn accessory vanish on the same frame as the post. Only the post may be recovered at that edge. It also tests a 6 mm overlap with a separate off-screen object. These are controlled Direct3D scenes.

For an optional measurement on the local GPU, run the following from the project root after a Windows release build. The test renders a 256 × 256 grid through both eyes at 1,973 × 1,973 pixels per eye. It uses a standalone D3D11 device and waits for hardware counters. Only the test does this.

```powershell
.\build\Release\StreamReplayTests.exe --scenery-cost
```

| Controlled input for one stereo pair | Triangles in | Triangles out | Pixel shader invocations |
| --- | ---: | ---: | ---: |
| Current surface alone | 262,144 | 262,144 | 4,374,882 |
| Overlap with filtering off | 524,288 | 524,288 | 8,764,566 |
| Overlap with filtering on | 524,288 | 266,224 | 4,436,884 |
| Distinct depth with filtering on | 524,288 | 524,288 | 4,374,882 |

On the development GPU the check removed 258,064 of the 262,144 extra triangles in the overlap case. All the different-depth triangles reached rasterization and the ordinary depth test hid the far surface. Timings depend on hardware and clock speed. This isolates a single operation, so it cannot predict gameplay frame rate.

## Moving parts in wide saved views

0.9.49.6 also checks individual rigid draws in the wider saved views. [SceneryMotion](../tests/SceneryMotion.h) looks for paired affine transforms. At least one consistent placement must hold through three observations spanning 100 ms or more, with a change in camera position or direction. A rotating sail fails even when its pivot never moves. A changed or ambiguous copy retires unmatched placements of the same shape. Nearby attachments, skinning and mutable inputs are excluded from this path. A gap in observations prevents a returning object from reviving an earlier placement.

These short-lived permissions expire after 12 seconds or 25 m from the observation. Only one saved copy can claim an absent placement. A motion history cannot tell that something disappeared entirely outside the source view. [Current mesh reuse and animation](Animation.md) operate separately from these permissions.

## Reading a live session

In the standalone log or the Nexus log, **Rolling scenery** shows the active limit range, peak charge and how many scene changes used more than 512 MiB with history. Each rejected candidate increments just one counter in priority order. The renderer checks slots first, then draw records, then memory. Raising the limit can only address the third cause. The peak includes the live view, which always takes priority.

**Scene evidence** counts recognized matrices, agreement, corrections, observations, retired records and admitted old draws for each reporting interval. These counts measure submitted work. A retained draw can still be clipped or occluded. If matrices, confirmed placements or early retentions stay at zero during turns, the corresponding path has not demonstrated coverage on that map.

**Stereo window** reports submission cadence, age of the world capture and camera distance changes. **Stereo work** reports the worker, sampled GPU timing and time spent bringing in fresh scenes. A long gap between submissions is not a compositor drop count. Check both logs against actual head turns. Exact headset behavior and performance still require a live run.
