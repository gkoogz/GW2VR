"""On-demand GW2VR development checks. Never launches the game, moves input or changes a driver."""
import argparse
from pathlib import Path
import subprocess
import sys
import time

from BenchLab import Lab, exclusive, write_json
from BenchPlan import design, describe, SUITES, VARIANTS, STAGE_TESTS
from BenchReport import decide, summarize, table
from BenchRun import ACTIVE, Trial


def parse(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command",required=True)
    for name, help_text in (
            ("plan","Preview the exact conditions without writing files"),
            ("check","Build and run the small offline C++ and Python suite"),
            ("replay","Build the lighting replay, measure known local pictures and check their output"),
            ("windows","Replay completed late window studies without launching the game"),
            ("arm","Check and stage one pinned player-to-simulator swap with GW2 closed"),
            ("run","Run the remaining takes in the current manual game launch"),
            ("status","Show progress without issuing any request"),
            ("finish","Restore the player, check storage and score a closed session"),
            ("report","Recheck the raw evidence and compare compatible trials")):
        cmd = sub.add_parser(name,help=help_text,description=help_text)
        if name not in ("report","plan"):
            cmd.add_argument("--lab",required=True,type=Path,help="Private lab containing the build subfolder")
        if name in ("arm","plan"):
            cmd.add_argument("--map",dest="target",type=int,required=True)
            cmd.add_argument("--variant",choices=VARIANTS,default="same",help="B arm, default A/A")
            mode=cmd.add_mutually_exclusive_group()
            mode.add_argument("--suite",choices=SUITES,default="quick")
            mode.add_argument("--view",action="append",help="Explicit rig:Hz:percent (repeat up to three)")
            cmd.add_argument("--strict",action="store_true",help="One-slot display stress model")
            cmd.add_argument("--repeat",action="store_true",help="Single view ABBA confirmation")
            cmd.add_argument("--reverse",action="store_true",help="Reverse each pair")
            cmd.add_argument("--orbit",action="store_true")
            cmd.add_argument("--glance",action="store_true",help="Look and stop at three calibrated speeds")
        if name=="windows":
            cmd.add_argument("names",nargs="+",help="Closed window study ID in the lab")
            cmd.add_argument("--samples",action="store_true",help="Include per-sample transform demand and draw counts")
        if name in ("check","arm","replay","windows"):
            cmd.add_argument("--jobs",type=int,default=3)
        if name in ("check","arm","plan"):
            cmd.add_argument("--player",metavar="COMMIT",help="Run the minimal comparison on a trusted player revision")
        if name=="replay":
            cmd.add_argument("--record",help="Save these local measurements with a new ID")
            cmd.add_argument("--baseline",help="Compare with the saved ID and reject output changes")
            cmd.add_argument("--samples",type=int,default=8,help="4 to 30 traces per view after warmup")
            cmd.add_argument("--fixture",action="append",help="Restrict to these local fixture names")
            cmd.add_argument("--side",type=int,help="Resample plain lighting for cost only")
        if name=="check":
            cmd.add_argument("--host",action="store_true",help="Include simulator and seal a local build receipt")
        if name=="arm":
            cmd.add_argument("name",help="Fresh ID for the private trial")
            cmd.add_argument("--checked",action="store_true",
                             help="Require unchanged sources and the last verified --host build")
        if name=="run":
            cmd.add_argument("--timeout",type=int,default=450)
            cmd.add_argument("--restore-on-exit",type=int,default=0,metavar="SECONDS",
                             help="Wait up to this long for a normal game exit, then restore and score")
        if name=="finish":
            cmd.add_argument("--partial",action="store_true",help="Recover player and preserve incomplete data")
        if name=="report":
            cmd.add_argument("directory",nargs="+",type=Path)
            cmd.add_argument("--json",action="store_true",help="Machine-readable data to stdout")
            cmd.add_argument("--motion",action="store_true",help="Break out still periods and turns")
    return parser.parse_args(argv)


def main(argv):
    args = parse(argv)
    cmd = args.command
    if cmd in ("plan","arm"):
        plan = design(args.target,args.variant,args.suite,args.view,repeat=args.repeat,
                      reverse=args.reverse,strict=args.strict,orbit=args.orbit,glance=args.glance,
                      player=bool(args.player))
        describe(plan)
        if cmd=="plan":
            return
    if cmd=="report":
        from BenchLab import load_json
        if load_json(args.directory[0]/"Run.json").get("trial",{}).get("variant")=="windowstudy":
            if len(args.directory)!=1:
                raise ValueError("Inspect one window study at a time")
            from BenchEvidence import diagnostic
            print("Shape observation only",diagnostic(args.directory[0])[2])
            return
        if load_json(args.directory[0]/"Run.json").get("trial",{}).get("variant") in STAGE_TESTS:
            if len(args.directory)!=1:
                raise ValueError("Review each diagnostic exposure separately")
            from BenchStages import score
            import json
            print(json.dumps(score(args.directory[0]),indent=2,allow_nan=False))
            return
        if load_json(args.directory[0]/"Run.json").get("trial",{}).get("variant")=="tdcheck":
            if len(args.directory)!=1:
                raise ValueError("Inspect one stereo ownership run at a time")
            import json
            print(json.dumps(summarize(args.directory[0]),indent=2,allow_nan=False))
            return
        if load_json(args.directory[0]/"Run.json").get("trial",{}).get("variant")=="hudproof":
            if len(args.directory)!=1:
                raise ValueError("HUD verification covers one closed run")
            from BenchHudProof import score
            import json
            print(json.dumps(score(args.directory[0]),indent=2,allow_nan=False))
            return
        if load_json(args.directory[0]/"Run.json").get("playerProbe"):
            from BenchPlayerScore import show, score
            if args.json:
                import json
                print(json.dumps({"runs":[score(d) for d in args.directory]},indent=2,allow_nan=False))
            else:
                show(args.directory)
            return
        runs = [summarize(p) for p in args.directory]
        if args.json:
            import json
            print(json.dumps(dict(runs=runs,comparison=decide(runs)),indent=2,allow_nan=False))
        else:
            table(runs,motion=args.motion)
        return
    lab = Lab(args.lab)
    if getattr(args,"player",None):
        from BenchPlayer import PlayerLab
        lab = PlayerLab(lab,args.player)
    if cmd=="status":
        if not (lab.lab/ACTIVE).exists():
            print("No active trial in this lab.")
        else:
            Trial(lab).drive(inspect_only=True)
        return
    with exclusive(lab.root):
        if (lab.lab/ACTIVE).exists() and cmd not in ("run","finish"):
            raise ValueError("Unfinished trial. Use status, run or finish before doing more work")
        command(lab, args, plan if cmd=="arm" else None)


def command(lab, args, plan):
    cmd=args.command
    if cmd=="windows":
        from BenchWindows import replay
        replay(lab, args)
        return
    if cmd=="replay":
        from BenchReplay import replay
        replay(lab, args)
        return
    if cmd=="check":
        lab.check(host=args.host or bool(args.player),jobs=args.jobs)
        return
    trial = Trial(lab)
    if cmd=="arm":
        if not args.checked:
            lab.check(host=True,jobs=args.jobs)
        trial.arm(args.name,plan)
        return
    if cmd=="run":
        if not 0 <= args.restore_on_exit <= 600:
            raise ValueError("Use 0 to 600 seconds for normal exit")
        trial.drive(args.timeout)
        if not args.restore_on_exit:
            return
        trial.await_exit(args.restore_on_exit)
    if cmd in ("run","finish"):
        directory = trial.finish(partial=cmd=="finish" and args.partial)
        if directory:
            from BenchLab import load_json
            if load_json(directory/"Run.json").get("trial",{}).get("variant")=="windowstudy":
                from BenchEvidence import diagnostic
                print("Shape observation only",diagnostic(directory)[2])
                return
            if load_json(directory/"Run.json").get("trial",{}).get("variant") in STAGE_TESTS:
                import json
                from BenchStages import score
                result = score(directory)
                write_json(directory/"stage-observation.json",result)
                print(json.dumps(result,indent=2,allow_nan=False))
                return
            if load_json(directory/"Run.json").get("trial",{}).get("variant")=="hudproof":
                import json
                from BenchHudProof import score
                result = score(directory)
                write_json(directory/"hud-proof.json",result)
                print(json.dumps(result,indent=2,allow_nan=False))
                return
            if load_json(directory/"Run.json").get("playerProbe"):
                from BenchPlayerScore import show
                show([directory])
                return
            run = summarize(directory)
            if run["variant"]=="tdcheck":
                write_json(directory/"stereo-ownership.json",run)
                print("Stereo ownership passed for",len(run["ownership"]),"images. No speed score.")
                return
            write_json(directory/"score.json",dict(runs=[run],comparison=decide([run])))
            table([run])


if __name__ == "__main__":
    start = time.monotonic()
    try:
        main(sys.argv[1:])
    except (ValueError, KeyError, TypeError, OSError, subprocess.CalledProcessError) as exc:
        sys.exit(f"Stopped. {exc}\nIf a test host was staged, close GW2 and run finish --partial.")
    print(f"Elapsed {time.monotonic()-start:.2f} s", file=sys.stderr)
