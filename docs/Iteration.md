# GW2VR performance development

Use a short local check first, then a repeatable saved eye, then the game.
One person owns the game and the GPU. Other contributors can inspect code,
review the plan and rerun measurements from completed folders, without
competing for GPU time. Do not check in captures, setup paths or raw logs.

| Question | Tool | What it actually measures |
| --- | --- | --- |
| Did pacing, test sizing, recovery or analysis break? | `Bench.py check` | C++ tests, Python tests and JUnit inventory |
| Will these switches and displays be used? | `Bench.py plan` | Exact conditions, ordering, planned duration and trace budget, no writes |
| Did my shader change the same pixels? | `Bench.py replay` | Matching archived inputs and hashes for the first and final results on the same adapter |
| Did new worlds really reach the eyes more often? | `Bench.py arm`, `run`, `finish` | An explicitly authorized, finite run in the real game with a simulated OpenXR display |
| Where is the tradeoff? | `Bench.py report --motion` | First submission time, repeated worlds, display misses, angular coverage and measured workload for each condition |
| Will it feel better to a player? | [Headset playtest](Playtest5126.md) | Real compositor, hardware, movement, crowds and controls. Still required before accepting a change |

## Workstation

The build and replay commands need 64-bit Windows, a local MSVC/Ninja
Release build with testing enabled, CMake, Git, Python 3.10+ and the project's
normal dependencies. Plan, comparison and Python unit tests use only the
standard library. Run commands from the checkout. Use an **existing** shared
`GW2VR` data root on a separate drive and a single lab below it. This example
assumes the guarded lab uses D and the spillover drive is F. The lab checks
the system, working and spillover drives. It never prunes files. See also
[recording storage](RecordingStorage.md).

In an x64 developer shell, once per checkout, set up a Ninja Release tree.
Reuse it. Keep the player packaging tree separate with testing disabled.

```powershell
$root = 'D:\GW2VR'
$lab = Join-Path $root 'DevLab'
$env:TEMP = $env:TMP = Join-Path $lab 'tmp'
$env:GW2VR_SHADER_CACHE = Join-Path $lab 'shader-cache'
New-Item -ItemType Directory -Force -Path $env:TEMP,$env:GW2VR_SHADER_CACHE | Out-Null
cmake -S . -B "$lab\build" -G Ninja -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release "-DGW2VR_CAPTURE_ROOT:PATH=$root"
python -B tools/Bench.py check --lab $lab --host
```

The check loads the x64 build environment from CMake's compiler. It verifies
the compiler tree, source, expected CTest names and actual runs, and the
Python tests. `--host` also seals the test DLL, CMake cache, revision, and
tracked and untracked work in source directories. Explicit `--checked`
staging requires that exact receipt. Plain staging rebuilds and checks first.
A changed worktree, changed binary or changed configuration invalidates the
receipt. Keep private files and scratch directories outside the checkout.

Create a private `bench.local.json` **in the lab**. Use forward slashes in the
JSON. The live paths are existing absolute paths. The rollback directory
is separate from the game and the capture root. The pin is the SHA-256
of the installed, known-good headset DLL, verified against its player
package. Do not copy a hash from an unknown installed DLL. The game needs
to have run with this add-on to create its preferences and log.

```json
{
  "addon": "<game directory>/addons/GW2VR",
  "playerSha256": "<verified 64 hexadecimal digits>",
  "graphics": "<roaming app data>/Guild Wars 2/GFXSettings.Gw2-64.exe.xml",
  "rollback": "<private rollback folder>",
  "corpus": [
    {"id":"field", "kind":"incident", "path":"<saved series relative to data root>", "poses":[0,7]},
    {"id":"gate", "kind":"lighting", "path":"<saved series relative to data root>", "poses":[0,8]},
    {"id":"water", "kind":"optics", "path":"<saved pair relative to data root>", "poses":[0]}
  ]
}
```

The optional corpus is needed only for replay. Use your own qualified
records. No game images are distributed with the repository.

## Saved pictures

```powershell
python -B tools/Bench.py replay --lab $lab --record lighting-before
# Edit the shader, rerun and retain both results.
python -B tools/Bench.py replay --lab $lab --baseline lighting-before --record lighting-after
python -B tools/Bench.py replay --lab $lab --fixture gate --side 2125
```

The command rebuilds `LightingCost`, clears inherited experimental controls
for the child, checks storage and runs locally. There is no image dump.
Each fixture uses `eyes.tsv`, `camera.tsv` and the attachments listed in
`BenchReplay.py`. The program hashes the selected attachments before and
after, records device and driver, verifies the sequence of GPU timestamps
and records output fingerprints on the first warm-up draw and after timing.
One further warm-up and all measured draws run without hash readback.
The two fingerprints are each compared to the corresponding draw of the
reference. They can differ from each other. Record a fresh baseline if
your saved reference predates this check. It rejects missing input,
changed fixtures, unlike devices, skipped rows, unsupported scales and
changed output. Use `--record` to preserve the summary of changed output for
investigation. One optional `--baseline` compares against a named local run.
Use 4–30 measured repeats after two warmups. Inspect the median and median
absolute deviation. A single timing change is a lead to investigate.

* Lighting replays reference lighting and two repeated eye calls on **one
  stored eye**. Most older full-size captures lack recorded incident inputs.
  Having a lamp history file alone does not replay the lamps.
* Incident uses recorded lighting including available lamp, normal, history
  and direction inputs. Keep the original dimensions.
* Optics checks separation and two resolves of the same eye. Only color
  is comparable. It does not reconstruct world geometry.
* Resampling plain lighting is a cost probe only. A hash match covers the
  captured view, pass and sampled draws. It cannot certify unseen surfaces,
  stereo alignment, moving characters or every pixel of a complete frame.

## Comparing two committed players

Use `--player COMMIT` on `check` and `arm` for a small, shared timing
probe instead of the full diagnostic host. The comparison supports reviewed
ancestors of this checkout starting with `8c3c501`. Read the changes before
building an unfamiliar revision. The two commands below build the .25 and
.26 renderers with a common simulated clock. They leave the working tree
alone. The lab needs room for one private build per commit.

```powershell
python -B tools/Bench.py check --lab $lab --player 8c3c501
python -B tools/Bench.py check --lab $lab --player 1851bc7
```

In the live workflow below, add `--player 8c3c501 --checked` to the first
arm, finish and verify the restore, then repeat with a new ID and
`--player 1851bc7 --checked`. Use the same map, hardware, settings, game
source size and views, then reverse the launch order. Each A and B in
one launch repeats the **same** revision. Use `--variant same`.

The builder exports tracked source to the data drive, links the simulated
display instead of the loader, disables the distribution client, adds
a guarded start and suppresses settings writes. It reads the submitted
pair and scene clocks at the same places in each revision. No trace from
the larger host, extra material timing, experimental renderer switches,
media capture or older installer is needed. The two test DLLs are private,
instrumented builds. They cannot establish physical streaming cost,
input feel, image equality or a GPU comparison on another computer.
An unsupported source layout, changed comparison probe or failed source
check stops the comparison. Never put these binaries into a release.

The player table reports unique new worlds per second and fresh pairs
separately. The gap and age columns are milliseconds. The 100 ms column
counts long holds. The slow and high columns give the percentage of
submissions under any backoff and the strongest backoff respectively.
The last columns split world delivery into the stationary and moving
parts of the requested motion. A normal display clock and a one-slot
clock are different experiments. The report rejects mismatched clocks,
source dimensions, motion and test probes.
Rows flagged for loss of focus or reversed scene order are diagnostic only.

## Live trials and restoration

Plan and authorize the location, foreground use, resolutions and duration
with the workstation owner. Leave the chosen character in a safe area.
The person operating the workstation starts and closes the game. The runner
only issues bounded, expiring measurement requests to the simulator. Never
use this build for normal gameplay. Running it does not require wearing a
headset. Leave graphics, headset runtime and power settings alone.

```powershell
$map = 1043  # Replace with the map where the selected character is parked.
python -B tools/Bench.py plan --map $map --suite range
python -B tools/Bench.py arm --lab $lab control-a --map $map --suite range
# Launch as usual within 180 seconds. Enter the world with the selected character.
python -B tools/Bench.py run --lab $lab --restore-on-exit 180
# A read-only check is available in another shell.
python -B tools/Bench.py status --lab $lab
```

Close the game normally after the last measurement. With the exit wait
specified the runner will restore the player after the process exits, score
the captures and write local `score.json`. Without the wait, run
`python -B tools/Bench.py finish --lab $lab` with the game closed.
Do not force the process to exit.

**Recovery comes first.** After any interrupted test, check for an active
trial before launching the game. When in doubt close the game normally and
run `python -B tools/Bench.py finish --lab $lab --partial`. This saves the
incomplete folder and skips scoring. There is no background service to
restore after a workstation reboot. An active receipt in the lab and a
notice beside the test DLL identify a pending restore. Do not edit them or
refresh the player pin. A manual update or a DLL from an unknown build
will stop the swap instead of overwriting it. The runner verifies the
original player, backs up changed preferences, restores the saved copies
and checks storage before evaluating performance. A changed graphics file
makes a comparison inconclusive.

## Comparing changes

Default controls use the production scheduling choices mirrored in the
instrumented host. `same` runs identical code in both arms to expose ordinary
variation. `one` shortens capture lead, `slots` tests a different slowdown
calculation, and `both` enables both changes. These are test switches.
`--strict` models a display with one outstanding slot. It does not run the
real headset compositor or the streaming encoder.

The `desktop30`, `desktop60` and `flush` comparisons isolate the cost of
competition with the desktop queue. They can affect game input and source
rate. Use these controls for stationary diagnosis only. The first requests
30 ms between desktop pictures, the second requests a 60 Hz interval with
at most 4 ms of waiting, and the third flushes without a delay. Only the B
arm enables the control, from seconds 6 to 27. The normal 4–29 s table
retains both transitions. A result for the steady 8–26 s interval should
always identify that shorter interval. The runner checks the source stamps
inside and outside the interval and never recommends a desktop limit.

* `quick` uses two 60% measurements. `scale` checks 60%, 70% and 100%
  on the same simulated 90 Hz display. `range` tests different aspect ratios,
  lens angles, IPDs and refresh rates. `refresh` keeps 60% and changes the clock.
* Each launch runs at most six 30-second measurements. The same camera and
  display settings apply to both sides of each pair. Use `--repeat` for
  ABBA in one view or do a separate reverse pass with `--reverse`.
  Never combine two revisions as if one were a within-binary comparison.
* A `--view` takes a profile name, Hz and percent separated by colons.
  Use up to three different views. Supported clocks are 60, 72, 80, 90, 100,
  120 and 144 Hz. Supported test scales are 50 to 100% in steps of five.
  The frame lens uses a measured configuration. Compact and tall are
  synthetic stress cases. No claim about a specific headset or GPU follows.
* Both arms include a private desk turn. The basic head motion covers a
  circle and continuous sweep. `--glance` uses three peak yaw velocities
  with starts and stops. The runner verifies measured velocity against the
  request. The subject stays stationary. These checks do not test physical
  mouse input or movement through a streaming map.

```powershell
python -B tools/Bench.py plan --map $map --variant one --view frame:90:100 --glance --repeat
python -B tools/Bench.py report "$lab\first-run" "$lab\reverse-run" --motion
python -B tools/Bench.py report "$lab\first-run" --json
```

Read results as follows.

* **Game** measures the source queue, **XR** counts submissions and
  **pairs** counts fresh stereo pictures. **Scenes** counts distinct game
  worlds that reached display submission. Repainting a held scene is not a
  new world. The common interval is seconds 4 through 29, excluding 29.
* **First** and **p95** time capture start to the first submission using that
  world. They omit scanout, network and headset presentation. **Hold99** is
  the 99th percentile of gaps between new worlds. **Slow** is the share of
  display time at the strongest backoff. **GPU late** is the fraction of
  timed display jobs ending after the simulator's predicted display instant.
  It requires calibrated GPU and CPU clocks and is distinct from display
  slots missed by the host. **Rays** estimates angular coverage lost before
  any repair. A lost ray is not proof of a black final pixel.
* A diagnostic table can reveal a promising difference even when the
  decision is inconclusive. The check rejects unmatched settings and
  corrupted measurements and retains bad seconds in the totals. A change
  must clear a measured spread and preserve coverage, timing and response.
  Reversing test order, repeating controls, checking images and trying a real
  headset are distinct gates. These engineering limits are not statistical
  confidence intervals. **REVIEW** is an invitation to look more closely.
  It never publishes a binary.
