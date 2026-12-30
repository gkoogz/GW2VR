# D3D11 queue openings

**Hold both mixed-workload changes.** Limiting the world producer to two outstanding groups reduced long picture delays in this synthetic workload. It also delayed completion of the world and picture together, lost time at many matched offsets and introduced two new missed deadlines under the heavier load. Adding signals alone gave no repeatable advantage over flushing.

This probe tests when one device can get work through while another is busy. There is no game, swap chain, headset, compositor or continuous frame stream. An earlier GPU timestamp cannot establish a faster game, lower displayed scene age or a safe scheduling policy.

## Reproduce the analysis without hardware

From the repository root with Python 3.10 or later, run the [in-memory regressions](../tools/TestQueueOpenings.py). They synthesize complete ledgers, including malformed controls and examples where an earlier handoff gives no earlier finish.

```powershell
python -B -m unittest discover -s tools -p TestQueueOpenings.py
```

To inspect existing local evidence, set `$TwoLedger` and `$MixedLedger` to the corresponding raw ASCII files. These commands read the files and print JSON.

```powershell
python -B tools\QueueOpenings.py "$TwoLedger"
python -B tools\QueueOpenings.py --mixed "$MixedLedger"
```

[The scorer](../tools/QueueOpenings.py) requires a complete ledger below 1 MiB, the expected hardware priorities, calibration, ordered rows, field names, compatible clocks and a matching trailer. WARP, the earlier two-draw format and a refused priority are ineligible. Preserve the original bytes when checking SHA-256. A completed score can still say `hold` or `unexposed`.

## Workload and controls

[QueueOpenings.cpp](../tools/QueueOpenings.cpp) is an optional Windows test target. [QueueProbeDevice.h](../tools/QueueProbeDevice.h) creates separate devices on the same default adapter. The world submits 12 groups of four full-screen arithmetic draws at 1024². An urgent picture issues 20 draws at 1620², each using nine dependent texture samples. World and picture request relative priorities 2 and 7. A third device in mixed mode requests 0 and runs two groups of either four or eight arithmetic draws, due 0.35 ms before the picture.

| Policy | Between world groups |
| --- | --- |
| U | No explicit signal or flush |
| W | Signal a fence |
| F | Flush the context |
| S | Signal and flush |
| B | Signal and flush, waiting for space before exceeding two outstanding groups |

Every policy performs a final flush. F is the useful control for incremental changes. The rendering path already has [stage handoffs](../src/StereoGpuTime.h) and [pair completion](../src/WorldThread.h). U is an end-only negative control. No arm reproduces the renderer's stage lengths or exact flush count.

Four sweeps cover 24 release points from 0.45 to 8.117 ms, 96 jobs per policy per load. The two-device run reverses policy blocks on alternating sweeps. Mixed runs rotate F/S/B by offset and sweep, pair the two loads adjacently and reverse order. Each job completes before the next. A 2 ms rest follows each hardware job.

For a future changed fixture, use an isolated, approved Windows test environment with the game closed, a free lab lock, guarded storage and a new numeric ledger per invocation. The executable itself does not reserve storage. Retain the build, adapter and driver inventory separately. The process verifies adapter LUID equality internally but the ledger omits the LUID. The [CMake target](../CMakeLists.txt) is excluded from normal builds.

| Native arguments | Purpose | Expected final line |
| --- | --- | --- |
| `--warp` | Software lifecycle check | `complete 30 216` |
| `--warp-mixed` | Software third-worker check | `complete 36 288` |
| `--relative [loops]` | Two-device hardware screen | `complete 480 3456` |
| `--mixed <loops>` | Relative three-device hardware screen | `complete 576 4608` |

Use the same calibrated loop count (1–300) on the same adapter. World calibration must fall within 6–20 ms. Third-device isolated medians must be 0.5–4 and 1–8 ms with a high/low ratio of 1.3–2.8. The probe checks a 26 s budget before admitting each job, excluding calibration. It cannot interrupt a blocked driver call. Exit 77 means priority unavailable. The archived `--soft` request read back urgent priority zero and stopped. No higher-priority measurement resulted.

## What the decision measures

The picture budget is `1000/90 − 3 = 8.111… ms`. A miss means GPU finish beyond that budget from the scheduled release. This is a synthetic deadline. `fromDueMs` includes release slip, CPU submission, time from flush return to GPU start (`handMs`) and the GPU interval. GPU work may begin before flush returns. `retiredMs` includes CPU polling delay. `jointMs` covers the later of world and picture GPU completion, while `allJointMs` includes the third job.

- Require picture issue inside the world interval at least 80/96 times on both arms and p95 release slip at most 0.35 ms. B must have begun waiting before issue at least 72 times. Missing exposure yields `unexposed`.
- For both handoff and due-to-finish, all four sweep p95 gains must be positive. Their mean must exceed the larger of 0.30 ms and either arm's sweep range. Require at least 48 matched wins by more than 0.30 ms, with both issues inside the world and the candidate finishing before its world ends.
- More misses or a mean joint-time loss above the smaller of 0.50 ms and one quarter of mean sweep p95 gain veto the result. Mixed runs apply the same cost ceiling to all-job completion and third-job due-to-finish, with an extra 0.30 ms cap on third-job p95 loss.
- Mixed exposure also needs p95 third-worker slip at most 0.35 ms. In at least 80 jobs per arm, the picture must issue during world work after the third handoff, with the third job still pending 0.30 ms later. At least 48 candidate third-device first groups must complete 0.30 ms inside both world boundaries. Both loads must pass versus F. Identifying a depth benefit also requires S→B replication.

## Recorded two-device screen

`q-open-r3-1.log`, SHA-256 `041ca22391606eb4482960e4be7831195ee1c7021d715a10568fb2bc23bb9089`, used 201 loops and calibrated at 11.374160 ms. All 480 jobs completed.

| Policy | Due-to-finish p95, ms | Misses / 96 | Finished early during world work | Final fence drains |
| --- | ---: | ---: | ---: | ---: |
| U | 12.307 | 52 | 0 | 0 |
| W | 7.252 | 0 | 94 | 0 |
| F | 7.406 | 2 | 91 | 0 |
| S | 6.891 | 1 | 93 | 4 |
| B | 3.643 | 0 | 96 | 1 |

Only U→W and U→F screened forward. S→B improved sweep p95 by 4.257, 3.138, 2.438 and 1.423 ms, yet only 32 matched offsets won. Finishing before the world ended on all 96 B jobs did not imply improving all 96. The final fence drain happens outside the timed spans.

## Recorded mixed screen

`q-mixed-r1-0.log`, SHA-256 `a941036e165b6074d406e35036a87cf5dc8bf26493565a86799f9ea2fe04216b`, used 201 loops and calibrated at 11.499720 ms. The isolated third loads measured 1.992560 and 4.252800 ms. All 576 jobs completed. Both loads met the exposure checks.

| Quantity | 2 × 4 | 2 × 8 |
| --- | ---: | ---: |
| F / S / B due-to-finish p95, ms | 9.751 / 9.272 / 5.217 | 10.438 / 10.775 / 7.229 |
| F / S / B misses out of 96 each | 8 / 9 / 0 | 10 / 9 / 2 |
| F→B matched wins / slower by >0.30 ms | 23 / 34 | 28 / 23 |
| F→B median matched saving, ms | −0.041 | +0.035 |
| F→B deadlines rescued / newly missed | 8 / 0 | 10 / 2 |
| B minus F mean joint time, ms | +0.508 | +0.432 |
| B minus F mean all-job time, ms | +0.001 | −0.063 |
| B minus F mean third-job delay, ms | −2.712 | −1.522 |

B rescued long delays, yet failed the breadth screen twice. The lighter load exceeded the joint-time ceiling by 0.008 ms. On the heavier final sweep, F missed once and B twice. The p95 of 24 samples is the second worst. It rose from 6.456 to 8.273 ms despite a smaller worst case. S→B scored only 27 and 21 wins. F→S added a miss on the lighter load and worsened third-job p95 by 0.428 ms on the heavier one.

## Observer checks and stopping point

[CardClock](../src/CardTime.h) refreshes its offset every 32 calls. Mixed inter-device shifts differed by less than 0.0001 ms within rows. Using CPU observation time instead would count three heavy B misses and 34 paired gains above 0.30 ms. Keep the calibrated GPU endpoint. Timestamp intervals can include interruptions and the probe itself adds queries, synchronization and worker activity. It cannot measure occupancy or prove preemption.

Comparing the 48 F-first and 48 B-first matches separately gave 10 and 13 F→B wins under light load, 13 and 15 under heavy load. The light joint-time penalty varied from 0.672 ms when that load ran first within a pair to 0.343 ms when second. This retrospective split is sensitive to order and offset. It cannot resolve a 0.008 ms excess confidently. The breadth failure remains in both orders.

Do not repeat the end-only comparison, retry a refused priority or sweep queue depths on this evidence. A materially changed workload would need a new matched test, including the next producer cycle and protection against new misses. Neither added signals nor a two-group cap earned a renderer change.
