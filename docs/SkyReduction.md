# Sky lighting timing and evidence

The reduction for the fraction of sky in the source picture has a single output pixel. Its previous loop depended on one texture read at a time for 48 × 27 positions. On the test Radeon this was expensive even though the other pixels were mostly finished. The new program keeps the same texture, coordinates, thresholds, integer accumulation and normalization. An outer loop visits batches of 16 consecutive cells and the shader compiler can issue their reads together. It still tests all 1,296 cells. There is no new persistent texture or lower sampling rate.

## Validation

Build `LightingCost`, set `GW2VR_COST_SKY=1` and `GW2VR_COST_FLOW=1`, and use `--gpu --compare --scale 1821 1821 19 0` in a compatible local eye capture. The tool loads a serial version of only the sky reduction in its control instance. It alternates order and advances two independent histories on the same source and camera. It compares the active rows of the floating-point light bands, current and previous sparse histories and tint when present after each timed step. It also checks final color and depth on the first and last steps. Readbacks run outside the GPU timing intervals. It must actually run the angular field shader. An empty or bypassed sky does not pass.

Use `--gpu --compare --all-sky --scale 1821 1821 12 0` to warm both histories with 22 different directions. A third run uses `GW2VR_COST_INCIDENT=1` and `--gpu --compare 9 0` for captures containing the original light records. Do not combine this option with scaling or artificial history. The tool replays the recorded left pose twice so the second pass measures the cost after the shared reduction. It cannot verify binocular alignment or headset comfort.

| Input | First lighting pass, serial (ms) | Batched (ms) | Saved (ms) |
| --- | ---: | ---: | ---: |
| Field 1 | 3.137 | 2.867 | 0.270 |
| Field 2 | 3.051 | 2.819 | 0.232 |
| Field 3 | 2.464 | 2.216 | 0.248 |
| Field 4 | 2.718 | 2.464 | 0.254 |
| Gate | 2.196 | 1.939 | 0.257 |

Medians at the selected test resolution, one adapter. All five original, five warmed and four recorded-light comparisons passed. The warmed saves ranged from 0.216 to 0.266 ms. The light-record saves ranged from 0.243 to 0.255 ms. The second pass was essentially unchanged. These savings apply only when the scene refreshes that lighting data. Two additional older captures lacked required color inputs and were excluded.

## Alternatives rejected

* One bit per sample to skip exactly empty radiance or blocked aperture cells worked in the selected captures but saved only about 0.01–0.07 ms beyond batching in a repeat. The extra scratch row, additional shader paths and dense-sky worst case made the simpler approach preferable.
* Unrolling the floating-point horizon search altered the result at row 129. Some versions changed only a few low bits and another changed more at a texel boundary. Rejecting that variant kept the original horizon logic intact.
