# Same-frame HUD extraction

The candidate reads all the same cells, including those needed for input. Sixteen 4 × 4 cells at a time fit the extraction mask for one 64-pixel-wide artwork tile. Use integer SIMD for aligned-size groups, a scalar tail for an incomplete group, and separate masks for pigment, unclaimed ink and possible cards. Components grow in horizontal spans. Neighbours one cell beyond both ends preserve diagonal connections. Mutable ownership is always tested at consumption.

The reference and trial both read a single completed layout. The trial compares the ordered captions, their tracking state, contact points, coverage used by the pointer, window and skill geometry and occupied artwork tiles. Verification keeps the ordinary layout for display. The speed check uses independent per-layout draws of the old and new algorithms. Full-camera-motion trials then test the faster path alone.

## December 29, The Wizard's Tower

The same conditions as [the world tests](WorldWork.md) apply. The two hardware and software HUD fixtures, all 65,536 four-by-four binary masks, odd pitches and widths, 1080p, 1440p and 4K synthetic layouts passed. In the live simulator verification take, 973 paired layouts, 24,438 captions and 224,179,200 coverage cells matched with zero layout disagreements. The separate pixel-constant experiment saw 1,263,628 checks with zero mismatches by the final sample. It uses owner references already held by the same call, still obtains fresh bindings and still copies every accepted buffer.

| Stage | Ordinary mean | Trial mean | Estimated saving per game post |
|---|---:|---:|---:|
| Layout extraction, 269 and 260 samples | 2.037 ms | 0.681 ms | 1.321 ms |
| Constant capture, 184,395 and 184,452 samples | 250 ns | 203 ns | 0.032 ms |

The other four takes bracketed two trials of the HUD change alone. HUD time per post was 1.943, 0.706, 0.681 and 2.020 ms respectively. Only 23 of 32 candidate seconds matched the normal criteria. Game posts rose from 32.18 to 32.83 per second but new scenes fell from 30.66 to 29.84 and fresh pairs from 38.23 to 36.10. Mean queue time rose from 5.96 to 8.19 ms. We cannot infer that a shorter HUD stage reliably increases stereo delivery. Repeat under other scheduling policies and keep the scanner experimental until it benefits overall delivery.

Use `tools/SplitCost.py` for the within-take costs, `tools/PostTiming.py` for per-post times and the comparison parameters in [lighting continuation](LightingContinuation.md) for active seconds. All control markers live only in the simulator.

## Testing a second scan of unchanged pixels

The ordinary HUD extractor clears its ink target and tests each 4 by 4
cell for changes before fitting opacity. The `hudblank` trial also records
any change within either native name pass. Only a cell with zero control
evidence, no altered name, no minimap or private glyph overlap, and full
coverage of any separate window input may omit the final ink scan.
The shader still emits depth, actor flags, history and a zero statistics
cell. The original kernel remains the player shader.

Build `HudBlankTests` and pass `src/HudExtract.hlsl` as the first argument.
`--warp` runs software comparisons. `--timing` adds a 2560 by 1440 case and
balanced hardware measurements. The two variants consume the same inputs
and independent histories. In the first software run, all 39,932,672
bytes of ink, metadata and history matched across 26 synthetic frames,
including a scaled world and partial cells.

The hardware sweep also matched 705,003,520 bytes. The blank check reduced
the GPU pass from 1.48 to 0.94 ms on an empty HUD, 1.49 to 1.01 ms with
names and 1.50 to 1.02 ms with glyphs and the minimap. A dense fade had
little to gain. In delta25 the path ran 4,098 times without a fallback.
Only 6 of 32 seconds matched the control workload for the blank check alone.
In the repeat (delta26) the check matched 21 of 32 seconds, averaging
33.87 fresh pairs/s against 34.46 for the reference. New scenes averaged
29.28 against 29.20/s. These measurements justify the isolated saving
but do not establish a gain in play. Keep it in the timing host.
