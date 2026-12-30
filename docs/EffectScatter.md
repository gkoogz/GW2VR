# Stereo effects

The ordinary hole filler and the particle pass share a source search.
Particle commands always send flag 32 and optionally 256 for separated
colour. Compiling that same search with these two possibilities lets the
driver skip the branches for solid surfaces. The same depth tests,
occlusion, competition between overlapping fragments and alpha blending
apply. Both eyes still use their own visibility. This adds one small
compute shader per renderer with no extra pass, persistent image, cache
delay or readback. If the driver cannot create it, the ordinary search
remains available.

## Checks

* `LitStereoTests --effect-route` exercises both eyes, two colour formats,
  empty, sparse and dense effects, depth conflicts, edge cases and
  asymmetric views. Use `--gpu-effect-route` for hardware.
* In a saved stereo series, `LitStereoTests --effect-recording 0 5`
  reads poses 0 and 5. Use `--gpu-effect-recording` on the graphics card.
  It checks the packed source winner and final RGBA at **every** pixel,
  including holes. It reads each eye's own post-glass depth when
  available. For an incomplete stereo depth pair it uses both pre-glass
  depths. A left-only capture exercises only its recorded side.
* `LitStereoTests --gpu-effect-cost 0 5` also measures the full effects
  pass. Each mode gets 24 batches of four passes in counterbalanced order.
  Disjoint timestamps are discarded. The test program can additionally
  specialize the pixel shader separately or together with the search.
  The player keeps the normal pixel shader.

The software renderer and a Radeon RX 7900 XT each matched their own
reference across 18,270,784 synthetic pixel comparisons and 253,722,912
recorded ones. The recordings cover eight 1,821-square left eyes with
post-glass depth and three 2,480-square stereo pairs with pre-glass
depth. They contain relatively sparse effects. Device results are
compared to the same device to avoid confusing floating-point differences
across drivers with regressions.

| Target side | Views | Baseline median range per eye | Specialized search | Saving per eye |
|---|---:|---:|---:|---:|
| 1,821 | 8 | 74.32–78.90 µs | 61.55–66.73 µs | 12.17–14.10 µs |
| 2,480 | 6 | 109.78–116.95 µs | 95.58–103.35 µs | 13.36–14.21 µs |

Changing the resolve stage gave little further benefit. These are
isolated GPU costs. The savings are far smaller than the multi-millisecond
delays in [stereo delivery](CopyTimeline.md).
