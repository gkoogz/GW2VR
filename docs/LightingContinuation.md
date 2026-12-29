# Carrying deferred lighting within an eye

**Decision — test host only.** A faster isolated shader did not increase the rate of new stereo pairs in the matched live trial. Keep the stock shader on the player path.

## What is shared

A pixel that needs an estimate used to evaluate part of the lighting twice. The experimental first pass stores its current footprint and flags in one private RGBA32_UINT texture. Only a deliberate deferral writes D16 code 21845. The next pass consumes those values in the same eye, at the same pixel. Zero continues to mean discarded, and full depth continues to mean completed. The second eye starts from a fresh depth clear. No history, sky replacement, interpolation, new spatial decimation or cross-eye colour reuse occurs.

The motion host bakes a separate shader family. It checks format support, caps the scratch estimate at 160 MiB, checks 64 MiB additional local budget, and drains the old allocation before resizing. Unsupported paths retain the ordinary shader. A failed allocation never supplies a continuation. The allocation on the test machine at 1821 square was 53,149,696 bytes.

## Checks on December 29, 2026

* LightingCost replay with two paths, ten poses and 44,962,920 pixels per path. The respective median shader speedups were 1.090 and 1.207, saving 0.120 and 0.311 ms per eye. Both strict comparisons reported the same single red-channel difference of one code. Depth, ownership, masks, class and routing agreed. Tracing the failing G4 pixel found two intermediate red values of 0.03284958377 and 0.03284957260. The resulting values straddled a quantization boundary. Keep that failure visible in strict checks.
* Live matched input using the motion host at The Wizard's Tower, stationary character with simulated head movement at 60%. Each pair used one view matrix, one current scene and the same camera for both targets. The first target used the ordinary path. The second used the candidate in the trial take only. Six trial views, 19,896,246 pixels, no differences in colour or depth. Check the dedicated matched file signature with `tools/CompareMatched.py`. Do not treat a stereoscopic pair or a neighbouring game frame as an equivalent reference.
* Live stereo in the same simulator, no image recording. Run order control, candidate, candidate, control. Inside seconds 10–26, compare each candidate second with the mean of matching control seconds using `tools/CompareSceneTiming.py --start 10 --end 26 --tile-tolerance .15 --pose-points 10 --adjacent-points 5`. Of 32 seconds, 29 matched the early control and eight of those also matched the late control. The controls and trials averaged 38.25 and 38.07 displayed fresh pairs/s, 29.04 and 29.21 new scenes/s, and 133.68 and 139.02 ms p95 source age. The scene and pair rates measure different things. Every eligible eye took the shortcut. The two trial takes also included 384 and 240 ordinary fallbacks across the wider test interval. The full-rate result includes those fallbacks.

The late control slowed down. Unmatched full-window rates would suggest a gain. Neither analysis establishes a reliable improvement. No physical headset was used. Keep the benchmark for testing future approaches against the same inputs, especially the cheaper cases where the extra memory traffic has the largest relative cost.
