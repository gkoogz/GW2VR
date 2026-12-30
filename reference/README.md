# GW2VR system reference · 1.0

**Purpose.** Protect the player's experience, identify where a problem originates and spend the next test on something that can change a decision. This is the engineering entry point for GW2VR. The document and the game have separate versions. [Day zero](DAY-ZERO.md) identifies the player, rig and unshipped laboratory work. [Constitution](CONSTITUTION.md) defines the evidence standard. [Updates](UPDATE.md) and [format](FORMAT.md) keep prior findings usable.

## Start in under one context window

1. Read [the question list](data/questions.psv) or search a symptom. For an unresolved result, record the exact missing measurement. For a bounded or rejected result, keep the applicability conditions and do not repeat the experiment unchanged.
2. Open one question, one matching interface and the single most relevant topic/claim. Follow the local [*letter] to the receipt, API or function. Each source key belongs to its page. The address OXR-07*c means source c on the clock page. An address with a slash selects one proposition.
3. Check the counter, clock, route, build and prerequisites before generalizing. An observation in a simulated runtime, a successful local fixture and a result on the physical headset require different evidence.
4. Preserve contradictory evidence. For a new experiment, supply a decision that changes, paired conditions, the actual counter and clock, acceptance and stopping rules, preflight permissions and a tested way back.

Use Python 3.10 or newer and a local Git checkout with the revisions in [edition.json](data/edition.json). The reader does not launch the game, build binaries, scan personal files or contact the network. Run from the repository root.

~~~text
python -B reference/tools/lookup.py "11 fps"
python -B reference/tools/lookup.py Q-002
python -B reference/tools/lookup.py IF-031
python -B reference/tools/lookup.py EXP-02/service
python -B reference/tools/lookup.py "OXR-07*c"
python -B reference/tools/lookup.py --impact Session.cpp:1729
python -B reference/tools/lookup.py --json D095
python -B reference/tools/lookup.py PATH
python -B reference/tools/lookup.py --questions --limit 20
python -B reference/tools/topology.py
~~~

## Paired surface

| Begin outside the installation | Cross the interface | Continue inside the delivered system |
|---|---|---|
| [Ordinary client, DX11 draws and culling](chapters/NAT.md) | [IF-001…014](data/interfaces.psv) | [Source](chapters/SRC.md) · [Capture](chapters/CAP.md) · [Transport](chapters/BUS.md) |
| [Windows, drivers, GPU, memory and desktop](chapters/OS.md) | IF-015…026 | [Eyes](chapters/EYE.md) · [Lighting](chapters/LIT.md) · [Effects](chapters/FX.md) · [History](chapters/HIST.md) |
| [OpenXR and headset](chapters/OXR.md) | IF-027…038 | [Session](chapters/XR.md) · [Depth](chapters/DEP.md) · [Timing](chapters/TIME.md) |
| [Processes, input, shell and external services](chapters/IO.md) | IF-039 onward | [Package](chapters/PKG.md) · [Startup](chapters/BOOT.md) · [Experience](chapters/USER.md) |
| [Hardware and operating envelope](chapters/ENV.md) | Follow each IF's factors | [Control](chapters/CTL.md) · [UI](chapters/HUD.md) · [Transitions](chapters/LIFE.md) |

Read the three foundation diagrams as dependency orders. [PATH, CLOCK and FEEDBACK](schematics/frames.psv) separate scene arrival, display opportunity and input feedback. An application frame is not a new source scene by definition. A diagram row can refer to work continuing across several later display intervals.

## Evidence and action

[Cases](chapters/CASE.md) · [Measurement methods](chapters/LAB.md) · [Experiments](chapters/EXP.md) · [Diagnosis](chapters/FAULT.md) · [Build and maintenance](chapters/OPS.md) · [Open designs](chapters/NEXT.md)

[Player receipt](data/identity.json) · [Scored evidence](events/baseline-timing.jsonl) · [Core sources](data/web.psv) · [Windows sources](data/web-io.psv) · [Hardware sources](data/web-env.psv)

Exact quotes and short function locators accompany the local edition. This source tree contains no raw player recordings. On the original evidence workstation, history.py accepts the authorized lab directory and rechecks the eight day-zero sessions without replaying the game. Missing files elsewhere are an observability limit. No code here should infer a device result from a generated document.

## Storage and publication

**50,000,000,000 bytes total.** Use economy.py source to check the partial tree on another checkout. Before publishing on an editorial workstation, bind ordinary existing directories using economy.py bind --output REPORT_DIRECTORY --scratch WORK_DIRECTORY, once. Register other retained document directories with retain. The private path file is ignored by Git. Check current and peak bytes with economy.py audit. Respect the shared working data ceiling and free-space reserve independently.
