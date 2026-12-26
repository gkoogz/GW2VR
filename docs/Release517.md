# GW2VR 0.9.51.7

Experimental Windows x64 release for PC OpenXR. [Download the installer and checksum](https://github.com/gkoogz/GW2VR/releases/tag/v0.9.51.7) · [Install or remove GW2VR](Install.md) · [Earlier changes](Release51.md)

Start with your usual settings in True VR. The changes to player motion, scene preparation and scenery selection work without turning on the experimental checkboxes. Leave **Smooth head motion** and **Faster world updates** off for the first comparison. They have separate latency tradeoffs.

## Changes you may notice

- **Running while turning.** The player and carried equipment now share a bounded correction when GW2 reports uneven motion. In a short in-game run with simulated head turns and an independent pan, forward jumps over 10 cm fell from 37 of 226 measured changes in visible body depth to 0 of 215. A second measurement of the player's draw positions went from 29 of 154 to 0 of 169. One sideways trial still had a jump. These tests did not measure the physical grip or the feel of a real headset.
- **Looking back.** The renderer gives distinct directions priority and checks which resources they actually share. In two earlier short-arc comparisons, the share of matched views with over 1% missing sampled depth fell from 17.76% to 7.80% and from 24.18% to 17.33%. Those trials used the original 512 MiB ceiling. The new setting below is a separate change.
- **Scene preparation.** The renderer batches compatible object placements, checks exact index data before reusing it and reuses temporary memory for shader constants. Two timed comparisons saved 1.95 and 2.83 ms of CPU preparation per scene. Eye submissions changed by +0.02 and +1.66 pairs/s. Building a new world and sending a pair of eye images happen at different rates.
- **First use, sky and interface.** Nine selection outline programs are prepared before play. Bright features keep their shape better when moving out of the original sky image. The renderer checks the ages of a scene and its matching HUD together after a short stall. Thin edges, animated effects and names can still flicker.

## Try a different scenery limit

Choose **Ctrl+Alt+V → Advanced → Picture details → Scenery limit** in True VR. The setting changes how much recent scenery can accompany the current scene as you turn. The renderer applies it to the next eligible scene for both eyes. This works independently of **Keep scenery outside the view**.

| Choice | When to use it |
| --- | --- |
| **512 MiB** | Previous ceiling. Try this first if turning now feels heavier. |
| **768 MiB** | Default. All 704 of the individually measured extra views fit at this size in the saved Lion's Arch sample. |
| **1,024 MiB** | Optional for heavier scenes. It gave no extra opportunities in that sample. |

This limit controls which saved views fit. It does not allocate the entire amount, cap GW2's total memory or prevent a larger current scene from drawing. Existing settings files that lack the new key use the default. The same three wide views, four narrow views, 3,840 draw records and expiry rules still apply. The game must have drawn a surface before it can be saved. Characters and effects receive no additional history.

The renderer starts at 512 MiB. It checks the local graphics memory budget for the process, system commit headroom and available physical memory at startup and every ten seconds while VR is active. It uses the smallest margin. To raise the ceiling it requires at least 3,072 MiB for 768, or 3,584 MiB for 1,024. Each level steps down if the margin falls more than 512 MiB below its entry threshold. Missing data returns the ceiling to 512. Your saved choice stays in place. Check the active limit under the setting.

Extra scenery can take longer to draw. The [turn report](TurnEvidence51.md#what-the-scenery-limit-can-change) separates the memory calculation, the actual depth samples and the stereo rendering tests. The eight original recordings contained small gaps on returns where earlier scenery might help. With the eight recorded camera paths driving a generated wall, missing wall area averaged 3.45% at 512, 1.63% at 768 and 1.34% at 1,024 MiB. The last increase lost coverage in two of sixteen eye comparisons. These are [controlled stereo results](TurnEvidence51.md#moving-stereo-control-with-a-known-complete-scene). The larger limit has no demonstrated frame-rate benefit.

## What was tested

At code revision `d0eba19` the Release build passed **204 of 204** CTest checks in 1,760.88 seconds, with no skips. The measurement tools passed another 15 tests. The standalone loader, both image orders, map transition, hardware stereo and installer round trips are included. Setup also passed `/quiet /verify`.

An earlier parallel run of the pre-limit candidate failed the capture throughput and software map-transition tests while another build was running. The same two tests passed in isolation and again in this full serial run. The thresholds and timeouts were unchanged.

The [movement and timing review](Quality51.md) covers the original failing tests, player samples, map reopening, the full image-order rehearsal, lighting and remaining issues. The [turn experiments](TurnEvidence51.md) used live GW2 with a simulated headset in Lion's Arch at a 60% target, 1822 × 1822 per eye, with adaptive world sizing. The larger ceiling was tested separately with saved recordings and generated geometry on the D3D11 hardware renderer. There has been no fresh in-game comparison of the three limits or physical headset acceptance on this release.

## Next tests and open questions

1. On Steam Frame, compare 512 and 768 at the same seat, resolution, zoom and graphics settings. Give the history at least 12 seconds to settle. Check the active limit, a natural turn back past a landmark and nearby object trails. Compare frame intervals, scene age and gaps. Try 1,024 only where memory is still the limiting factor.
2. In **True VR Fixed**, combine a short run, strafe, actual mouse grip and release, a small head turn and a ground cast. Check the player's clothes, equipment, pointer and impact. Repeat the troublesome part in **Orbit**. An injected pan after the mouse read cannot verify button handling.
3. Check a waypoint load, world map, inventory and confirmation dialog. Switch windows and return. Check whether the camera needs a small mouse movement, and inspect the reported loss of green with the keyboard camera active.
4. Measure a physical headset session with `python -B tools/measure/headset/session.py GW2VR.log --focus foreground`. Look at **Rolling scenery** and the game's frame time alongside both-eye delivery, animation and scene updates. The previously unexplained GPU time on the physical headset did not recur at the same scale in the simulator. Compare a Quest separately.
5. For a deliberate image-order comparison only, use the [one-session procedure](Quality51.md#validation-and-release-checks) with the new marker `image-order-0.9.51.7.once`. The ordinary build keeps the established order. Older markers cannot opt this version in.

Keep captures and raw logs local. Report the map, selected and active MiB, motion, frame size and aggregate timings when sharing results.
