"""Guarded GPU replay of existing local eye inputs. No game, desktop or media output."""
import csv
import hashlib
import io
import math
from pathlib import Path
import re
from statistics import median
import subprocess

from BenchLab import call, directory, fingerprint, load_json, plain, sha, write_json
from BenchPlan import MIB
from BenchRun import checked_id, host_info, now, require_closed

MODEL = "single-eye-2"
FIXTURE_FILES = {
    "optics": ("world.ppm", "before.ppm", "after.ppm", "depth.f32", "composed.ppm"),
    "lighting": ("clean.ppm", "depth.f32", "native.ppm", "native-depth.f32",
                 "reference.ppm", "reference-depth.f32"),
}
FIXTURE_FILES["incident"] = FIXTURE_FILES["lighting"] + ("incident.bin",)
OPTIONAL_FILES = {
    "optics": (),
    "lighting": ("refracted-depth.f32",),
    "incident": ("eye-directions.ppm", "reference-directions.ppm", "normal-bgra.bgra", "lights.bin"),
}
LIGHT = ["reference_gpu_ms","eye_gpu_ms","second_eye_gpu_ms"]
OPTICS = ["separation_gpu_ms","resolve_gpu_ms","repeat_resolve_gpu_ms"]
ADAPTER = r"^adapter ([a-f0-9]+:[a-f0-9]+ memory \d+ level [a-f0-9]+)$"
MAX_VIEWS = 20


def fixtures(root, items, selected, side):
    if side is not None and side not in range(512,3037):
        raise ValueError("Use 512 to 3036 for resampled lighting costs")
    if not isinstance(items,list) or not items:
        raise ValueError("Add a local corpus in bench.local.json")
    seen, enabled, count = set(), [], 0
    for item in items:
        key = checked_id(item["id"])
        if key in seen:
            raise ValueError("Duplicate fixture")
        seen.add(key)
        if selected and key not in selected:
            continue
        base, kind, poses = Path(item["path"]), item["kind"], item["poses"]
        if (base.is_absolute() or base.anchor or ".." in base.parts or not base.parts
                or any(":" in p for p in base.parts) or base.parts[0].lower()=="frame-audit"):
            raise ValueError("Use a relative directory of completed evidence")
        folder = directory(root/base)
        if not folder.is_relative_to(root) or kind not in FIXTURE_FILES:
            raise ValueError("Invalid fixture path or kind")
        if side and kind != "lighting":
            raise ValueError("Only resample lights without incident or optical attachments")
        if (not isinstance(poses,list) or not poses or any(type(p) is not int or not 0<=p<100 for p in poses)
                or len(set(poses))!=len(poses)):
            raise ValueError("Use distinct recorded pose indices 0 to 99")
        enabled.append((key,folder,kind,poses))
        count+=len(poses)
    if not 1<=count<=MAX_VIEWS or (selected and set(selected)-seen):
        raise ValueError("Choose 1 to 20 recorded views using known names")
    return enabled


def input_key(folder, kind, pose):
    """Fingerprint every required input and the presence and contents of optional attachments."""
    files = ["eyes.tsv","camera.tsv"]
    prefix = f"{pose:02}-0-"
    files.extend(prefix+k for k in FIXTURE_FILES[kind])
    files.extend(prefix+k for k in OPTIONAL_FILES[kind] if (folder/(prefix+k)).exists())
    h = hashlib.sha256()
    for name in files:
        h.update(name.encode()+b"\0")
        h.update(sha(plain(folder/name)).encode())
    return h.hexdigest()


def parse_result(out, err, kind, poses, count, side=None):
    reader = csv.DictReader(io.StringIO(out))
    columns = OPTICS if kind=="optics" else LIGHT
    if reader.fieldnames!=["pose","width","height","repeat",*columns]:
        raise ValueError("Unexpected replay columns")
    adapters = set(re.findall(ADAPTER,err,re.M))
    if len(adapters)!=1:
        raise ValueError("Missing or changing D3D adapter")
    hashes = re.findall(r"^(first|hash) pose (\d+) color ([a-f0-9]{16}) depth (none|[a-f0-9]{16})$",err,re.M)
    if [(h[0],int(h[1])) for h in hashes]!=[(tag,p) for p in poses for tag in ("first","hash")]:
        raise ValueError("Missing or out of sequence picture hash")
    if kind=="incident" and err.count("incident inputs, lamps ")!=len(poses):
        raise ValueError("No recorded lighting confirmation")
    rows = list(reader)
    if len(rows)!=count*len(poses):
        raise ValueError("Incorrect number of replay measurements")
    result = []
    for i,(_,at,color,depth) in enumerate(hashes[1::2]):
        _,_,first_color,first_depth = hashes[2*i]
        if any((d=="none")!=(kind=="optics") for d in (first_depth,depth)):
            raise ValueError("Depth verification does not match this pass")
        timing, size = [], None
        for j,row in enumerate(rows[i*count:(i+1)*count]):
            extent = [int(row[k]) for k in ("width","height")]
            if (int(row["pose"])!=int(at) or int(row["repeat"])!=j or None in row or
                    any(not 0<n<=4096 for n in extent) or (size and size!=extent)
                    or (side and [side,side]!=extent)):
                raise ValueError("Unexpected pose, size or order")
            size=extent
            measured = [float(row[k]) for k in columns]
            if any(not math.isfinite(x) or x<0 for x in measured) or sum(measured)<=0:
                raise ValueError("Invalid GPU duration")
            timing.append(measured)
        totals = [sum(x) for x in timing]
        result.append(dict(pose=int(at), size=size, color=color, depth=depth,
                           firstColor=first_color, firstDepth=first_depth,
                           ms=round(median(totals),4), mad=round(median(abs(t-median(totals)) for t in totals),4),
                           stages=list(map(median,zip(*timing))),raw=timing))
    return adapters.pop(), result


def compare(old, new):
    for k in ("model","adapter","system","samples","resample"):
        if old[k]!=new[k]:
            raise ValueError(f"Incompatible GPU replay {k}")
    if not old["results"] or len(old["results"])!=len(new["results"]):
        raise ValueError("Unlike saved views")
    findings=[]
    for a,b in zip(old["results"],new["results"]):
        if any(a[k]!=b[k] for k in ("key","kind","pose","inputSha256","size")):
            raise ValueError("Saved views, attachment bytes or sizes changed")
        change = [k for k in ("firstColor","firstDepth","color","depth") if a[k]!=b[k]]
        findings.append(dict(key=b["key"], pose=b["pose"], changed=change,
                             deltaMs=round(b["ms"]-a["ms"],4)))
    return findings


def run_fixture(lab, exe, fixture, samples, side):
    key,folder,kind,poses = fixture
    digests = [input_key(folder,kind,p) for p in poses]
    env={k:v for k,v in lab.env.items() if not k.upper().startswith("GW2VR_")}
    env.update(GW2VR_SHADER_CACHE=lab.env["GW2VR_SHADER_CACHE"],GW2VR_COST_HASH="1",GW2VR_COST_META="1")
    if kind in ("incident","optics"):
        env["GW2VR_COST_"+kind.upper()]="1"
    cmd=[exe,"--gpu"]
    if side:
        cmd.extend(["--scale",str(side),str(side)])
    cmd.extend(map(str,[samples,*poses]))
    proc=subprocess.run(cmd,cwd=folder,env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,
                        timeout=120,text=True,encoding="utf-8",errors="replace")
    if proc.returncode:
        raise ValueError(f"Offline {key} failed. {proc.stderr[-640:]}")
    gpu, readings = parse_result(proc.stdout,proc.stderr,kind,poses,samples,side)
    for r,hash_value in zip(readings,digests):
        if input_key(folder,kind,r["pose"])!=hash_value:
            raise ValueError("Fixture changed during measurement")
        r.update(inputSha256=hash_value,key=key,kind=kind)
    return gpu,readings


def replay(lab, args):
    if args.jobs not in range(1,17) or not 4<=args.samples<=30:
        raise ValueError("Use 1 to 16 build jobs and 4 to 30 timing samples")
    if any(lab.audit.iterdir()):
        raise ValueError("Close and restore any live run first")
    require_closed()
    corpus=load_json(plain(lab.lab/"bench.local.json"))["corpus"]
    cases=fixtures(lab.root,corpus,args.fixture,args.side)
    def record(key):
        return lab.lab/("eye-"+checked_id(key)+".json")
    target = record(args.record) if args.record else None
    if target and target.exists():
        raise ValueError("Keep earlier results. Choose an unused record ID")
    control = load_json(plain(record(args.baseline))) if args.baseline else None
    cfg, env = lab.cache(), lab.dev_env()
    lab.storage(512*MIB,inspect=False)
    before = fingerprint()
    call([cfg["CMAKE_COMMAND"],"--build",lab.build,"-j",str(args.jobs),"--target",
          "LightingCost","CaptureStorageTests"],env,lab.lab/"bench-replay.log")
    if before!=fingerprint():
        raise ValueError("Source changed during build")
    exe = plain(lab.build/"LightingCost.exe")
    result = dict(model=MODEL,build=before,exeSha256=sha(exe),system=host_info(),
                  samples=args.samples,resample=args.side,started=now(),results=[])
    lab.storage(64*MIB)
    try:
        require_closed()
        for fixture in cases:
            gpu, readings=run_fixture(lab,exe,fixture,args.samples,args.side)
            if result.setdefault("adapter",gpu)!=gpu:
                raise ValueError("Adapter changed")
            result["results"].extend(readings)
        require_closed()
        if sha(exe)!=result["exeSha256"] or before!=fingerprint():
            raise ValueError("Binary or source changed during the pass")
    finally:
        lab.storage(0)
    if target:
        write_json(target,result)
    checks = compare(control,result) if control else [None]*len(result["results"])
    print(result["adapter"],"  Timings are pass costs, never frame rates.")
    print("One stored eye. Both eye calls use its inputs. Optical passes only produce color.")
    if args.side:
        print("Resampled workload only. Do not use it to judge visual fidelity.")
    print("fixture             pose size        median   MAD    stage 1/2/3 ms     change vs baseline")
    for sample,check in zip(result["results"],checks):
        size="x".join(map(str,sample["size"]))
        delta=""
        if check:
            status="CHANGED "+"/".join(check["changed"]) if check["changed"] else "hashes match"
            delta=f"{check['deltaMs']:+.3f} ms {status}"
        stages=" ".join(f"{x:5.2f}" for x in sample["stages"])
        print(f"{sample['key']:<20} {sample['pose']:2}  {size:>9}  {sample['ms']:6.3f} {sample['mad']:6.3f}  {stages}  {delta}")
    if any(c and c["changed"] for c in checks):
        raise ValueError("Replay image mismatch. Inspect changed passes before timing a live build")
