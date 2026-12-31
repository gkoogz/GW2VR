# Choosing True VR performance settings

Open **Ctrl+Alt+V → Advanced → True VR performance**. The three presets in 0.9.51.30 take effect while you play. They leave your resolution, head tracking and GW2 graphics settings alone.

| What you notice | What to try | What you give up |
| --- | --- | --- |
| For everyday play or if new objects appear late | **Everyday (recommended)** | Full-speed scenery leaves less time for separate pose updates. Lighting reuse costs memory and automatically backs off when it is slower. |
| Characters move in steps while you stand still | **Favor character animation** | New scenery and some brief effects can appear a little later. |
| You suspect a problem with lighting reuse | **Original timing** | Full-speed scenery with fresh lighting each time can cost more graphics time. This was the earlier default. |
| Leaves or highlights shimmer, but character motion looks good | Open **Adjust scenery and lighting separately** and choose **Every frame** under lighting. | The graphics card calculates the light again on every frame. The character preference stays put. |

Imagine watching a player run past the same stone wall. GW2VR can get a new pose for that player without collecting the entire wall again. It can also reuse light on parts of the wall that are still visible. **Favor character animation** tries both. Running, fighting or turning quickly brings back the normal scenery update schedule. The lighting check runs independently. Expect the biggest difference when you stand still.

The two tasks are separate because a graphics card can take longer to check the old light than to light a surface again. Automatic lighting measures that cost and backs off. You can still spend less time collecting the wall even when lighting reuse is slower.

**Last check** tells you what happened in the last complete sample, usually about five seconds. You may see normal updates even with **Favor character animation** selected. If you are turning or fighting, or the game is already slow enough, there is no reason to wait. Lighting can still be reused in that same period. The report waits for a clean sample after you switch options. Reuse by itself does not prove that the frame rate improved.

In one short test in Arborstone, **Favor character animation** showed 54 different player poses per second instead of 36 while still. With wide head turns both choices showed about 34. The game was live with a simulated headset at 60% resolution. A pose is a visible update to the character. The headset can display several views of one pose.

## If you used 0.9.51.9

Your previous choices are kept. **Favor characters + Automatic** appears as **Favor character animation**. **Full speed + Every frame** appears as **Original timing**. All other pairs show **Custom timing** until you choose something else. Opening the menu or expanding a section leaves the pair alone.

The old dropdowns are now together under **Adjust scenery and lighting separately**. Leave that section closed for normal play.

| Setting | What it does |
| --- | --- |
| Scenery · Full speed | Collect each new view of the whole world as soon as the existing schedule allows. |
| Scenery · Balanced | Aim for a new full view about every 54 ms while settled. A shorter wait if objects appear late. |
| Scenery · Favor characters | Allow about 72 ms between full views while settled. Leave more time for poses. |
| Lighting · Every frame | Recalculate the lighting for each eye image. |
| Lighting · Automatic | Reuse light on matching surfaces and stop if the work gets slower. Requires extra graphics memory. |
| Lighting · Per scene (test only) | Try reuse even if it is slower. This is useful for measuring costs. |

## Other experiments

Leave these off unless you see a specific problem. They remain independent of the two timing choices.

| Option | When it can help | What to watch for |
| --- | --- | --- |
| [Smooth head motion](SmoothHeadMotion.md) | Head turns or mouse drags feel choppy. Each eye can use a fresh pose while the next stereo view renders. | Fine edges can shimmer or reveal gaps. Stop and start VR after changing this switch. |
| Prepare the next scene early | Scenery lags while moving. Allows the next view to start before the last one is finished. Called **Faster world updates** in 0.9.51.9. | Needs more graphics memory and can make no difference. |
| Keep scenery outside the view | You see gaps when you turn. Remember recently seen terrain and buildings. | A changed object can briefly look out of date. It cannot recover an area you have never seen. |

Starting with 0.9.51.25, enabling both **Smooth head motion** and **Prepare the next scene early** lets True VR take consecutive game frames when there is room. It backs off when the game or headset slows. A steadier view can still have slower animation.

**Prepare the next scene early** and **Favor character animation** can work together. One allows two updates to overlap when a new scene is needed. The other decides when a new scene is needed in the first place.

**Turn off all performance experiments** resets the two timing choices and the three switches above. It preserves **Picture → Smooth character motion**, which estimates intermediate poses and can cause occasional distortion. The **Scenery limit** under **Picture details** is a separate ceiling on memory used for geometry. You do not have to raise it to try these options.

## Measurements from the 0.9.51.9 experiments

For a comparison, leave the rest of the settings alone and close the menu before taking measurements.

## What changes between frames

GW2 still draws its desktop view. The add-on can spend less work collecting the complete scene and relighting the same static surfaces. The eyes still get current transforms, geometry and depth on every render. The existing pose and short-lived effect paths can sample intervening game frames. New meshes and effects outside those paths can wait for the next full capture.

1. [Scene scheduling](../src/SceneryCadence.h) needs 500 ms of stable, current observations. A brief pause as a head turn changes direction keeps full updates. Only an automatic refresh can be deferred. A slow producer gets no extra wait. The scheduler makes a decision at the ordinary frame boundary and checks again at the late capture opportunity. Both use the same last capture time.
2. Movement, a physical drag, a wheel change, an input event, combat, a fast or accumulated head turn, a camera shift, a map transition and unreliable tracking all interrupt the quiet interval. A short effect waiting for its next observation or a shadow refresh also takes priority. At most six game intervals can pass before the time gate opens. The numbers above are scheduling targets. GW2 and the GPU can still take longer to deliver a scene.
3. [Surface eligibility](../src/SceneryTime.h) excludes animated or carried draws, transient effects and skinned meshes from reuse. The opaque material target keeps a private mask regardless of the alpha in the original game shader. Each eye stores its own fully lit color, unlit material and allowed depth. Subsequent frames never become the reference for another reuse.
4. [Reprojection](../src/SceneryLight.hlsli) starts with the current eye's visible surface and looks it up in the earlier eye. A stationary sample must match depth and material. A moving sample has to pass checks on all four neighboring depths, the material and lighting edges. The current fine texture is retained. Newly uncovered or doubtful pixels get ordinary lighting in the same frame. Transparent effects, actor repair, refraction, the interface and the pointer still have their own passes.
5. The lighting reference expires whenever the source scene changes. Map, lens, projection, render path and resolution changes also invalidate it. A 12° turn or a 1 m step forces fresh lighting. Near surfaces age out first, at 42 and 84 ms. Nothing is kept after 125 ms. Translation increases the near exclusion distance. No depth buffer from an older picture becomes display depth.
6. [Automatic timing](../src/SceneryPacing.h) compares repeat pairs in blocks of nine valid GPU samples. The first pair carries unrelated setup costs and cannot vote. Two slow blocks cause a pause. A missing timer, too few repeated pairs or stale timing data also prevent continued reuse. The normal path is sampled again after 15 seconds. Retries back off from 1.5 to 12 seconds. GPU queries are read without waiting or flushing.

Lighting uses 24 extra bytes per eye pixel for both eyes together, about 76 MiB at 1821 square or 211 MiB at 3036 square. A 320 MiB ceiling, available graphics and system memory, texture compatibility and allocation checks can all disable it. The separate **Scenery limit** continues to govern geometry memory. It does not have to be increased for lighting.

## Live measurements

Real GW2, Arborstone, stationary character, Fixed Mode, simulated 90 Hz headset, 1821 × 1821 per eye at the 60% setting. No dynamic resolution. The same game session alternated settings and head movements. Each row uses medians of complete foreground windows of about five seconds, excluding switches and image comparison work. The first number is **Full speed + Every frame**, the second is **Favor characters + Automatic**.

| Simulated head motion | Windows | Game frames/s | Full scenes/s | Distinct player poses shown/s | Pose age in ms | GPU ms per stereo pair |
| --- | --- | --- | --- | --- | --- | --- |
| Still | 4 / 4 | 45.9 → 70.2 | 21.6 → 16.9 | 36.0 → 54.0 | 80.5 → 48 | 8.14 → 7.26 |
| Very small, ±0.15° | 6 / 5 | 48.5 → 56.2 | 18.4 → 15.2 | 36.1 → 42.6 | 71.5 → 60 | 7.94 → 8.01 |
| Gentle, ±3.2° | 5 / 4 | 44.3 → 52.2 | 19.6 → 16.1 | 35.9 → 40.7 | 68 → 56.5 | 7.91 → 8.22 |
| Wide, ±20° | 4 / 4 | 42.7 → 43.1 | 17.8 → 17.9 | 33.6 → 33.9 | 55 → 53.5 | 8.37 → 8.12 |

The simulator kept accepting about 90 pairs per second, including repeats. The biggest gain was in new poses actually reaching the eyes while standing still. Wide turns showed little difference. For gentle motion, changing only capture timing reached 37.3 poses/s and changing only lighting reached 37.0. GPU time increased slightly during gentle movement even as poses arrived sooner. This is a short, changing online scene. These figures do not predict headset frame rate or combat performance.

The run completed 5,886 captures with no capture failure. In the comparison windows no pose was reported backward, mixed between states or different between eyes. Some copied poses still expired without being shown. In the stationary combined sample, 32 expired while 1,069 reached the display. The gentle combined sample also had three incomplete pose candidates. Continue to track both. The final candidate adds a missing-timer fallback and explicit wheel and manual-drag wakeups after this run. The simulator and packaged build contain the same 57 compiled stereo shaders.

For reproduction, the log's session 6 used the following inclusive windows with the ordinary path first in each pair. Still used 2–5 and 7–10. Very small used 51–56 and 45–49. Gentle used 18–22 and 13–16. Wide used 24–27 and 30–33. Timing alone used 35–38, lighting alone 40–43. Window 1 lacked the game post rate. The ranges omit transition windows and the separate image audit.

## Image checks and tradeoffs

An additional live comparison sampled 89 individual eyes during the very small and gentle movements. It compared the opaque lighting output to an ordinary redraw of the same input, before the remaining effects and interface. The median frame's mean largest RGB channel difference was 0.96 on a 0–255 scale. The median fraction of pixels differing by more than 20 levels was 0.012%. Individual pixels could differ by as much as 118 levels. This measurement cannot establish the absence of shimmer in a headset.

Four recorded scenes at 1822 square, two rounds and eight samples per round, gave identical depth hashes. Unmoved repeats saved 57–69% of the measured **lighting pass**. Storing the first pair cost 0.16–0.37 ms. A slight turn in the forest made lighting 7.3% slower and a 20 cm step at the gate made it 8.5% slower. Automatic mode exists for this reason. Carrying lighting into a different source scene, compacting misses into a separate GPU queue and relaxing the neighborhood checks were rejected on cost or image differences.

The capture resources also have a new lifetime. The session owns the graphics queries, stored draws and shader references. Normal unload still joins the worker and releases resources. When the game exits without a final draw, global destructors no longer call into the driver to clean up those objects. This follows [Microsoft’s process termination guidance](https://learn.microsoft.com/en-us/windows/win32/dlls/dllmain). Two test exits had failed in driver teardown. The next test returned exit code zero. More exit cycles are needed. This does not diagnose any earlier machine power loss.

## Repeatable checks

The Release build at `de5a63d` passed 206 distinct CTest checks in three groups. The groups contained 6, 177 and 24 tests, with `SceneryTime` repeated after adding the independent projection checks. There were no failures or skips among those run. One registered test, `SkySteadySoftware`, was left out of the time-limited run. `SkySteadyHardware`, the sky edge, curvature, memory and occlusion checks, both image orders and the map transitions passed. The Python measurement suite passed 21 tests. The installer passed its embedded payload check and the installation, recovery and rollback tests against temporary folders.

The [timing tests](../tests/SceneryTimeTests.cpp) exercise all three update settings with 11 producer rates from 10 to 144 Hz, on both a 1 ms and a 15.625 ms clock. They include an input arriving between capture opportunities, zoom, an accumulated slow pan, loss of tracking and a stopped GPU timer. An independent projection test uses DirectXMath to transform 4,800 points between two camera poses with asymmetric eye fields, canted eyes, tilt and roll. The largest mathematical difference was 0.00101 pixel on a 3036-square grid. That is a coordinate check. It does not measure rendered color or performance at that resolution.

The [lighting tests](../tests/SceneryLightTests.cpp) use hardware and software D3D11 to check both eyes, moving silhouettes, thin edges, occlusion, sky, material changes, recovery and mismatched targets. The [comparison tool](../tools/measure/headset/pace.py) rejects missing counters instead of substituting zero. Run the [measurement checks](../tools/measure/README.md) before relying on a new log format.

## Next checks

- On a physical headset, repeat the stationary and gentle comparisons in both orders. Look for moving highlights, hair and thin foliage. Check the time until new scenery appears.
- Hold right drag while strafing, turn rapidly and then stop. Verify the quiet interval restarts only after settling. Repeat with left drag, wheel zoom, a skill and a map change.
- Check crowded combat, newly spawned effects, underwater transitions and stop/start in one game. Compare first-pose age, long holds, stale poses, GPU cost and missed effects in addition to raw frame rates.
- Keep the [measurement procedures](../tools/measure/README.md#scenery-timing) and source logs together locally. Do not upload game captures or private game logs.

## Turning through a pause

A simulated turn briefly reaches near-zero speed when it changes direction.
Six 80 Hz trials showed the scenery scheduler deferring work at that point
even though the turn was still under way. The same camera path in the
Norn home instance (60% resolution, 1821 pixels per eye, 10–26 s scored)
then gave 15 and 12 early deferrals in the two 250 ms controls. With the
half-second threshold, ten runs across two launches had zero early or late
deferrals during that turn. At rest, 5.5–8.5 s, all ten still deferred
scenery. The maximum time between refresh requests and the six-post
limit on effect history are unchanged.

This change spends a little more work when coming to rest. It does not
prevent every long hold. Using [SceneHolds.py](../tools/SceneHolds.py),
the first comparison found twelve complete holds of four or more refreshes
in each arm over 32 seconds. Three of the control holds coincided with a
quiet interval. All twelve in the longer-settle arm involved a redraw
during another build. The simulator can select the longer interval with
`turnrest` and still records the previous 250 ms control without that flag.
