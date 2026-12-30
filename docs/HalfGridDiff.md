# Attributing a half-grid difference on hardware

**The pinned S shader fails exact parity on this adapter.** The unmodified B/S comparison found a small, repeatable difference in retained lighting. Both full-resolution color passes and full-resolution depth matched throughout this sequence. Deliberate changes to the same six grid cells showed that consumers can use them. Those larger effects belong to separate controls.

## Reproduction

Use the [shared preflight](WarpHalfCheck.md#shared-preflight) and [hardware selection rules](PairHalfGate.md#reproduction-contract). Set `$Lab` to the prepared lab, `$Adapter` to its verified local DXGI index and `$WarpRecord` to a successful **matrix** ID from this exact helper set. The earlier [paired run](PairHalfGate.md) is historical context. This diagnostic requires its own stable controls. It uses the original 1821² Meadow incident pose 0, the recorded left eye and two independent lighting states.

Run from the repository root with fresh lowercase IDs. Use one command at a time. Inspect `half-diff-<record>.json` after each. Require `phase` equal to `complete` and the status shown below. A child has a 180 s limit. [The driver](../tools/HalfGridDiff.py) omits the timing entry point, timestamp and pipeline-statistics queries. No frames are exported.

```powershell
$common = @('--lab', $Lab, '--adapter', "$Adapter", '--warp-record', $WarpRecord)
python -B tools\HalfGridDiff.py @common --mode controls --record probe-controls-a
```

**Controls** require exit 0 and `stable controls`. The harness runs B/B and S/S, each in both processing orders. Changed bindings, missing work, any unequal array or unstable signature stop attribution.

```powershell
python -B tools\HalfGridDiff.py @common --mode trace --controls probe-controls-a --record probe-trace-a
```

**Trace** deliberately exits **2** for either completed outcome. Argument errors can also exit 2. Check the fresh receipt. Proceed only on `difference reproduced` with 1–32 fully listed sites in the step 4 union. A completed `not reproduced` leaves equivalence unresolved. Each B/S and S/B arm must match its same-source control signature. Reversing processing order must preserve the rows and swapping bindings must preserve difference counts.

```powershell
python -B tools\HalfGridDiff.py @common --mode influence --controls probe-controls-a --trace probe-trace-a --record probe-influence-a
```

**Influence** requires exit 0 and `interventions recorded, equivalence blocked`. It requires the trace linked to the same controls, matching source and build support, adapter, system and provenance. All three modes set `promotion` to false.

## Unmodified B versus S

[The harness](../tools/HalfGridDiff.inl) checks the bound pixel shader with `PSGetShader` on every new grid. The seven entries of `diff` count changed elements in packed RGBA16F, valid half depth, D16 completion, dense owner, first RGBA8, final RGBA8 and final D32, in that order. A zero can also mean an attachment was absent on both sides. A discarded site's verified sentinel depth is normalized to zero. Each process compares full arrays. Repeated runs compare SHA-256 signatures and counters.

On a Radeon RX 7900 XT with driver `32.0.32031.5009`, all four same-source traces were stable. All four mixed-source traces gave these counts. Only the green half-float changed. All other attachments agreed.

| Step | Side and action | Changed grid sites | Maximum absolute green difference |
| --- | --- | ---: | ---: |
| 0–3 | Natural sides 0 and 1, reuse 0, then guided rebuild at +32 ms | 0 | 0 |
| 4 | Side 0, same capture, switch opaque before refraction to combined | 6 | 0.000244140625 |
| 5 | Reuse combined grid | 6 | 0.000244140625 |
| 6 | Guided combined rebuild at +32 ms | 5 | 0.000244140625 |
| 7 | Reuse guided grid | 5 | 0.000244140625 |
| 8 | Rebuild at +181 ms with recovery, filling and soft sky disabled | 4 | 0.0001220703125 |
| 9 | Side 1, natural layer with half estimates bypassed | 0 | No grid |

The step 4 layer switch cleared flag 4096. Both arms went from 171,058 to 171,052 valid cells. Those **six lost cells** describe a change over time within each arm. The **six disagreements** were valid in both arms, with identical guide keys and depth. They occupied indices `215027, 385436, 405468, 406715, 413510, 650206` in a row-major 911 × 911 grid. The largest separation was three representable half-float steps. Step 6 included a newly differing index. The counts cannot establish that the same errors propagated through history.

## Deliberate perturbations

After observing step 4, the second state of each B/B or S/S pair receives one edit to all six sites together. `drop` clears payload and writes the invalid depth sentinel. `mark` replaces RGB with alternating signs of 8 while preserving guide key and depth. The untouched state must still match the control. Both processing orders repeated the following results.

| Edit | Step 5 D16 / first / final changed pixels | Steps 6 and 7, grid sites per step B/B and S/S | Steps 6 and 7, final pixels per step |
| --- | ---: | ---: | ---: |
| Drop | 15 / 29 / 21 | 2 and 3 | 0 |
| Mark | 0 / 37 / 37 | 3 and 4 | 1 |

The later marked difference was one red code value. Neither edit left differences in steps 8–9. Dropping changed no final color at the six exact centers, yet all six 3 × 3 neighborhoods contained a change. A center-only check would miss it. The grouped intervention demonstrates sensitivity to these sites collectively. It cannot assign a contribution to each site or establish visibility of the original green differences.

## Receipt chain

The following SHA-256 values identify the retained numeric evidence. All three records link to [matrixb](WarpHalfCheck.md#recorded-evidence). The Meadow 0 input identity is `8c8f6e878ad34a650849085be31841f9e6094799b87f76650e8cef48a16ab666`.

| Receipt | SHA-256 |
| --- | --- |
| `half-diff-grid-controls-a.json` | `4432b4b3b5bde0f9e6f91980a14d1492e8f799dd0683d6e19efdb03c6f19e025` |
| `half-diff-grid-trace-a.json` | `86aab8bef9111200bef758fc55a7a55d3f293735fa49e67a023d5041ef5a3e94` |
| `half-diff-grid-influence-a.json` | `0888afdd5d7a4d4a98c170f401be9b8b2182860d9637f68baf32ff1f7008eca2` |

These results concern the exact B and S revisions only. A changed shader requires independent source and program identities, software coverage and fresh hardware controls. Keep exact attachment equality as the prerequisite for timing.
