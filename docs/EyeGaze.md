# Eye tracking and the cost of fine detail

[Steam Frame input](https://partner.steamgames.com/doc/steamhardware/steamframe/input)
lists `XR_EXT_eye_gaze_interaction`. SteamVR [asks about sharing
gaze](https://store.steampowered.com/news/app/250820/view/683019904491719692)
with PC applications. SteamVR offered the gaze extension in 14 recorded
PC startup enumerations. None offered the FB or META foveation extensions
listed on the [custom engine page](https://partner.steamgames.com/doc/steamhardware/steamframe/engines/custom).
These counts say nothing about permission, tracking or precision.
Streaming can prioritise the part of the encoded picture someone looks
at. Reducing work in this mod would require changing what happens on
the D3D11 device that builds the stereo views before streaming.

## A repeatable test without anyone's gaze

The `SparseLightCost` tool can compare the existing shader with two trial
programs on a saved scene. No real eye data, new OpenXR actions or
changes to SteamVR. The programs contain the same camera, material,
depth, history and silhouette logic as the reference. Both run the same
alternating order and receive the same sequence of artificial directions.

Set `GW2VR_COST_INCIDENT=1` and `GW2VR_COST_FLOW=1`. In a recording
directory with matching incident inputs, run `SparseLightCost --gpu
--compare 16 0` with each value of `GW2VR_COST_GAZE` below. Reverse order
and run with 14 repeats to check an invalid final sample. Use the same
shader cache on the data drive for each. `GW2VR_COST_DISC` gives the
radius in degrees, default 25. This is a test parameter, not a measured
tolerance or an eye tracker specification.

* **ceiling** skips both fine texture corrections entirely outside the
  protected region. It establishes the opportunity in just those lookups
  and deliberately risks visible colour error.
* **inner** stops after the first four gathers only on a matched,
  fully owned surface, away from silhouettes and the source border,
  when all sixteen inner depth comparisons agree. The material at the
  centre, outer safety checks, geometry, depth, lighting estimates and
  reference shaders remain intact.

These are medians for two lighting calls using the same recorded eye at
1821 square, in milliseconds. Both calls were timed as a sum within each
repetition. The table shows time saved in the 16-repeat and 14-repeat
runs. A negative number indicates slower shading. The simulated ray
moves between the centre, upper right, left and lower part of the eye,
periodically becoming invalid.

| Recording | Ceiling | Inner |
|---|---:|---:|
| Grass 1 | +0.203 / +0.213 | −0.446 / −0.477 |
| Grass 2 | +0.246 / +0.141 | −0.437 / −0.422 |
| Grass 3 | −0.020 / +0.029 | −0.180 / −0.192 |
| Grass 4 | +0.108 / +0.100 | −0.362 / −0.358 |

The first and final comparison in each run checked colour under the
protected disc, alpha and full depth. All those checks matched, including
whole-image equality after the invalid sample in the 14-repeat run.
On the first view, skipping both corrections changed more than 104,000
pixels by over four code values in at least one channel. The inner
variant changed 341 by that much. The third view had no colour changes.
An older gate recording lacked matching incident inputs and was rejected.
The experiment measures a particular lighting pass. It cannot predict
headset frame rate or what a viewer notices in peripheral vision.

Set `GW2VR_COST_GAZE_VERIFY=1` with either path for a separate verification
run. This reads both lighting calls at every step, including warm-up,
and suppresses timing rows. Four scenes × two paths × 16 directions
(14 repeats plus warm-up) × two calls gave 256 comparisons. All
186,080,384 protected pixel comparisons matched. Depth and alpha matched
everywhere, including all invalid-sample fallbacks. Across those directions,
the worst single call changed 105,178 peripheral pixels by more than four
codes for ceiling and 343 for inner. These are repeated comparisons on
saved data. They do not measure the location error of a real eye tracker.

## How much more work could be avoided?

`GW2VR_COST_GAZE=bound` estimates the headroom for this specific shader.
It discards the entire lighting calculation outside the protected disc.
There is no substitute lighting and those pictures cannot be shown to a
player. Both geometry passes still run as usual in the game. The offline
tool measures only shading of the two already-rendered inputs.

With the same 25° disc, two balanced orders of 22 and 30 repeats saved
the following median time across the two calls. The workstation also
had video decoding active, so these are indicative. The timing includes
invalid gaze samples that return to full lighting.

| Recording | Saved, reverse order (ms) | Saved, forward order (ms) |
|---|---:|---:|
| Grass 1 | 2.778 | 2.596 |
| Grass 2 | 2.522 | 2.619 |
| Grass 3 | 1.031 | 1.076 |
| Grass 4 | 1.771 | 1.839 |

All 128 separate verification calls retained depth, alpha and protected
colour. On the first exposure of Grass 1, 2,978,394 pixels outside
the disc differed by more than four codes. An actual implementation
must pay for a lower-rate shading solution and reconstruct those pixels.
These results neither bound other rendering stages nor predict a gain
in headset frame rate.

## Decision and next steps

### Archived 3036-square views

Two older views had no matching incident data. Run them with
`GW2VR_COST_INCIDENT` unset, leaving continuous flow on. The measurements
still cover two calls on one recorded eye, with 14 and 30 repetitions
in opposite program orders. They cannot tell us the cost of live lamps.

| View | Skip exterior lighting | Skip both corrections | Inner correction |
|---|---:|---:|---:|
| Gate 0 | 2.029 / 2.256 | 0.278 / 0.162 | −0.242 / −0.252 |
| Gate 8 | 2.253 / 2.185 | 0.240 / 0.176 | −0.260 / −0.316 |

The three columns give median milliseconds saved across two calls.
In 64 separate verification comparisons per route, all 129,306,608
protected comparisons per route agreed. Alpha and depth matched. At
worst the number of pixels off by over four codes was 8,348,176 for the
first route, 76,915 for the second and 4,470 for the last. A simple
scaling of the smaller timing by the number of pixels is unreliable.

Keep these experiments offline. The additional tests and loop divergence cost
more time than the saved reads in this implementation. A larger experiment
would need to reduce the area of the expensive shading passes themselves.
Protect depth and geometry edges, prevent reduced-rate pixels from entering
persistent full-rate history, and compare the resulting temporal stability
in both eyes before considering any player option.

Do not rely on a headset name or the presence of an extension. For a future
opt-in experiment, query capabilities and require an active tracked pose
before using it. Keep fallback rendering available at any time. The
[OpenXR gaze specification](https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html#XR_EXT_eye_gaze_interaction)
describes the action and sample timestamp. A gaze action would have to
share the session's [one attachment](https://registry.khronos.org/OpenXR/specs/1.1/man/html/xrAttachSessionActionSets.html)
with keyboard placement. The default path should request no new data.
Only aggregate timing and validity would be useful for development.
