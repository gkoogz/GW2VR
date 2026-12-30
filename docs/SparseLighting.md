# Lighting only the changes

The opportunity is an extra animation sample from an existing world. A new game scene still needs its own materials and lighting. A sibling uses the same source camera, stereo view and light data, and the newer actor pose. It keeps the regular depth and ownership tests and reruns particles, glass, overlays and final head tracking. Never reuse colors from the other eye.

## Offline test

`SparseLightCost --gpu --sparse-auto 18 0` uses a saved eye and makes synthetic changes to the input, including moving an occluder away from visible background. Enable `GW2VR_SPARSE_STRESS=1` to include distributed and full-screen damage. Both full and partial passes use the same shader programs, independent GPU timestamps and a pixel-by-pixel comparison of RGBA and D32. The GPU finds changes from the original and modified input. Rendering does not need CPU readback. The lab reads the result afterward to check correctness.

At 1821 square pixels, with recorded incident light, across eight recorded views and eight edits each, 64/64 cases matched. Medians in milliseconds for a single lighting stage follow. These include parent copies, detection, selective shading, and resolve. The timings exclude geometry, transport and composition into a headset.

| Change | Full | Partial | Median speed ratio |
| --- | ---: | ---: | ---: |
| None | 1.804 | 0.478 | 3.74 |
| Crossing actor | 1.931 | 0.948 | 1.98 |
| Crossing plus edits | 1.961 | 0.994 | 1.86 |
| Distant edits | 1.877 | 1.018 | 1.78 |
| 221 scattered changes | 1.891 | 2.317 | 0.82 |
| Fast crossing | 1.997 | 1.358 | 1.45 |
| Full surface | 1.913 | 2.321 | 0.82 |
| Direction only | 1.898 | 0.578 | 3.29 |

Two 3036-square captures had no matching incident-light file. Using their available light inputs gave another 14/14 exact cases, 1.43× for crossing, 0.68× for scattered changes. GPU detection took around 0.10 ms and 0.25 ms respectively at the two sizes. One early 24-pixel expansion experiment missed a one-code-value color difference in a single pixel. A 64-pixel expansion and a 32-pixel shading halo passed the recordings. Those margins still cannot bound a shader lookup that can read across the screen.


## Did the animation trials give us enough reuse?

[SiblingAudit](../tests/SiblingAudit.h) tested four live pans at 60%, 80 Hz and 1821 square. A repeated scene means the same captured world is available, even though the new pose and the camera can differ. Count the actual cases in which the camera still matches. Never change the view to increase the hit rate.

* The GPU worker issued 4,324 stereo pairs. 1,219 repeated the scene. 617, or **14.27% of all pairs**, naturally had the same view as their parent.
* Sampling every seventh scene gave 137 paired comparisons. Of these, 99 were natural and 38 were deliberate fixed-eye controls. The controls demonstrate what happens at one camera and do not count as opportunities in gameplay.
* In natural samples, the median area touched by a tile neighborhood around the changed inputs after recovery was 4.12% of the picture, p95 13.03%. All differences in the checked images fell within that expansion. Only 64 pairs additionally had a changed pose, changed native inputs and identical supporting state. Quality gates can only reduce the available reuse.
* These counters are gathered with direct lighting forced for validation. Use them only to establish eligibility under these test conditions.

Use [SiblingTiming](../tools/SiblingTiming.py) to distinguish natural, forced, unavailable and incomplete samples, with paired ownership and light checks. Leave the camera control arm out of speed comparisons.

## Remote reads matter

A small local change can affect distant output through a rejected depth probe. The more conservative `--sparse-recover` trial performs complete recovery and includes every potentially affected residual tile. For a crossing actor, the median went from 1.902 to 2.432 ms. Over a million extra pixels were marked in these tests. Reject this route.

A separate `--sparse-taps` trial records which distant bins the shader actually probes. The parent must collect its dependencies before knowing whether a matching follow-up frame will arrive. Compare both full parent and follow-up outputs against the original shader, including the changes in the dependency traces. The table charges the parent overhead once per two renders of a single eye. It excludes every non-lighting stage. All 78 cases passed the color, depth and trace gates. Values below are medians across the eight incident-light images at 1821 square.

| Change | Full first (ms) | Traced first (ms) | Full follow-up (ms) | Partial follow-up (ms) | Combined speed ratio |
| --- | ---: | ---: | ---: | ---: | ---: |
| None | 1.843 | 2.154 | 1.844 | 0.535 | 1.370 |
| Crossing actor | 1.821 | 2.122 | 1.897 | 1.216 | 1.096 |
| Crossing and edits | 1.832 | 2.137 | 1.909 | 1.373 | 1.064 |
| Fast crossing | 1.845 | 2.133 | 1.940 | 1.487 | 1.024 |
| Scattered edits | 1.830 | 2.130 | 1.837 | 1.846 | 0.926 |
| Entire surface | 1.843 | 2.140 | 1.847 | 2.890 | 0.733 |

In a simple cost model each processed view either pays 0.301 ms to record dependencies or saves 0.681 ms as a matched crossing update. The break-even match fraction is 0.301 / (0.301 + 0.681), about 31%. Even the unchanged case would need about 19%. The observed 14% does not meet either threshold. The measurements come from different scenes, so this model is limited to planning future experiments.

Do not enable this technique globally. A viable future application needs to know at preparation time that a follow-up will actually use the same eye, camera, pose family and original lighting, and must preserve the correct displayed head pose. An alternative is a lower-cost way to identify dependencies without adding work on the first picture.

## Reproducing the partial-lighting comparisons

Use the standalone `SparseLightCost` target in a compatible private recording directory. It uses no live game inputs or player build settings. Use the storage preflight in [RecordingStorage](RecordingStorage.md) and retain only numeric output.

```powershell
$env:GW2VR_COST_INCIDENT="1"
$env:GW2VR_SPARSE_STRESS="1"
$env:GW2VR_SPARSE_GUARD="64"
$env:GW2VR_SPARSE_HALO="32"
& $program --gpu --sparse-auto 18 0
& $program --gpu --sparse-recover 18 0
& $program --gpu --sparse-taps 20 0
```

Remove the incident flag for captures with no matching incident record. Do not combine with a forced scaling, history or different camera. The experiments are offline only. A nonzero comparison count disqualifies that change even if timing improved.

## How much can the second lighting pass save?

The first lighting pass leaves a D16 completion mask. The general
program revisits only unfinished pixels. The offline `SparseLightCost`
target has three additional experiments on those pixels. All use the
two real programs and the same recorded eye inputs. Use
`GW2VR_COST_COMBINED=1` and `GW2VR_COST_INCIDENT=1` on an incident-lit
capture with matching directions, depth, material and history.

* `--gpu --omit-matched 20 0 7` deliberately omits lighting on deferred
  pixels that matched the game view and can use the independent field.
  `--omit-all` is the corresponding upper bound across deferred classes.
  Both produce incorrect images by design. They require a real color
  change entirely inside the newly completed pixels.
* `--gpu --fine-gain 20 0 7` runs the first 4×4 level of the existing
  light estimator early for qualified pixels. When that is sufficient
  it writes the exact result. Everything else can still defer. Every
  RGBA value, D32 value and winning surface must match. The only allowed
  difference is earlier completion. Replace 7 with the second pose
  available in that recording.

On eight 1,821-square eyes the first bound retired 1,447,555 of the
1,880,999 deferred pixels and changed 1,447,455 colors. Median saving
was 0.679 ms per eye. The exact version retired 808,161 with zero
color, depth or owner differences. It saved 0.278 ms in the second
pass but cost 0.320 ms in the first. The median of paired total
differences was **0.035 ms slower**. That result rules out shipping
this split. These are path 230 captures without pose tags.

An earlier compact residual queue (`--residual-pack`) also kept colors
and depths on four views. Total speed ratios were 1.044, 0.965, 0.919
and 0.929 despite packing and scatter each taking about 0.05–0.06 ms.
The denser dispatch did not reliably shade the remaining work faster.
The player continues to use the original completion and residual passes.

## Fine material reads

With the combined lighting path enabled, use `--gpu --detail-off 16 0 8`
on a compatible saved pair of poses. This is a deliberately destructive
measurement of the material term in both passes. On two 3,036-square
views (path 228, eight-tap filter) it saved 0.175 and 0.154 ms per eye.
It changed 2,203,599 and 2,300,516 pixels respectively, including more
than half a million on each view by more than one color code. The worst
error was 100 codes. Two 1,821-square views with incident lights (path
230) saved about 0.10–0.11 ms each. These are isolated GPU timings.

With `--detail-unroll`, unrolling the two iterations left mixed timings
and changed 10 and 15 pixels by one code on those large eyes. Adding a
branch at zero weight (`--detail-zero`) reproduced all outputs on six
views, but cost another 0.189 and 0.199 ms on the large ones and 0.097
and 0.078 ms on the two lit views. The two cheaper control views were
within 0.006 ms. Neither change goes into the player. Both exact trials
reject any color difference. All three check alpha, completion, depth,
owners and repeatability separately.
