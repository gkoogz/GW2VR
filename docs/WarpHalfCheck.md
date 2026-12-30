# WARP check for the half-resolution lighting shader

**The two pinned shaders matched in all 28 software comparisons. Hardware subsequently found a difference.** This Windows D3D11 test asks whether the two versions produce identical intermediate and final data on specific retained inputs. It cannot establish hardware parity, headset behavior or speed.

## What it runs

[WarpHalfCheck.py](../tools/WarpHalfCheck.py) assembles [the WARP harness](../tools/WarpHalfCheck.inl) from Git objects. Both arms use B's loader, C++ path and headers. Only the embedded lighting shader text changes. The checked-out `LitStereo.h` does not select the candidate.

| Arm | Commit | Role |
| --- | --- | --- |
| B | `1f54beb65b37309e134f6fb4b8daa6fb43e720fc` | Reference implementation |
| S | `d0679eaf203f108b16f39689d0ea3df2f5de569c` | Specialize `LIGHT_HALF` for the measured holes-only route, including earlier rejection of invalid depth and recovered owners |

Both ordinary and `BEFORE_REFRACTION` half shaders use `ps_5_0`, strictness and optimization level 3. The exact cache key includes the full preprocessed source and compiler identity. The harness requires distinct B/S bytecode for each family and a consistent match to the fixed table. `fixedHalf` was `B` in the recorded matrix.

## Shared preflight

These are local reproduction commands for a prepared lab. A source checkout alone lacks the private recordings, receipts and pinned build support.

- Run from the repository root with Git history containing both revisions, Python 3.10 or later, x64 MSVC and the Windows SDK. Set `$Lab` to the **existing** lab under the shared data root. Its Ninja Release test tree must match this source, binary directory and capture root. The guard also queries the configured workstation drives, including a fixed archive drive in [BenchLab.py](../tools/BenchLab.py). Stop if storage inspection fails.
- Close the game. Finish and restore any active lab run. Require an empty `frame-audit`, a free lab lock and no concurrent edits. Never clear an audit or remove an active receipt to pass preflight. Allow at least 256 MiB additional disk headroom and several GiB of memory. The shared data limit is strictly below 100,000,000,000 bytes with at least 100 GiB free after the allowance.
- Require the reviewed planner and B helper versions checked by `steady`, plus a matching `FixedStereoShaders.h` and `video.lib` pair selected by `dependencies`. Use a trusted lab and cache. The drivers build temporary executables under the lab and retain numeric JSON and possible shader-cache entries. They do not install a player or export frames.
- `bench.local.json` must identify the recorded corpus. The required `eye-lit-old-a.json` has SHA-256 `93e8d4c067159f8f5c20bdf04a7e25dbba2833bcbc357d397bfcda001ca53be8`. [BenchReplay.input_key](../tools/BenchReplay.py) covers both metadata tables, left-eye inputs and applicable optional attachments. A resample or substituted pose invalidates the comparison.

Use fresh lowercase record IDs for each attempt. Inspect `warp-half-<record>.json` in the lab after each command. Require exit 0, complete groups and `equal on exercised WARP paths` before continuing.

```powershell
python -B tools\WarpHalfCheck.py --lab "$Lab" --suite smoke --record check-smoke-a
if ($LASTEXITCODE -ne 0) { throw 'Smoke failed' }
python -B tools\WarpHalfCheck.py --lab "$Lab" --suite smoke --record check-smoke-b --repeat-of check-smoke-a
if ($LASTEXITCODE -ne 0) { throw 'Repeat failed' }
python -B tools\WarpHalfCheck.py --lab "$Lab" --suite matrix --record check-matrix-a
```

| Suite | Poses | B/S comparisons | Child limit per group |
| --- | --- | ---: | ---: |
| `smoke` | Meadow 0 | 7 | 600 s |
| `matrix` | Meadow 0, 7 at 1821² and Gate 0, 8 at 3036² | 28 | 900 s |
| `endpoints8` | Same four, two warmups plus eight fresh iterations | 80 | 1800 s |
| `endpoints24` | Gate 0, 8, two warmups plus 24 fresh iterations | 104 | 2700 s |

The endpoint suites compare both logical sides on every iteration. All suites feed **the same recorded left eye** to both sides. Each arm has independent lighting state. Meadow incident poses start fresh. Gate lighting poses share instances. The optical water fixture supplies no lighting comparison.

## What counts as equal

In the short suites, steps 0–1 build the natural layer on sides 0 and 1. Step 2 reuses side 0. Step 3 advances the sequence and capture time by 32 ms and offers history as a guide. Step 4 changes only the layer on that capture. Here the route changes from opaque before refraction to combined, clearing flag 4096. Step 5 advances 181 ms and disables dense recovery, filling and soft sky. Step 6 disables half estimates on natural side 1. The program checks route flags, binding decisions and expected work. A guide being available does not prove a particular tap contributed.

The comparator checks packed RGBA16F, valid half-grid R32 depth, D16 completion, dense owners where present, first and final RGBA8, and final D32. Valid cells must have finite RGB, a guide key in `0x0800..0x631f` and depth equal to the full-resolution point `(2x, 2y)`. Empty cells must retain zero payload and their sentinel depth. Only that verified invalid depth is normalized before comparison. Step 5 deliberately uses 0.25 for B and 0.75 for S. An isolated failure there needs an equal-sentinel control. The step 0 comparator self-test flips and restores one CPU-copy bit.

Clear points, recovered owners and a conservative CPU-projected subset of interior matches must have no estimate. Every pose needs natural payload, interior matches and a residual color change. Residual work may change only unfinished points. Within a run comparison uses whole arrays. `--repeat-of` compares identities and observations including 64-bit first-color, final-color and depth hashes. It cannot compare every intermediate byte across runs.

## Recorded evidence

`warp-half-matrixb.json` (SHA-256 `ac5e1ce650f04370502b437fecba40028124a7bd8e469010ceb05f93ef194064`) completed both groups in 357.25 s total wall time. Step 0 coverage follows.

| Pose | Valid cells | Interior matches | Recovered centers | Pixels changed by residual |
| --- | ---: | ---: | ---: | ---: |
| Meadow 0 | 171,060 | 119,405 | 831 | 276,997 |
| Meadow 7 | 164,202 | 107,550 | 1,112 | 392,497 |
| Gate 0 | 819,392 | 274,127 | 1,492 | 170,201 |
| Gate 8 | 1,101,712 | 276,759 | 732 | 164,920 |

The earlier `smokeb` repeated `smokea` successfully. `matrixa` had identical observations to `matrixb` but a different driver and planner fingerprint. They are separate receipts. No endpoint-suite result is claimed here. Preserve failed tuples and attachment counts. See [hardware verification](PairHalfGate.md) and [independent attribution](HalfGridDiff.md) before considering any further run.
