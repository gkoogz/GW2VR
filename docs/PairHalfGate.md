# Paired hardware gate for half-resolution lighting

**The archived B/S test stopped in hardware verification. No timing sample was collected.** A successful [WARP check](WarpHalfCheck.md) admits a candidate to this extra correctness check. An unequal intermediate attachment blocks timing even if the final colors match.

## Recorded stop

`pair-half-sham1.json` (SHA-256 `c2f84c9e9343d646e60f762cef8e07349236cadadcc13b808fe2ca6c17eb80d8`) references `warp-half-matrixa.json` (SHA-256 `c8b0eb760a20b7bc07d5e68a5234fab0f15301caae2f3231e7dc351f586cfe92`). Its first group is Meadow, phase `hardware verification`, child exit 1, overall status `incomplete`. This earlier driver retained no failing tuple in the JSON. **Sham changes only the timing phase.** Verification always compares B against S. A B/B stability test never started here.

[HalfGridDiff](HalfGridDiff.md) independently repeated the failure with the later `matrixb` lineage on a Radeon RX 7900 XT, driver `32.0.32031.5009`. Meadow pose 0, step 4, side 0 changed 6 of 829,921 RGBA16F grid cells on switching to the combined layer. Both versions wrote valid values at all six sites. Green differed by up to three half-precision representable steps. The unmodified first and final RGBA8 arrays matched. Deliberately damaging the retained grid in a separate experiment changed output pixels. Those perturbations are excluded from the B/S comparison.

## Reproduction contract

Use the [shared preflight and pinned B/S definitions](WarpHalfCheck.md#shared-preflight). Run from the repository root with the game closed and the same retained corpus and reviewed helpers. Set `$Lab` to the prepared lab, `$WarpRecord` to a successful current `smoke` or `matrix` ID, and `$Adapter` to an explicitly verified local DXGI `EnumAdapters1` index (0–31). Use a matrix for four-pose coverage. A smoke admits only Meadow 0.

[PairHalfGate.py](../tools/PairHalfGate.py) verifies the receipt, generated WARP sources, helper fingerprint, fixture identities, retained support and compiler. [The hardware harness](../tools/PairHalfGate.inl) rejects remote and software adapters and requires feature level 11.0 or higher. Keep the host and display mode stable. Check the adapter tuple of index, vendor, device, dedicated memory and feature level against the intended device. The tuple cannot distinguish identical boards reliably. The host inventory is sorted by name, independently of DXGI order.

These are separate invocations with fresh example IDs. The pinned S already fails on the recorded adapter. Repeating it unchanged there cannot answer a timing question.

```powershell
$common = @('--lab', $Lab, '--adapter', "$Adapter", '--warp-record', $WarpRecord)
python -B tools\PairHalfGate.py @common --mode sham --record light-sham-a
```

Inspect `pair-half-<record>.json` after each invocation. Stop on any failed exit, incomplete phase, changed environment or noisy B/B timing. Current failed-child diagnostics can include `lastAttempt` and `mismatch`. Preserve the first failure. The driver does **not** require a separate successful sham receipt before accepting `paired`.

```powershell
# Only after exact verification and review of the sham.
python -B tools\PairHalfGate.py @common --mode paired --record light-paired-a
```

```powershell
# Optional attribution in a separate run after parity.
python -B tools\PairHalfGate.py @common --mode split --record light-split-a
```

Each group runs the seven-step exact hardware comparison first, checking the selected routes and program identities against WARP. Hardware arrays are compared **between arms on that device**. Valid cell counts can vary across devices. At Meadow 0 step 4, WARP counted 171,054 valid cells and the hardware trace counted 171,052. Only after a group passes does a separate child time it. A later group failure invalidates the overall result. Each child has a 240 s limit. The temporary build has a 300 s limit.

## Reading a completed timing receipt

- `sham` times B/B. `paired` times B/S. `split` times B/S with additional nested timestamps around each half-grid draw. Only `paired` can return `offline paired signal`. A successful diagnostic or a held result can both exit 0 with `diagnostic only or hold`.
- Each fresh iteration advances the sequence while holding the captured timestamp and pose fixed. Both arms process the same left input twice with separate side histories. The natural layer must build both grids without a guide. Two warmups precede eight measured pairs with B, other, other, B leading in each four. Each Meadow pose and the last Gate pose also run two warmups and four cached pairs without a rebuild.
- The two arms must match in full output color and depth at cold side 0, last fresh side 1 and last cached side 1 where applicable. These are endpoint checks. Timed iterations omit the extensive parity readbacks and depth sentinel clear. Cold pixel shader invocations divided by grid sites describe invocation density. The query cannot measure GPU occupancy.
- The GPU spans are `eyes = call0 + call1` and fresh `charged = reference + eyes`. Cached `charged` equals `eyes`. The intervening reset copy and CPU issue time are reported separately. Disjoint, invalid or unresolved timestamps invalidate the trial.

[The scorer](../tools/PairHalfGate.py) computes paired B-minus-other milliseconds, positive for a saving. For each metric the floor is the largest of the paired differences' median absolute deviation, eight maximum timestamp ticks and a fraction of median B (1.5% for `eyes`, 3% otherwise). For both fresh `charged` and `eyes`, each lead-order median must exceed its floor and at least six of eight pairs must be positive. Both individual call medians must improve. Reference and available cached charged controls veto a signal if the absolute median exceeds the floor or an absolute order median exceeds both the floor and twice the deviation.

Every selected pose must pass. Even a signal would cover isolated replay only. It gives no evidence about game competition, head motion, headset delivery, missed pictures or user-visible performance.
