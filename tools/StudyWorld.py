"""Replay original pre-HUD captures in place into a separate bounded directory.

Study files are private. This program writes new outputs only, never a source
file. The WARP target runs one packet at a time. No GW2, headset, desktop, or
game GPU is involved. Dependencies: Python 3.10+, built LitStereoTests.exe.
"""
from __future__ import annotations
import argparse
from pathlib import Path
import hashlib
import json
import re
import shutil
import subprocess
import time

def poses(src,mirror=False):
    directory=Path(src)
    if not (directory/"camera.tsv").is_file() or not (directory/"eyes.tsv").is_file(): return
    cameras={int(r[0]) for s in (directory/"camera.tsv").read_text().splitlines() if len(r:=s.split())>=8}
    required=("world.ppm","depth.f32","before.ppm","after.ppm","clean.ppm","native.ppm","native-depth.f32",
              "reference.ppm","reference-depth.f32")
    if mirror: required=("mirror-source.ppm","mirror-depth.f32","mirror.ppm","native-depth.f32","refracted-depth.f32")
    found=set()
    for line in (directory/"eyes.tsv").read_text().splitlines():
        r=line.split()
        if len(r)<22 or r[1]!="0" or r[21] not in ("4","5","6"): continue
        pose=int(r[0])
        if pose<0 or pose>99 or pose not in cameras or pose in found: continue
        prefix=f"{pose:02d}-0-"
        if not all((directory/(prefix+k)).is_file() for k in required): continue
        found.add(pose)
        yield pose

def list_inputs(paths,mirror=False):
    # Collapse re-exports of the same input by comparing the actual pose,
    # original capture time and small distributed samples of opaque color.
    seen=set()
    for path in paths:
        p=Path(path).resolve()
        for n in sorted(poses(p,mirror)):
            key=hashlib.sha256()
            for name in ("eyes","camera"):
                for line in (p/(name+".tsv")).read_bytes().splitlines():
                    r=line.split()
                    if r and int(r[0])==n and (name=="camera" or r[1]==b"0"):
                        key.update(line); break
            samples=("world.ppm","native.ppm","native-depth.f32","clean.ppm","reference-depth.f32")
            if mirror: samples=("mirror-source.ppm","mirror-depth.f32","mirror.ppm","native-depth.f32","refracted-depth.f32")
            for name in samples:
                with (p/f"{n:02d}-0-{name}").open("rb") as fp:
                    size=fp.seek(0,2)
                    for i in range(5):
                        fp.seek(max(0,(size-4096)*i//4));key.update(fp.read(4096))
            digest=key.hexdigest()
            if digest in seen: continue
            seen.add(digest)
            yield {"input":str(p),"pose":n,"id":digest[:20]}

def manifest_cases(path):
    rows=json.loads(path.read_text())["cases"]
    seen=set()
    for r in rows:
        if (not re.fullmatch(r'[0-9a-f]{20}',r["id"]) or type(r["pose"])!=int or
                not 0<=r['pose']<=99 or r['id'] in seen or not Path(r["input"]).is_absolute()):
            raise ValueError("invalid study manifest")
        seen.add(r['id'])
    if not rows: raise ValueError("empty study manifest")
    return rows

def select(cases,subset):
    if not subset: return cases
    wanted=manifest_cases(subset)
    existing={r["id"]:r for r in cases}
    if any(r!=existing.get(r["id"]) for r in wanted):
        raise ValueError("subset includes an unknown or mismatched input")
    return wanted

def packets(cases,sequence):
    if not sequence:
        for r in cases: yield [r]
        return
    groups={}
    for r in cases: groups.setdefault(r["input"],[]).append(r)
    for group in groups.values():
        if len({r['pose'] for r in group})!=len(group): raise ValueError("duplicate poses")
        yield sorted(group,key=lambda r:r["pose"])

def replay(exe,cases,dest,tag,mode,limit):
    exe=exe.resolve()
    if not exe.is_file() or exe.name.lower()!="litstereotests.exe": raise ValueError("use built LitStereoTests.exe")
    if not re.fullmatch("[A-Za-z0-9_]+",tag): raise ValueError("tag")
    dest=dest.resolve()
    dest.mkdir(parents=True,exist_ok=True)
    meta=dest/f"study-{tag}.json"
    runs=dest/f"study-{tag}.jsonl"
    identity={"exe_sha256":hashlib.sha256(exe.read_bytes()).hexdigest(),"mode":mode,"cases":cases}
    if meta.exists():
        if identity!=json.loads(meta.read_text()): raise ValueError("use a fresh tag for this build and corpus")
    else:
        with meta.open("x") as f: json.dump(identity,f,indent=1)
    complete={r["id"] for row in runs.read_text().splitlines() if (r:=json.loads(row))["ok"]} if runs.exists() else set()
    total=sum(k.stat().st_size for k in dest.rglob("*") if k.is_file())
    start=time.monotonic()
    index=0
    sequence=mode=="--study-sequence"
    split=mode in ("--study-split","--study-witness")
    for group in packets(cases,sequence):
        src=Path(group[0]["input"])
        expected=0
        products={}
        for case in group:
            out=dest/case["id"];n=case["pose"]
            if out.resolve().parent!=dest: raise ValueError("output path outside study")
            prefix=f"{n:02d}-0-recheck-{tag}"
            second="-owner.u32" if mode=="--study-mirror" else ".f32"
            files=[out/(prefix+k) for k in (".ppm",second)]
            expected+=3*(src/f"{n:02d}-0-native-depth.f32").stat().st_size+65536
            if mode=="--study-pair":
                files+=[out/f"{n:02d}-1-recheck-{tag}{k}" for k in (".ppm",".f32")]
                expected+=3*(src/f"{n:02d}-1-native-depth.f32").stat().st_size+65536
            if split:
                files+=[out/(prefix+k) for k in ("-clean.ppm","-particle-depth.f32")]
                expected+=3*(src/f"{n:02d}-0-depth.f32").stat().st_size
            products[case["id"]]=files
        if all(k in complete and all(p.is_file() and p.stat().st_size>0 for p in files)
               for k,files in products.items()):
            index+=len(group)
            continue
        # A sequence is indivisible. Running the tail on its own would
        # silently remove the real temporal dependency under examination.
        if total+expected>limit or shutil.disk_usage(dest).free<expected+2_000_000_000:
            raise RuntimeError(f"Storage budget reached after {index} cases")
        for files in products.values():
            files[0].parent.mkdir(exist_ok=True)
            if any(p.exists() for p in files): raise ValueError(f"Partial output {files[0]}. Choose a fresh tag.")
        out=dest/group[0]["id"]
        if sequence:
            out=out/f"series-{tag}"
            out.mkdir(exist_ok=False)
        invocation=[str(exe),mode,str(out),tag]+[str(r["pose"]) for r in group]
        t=time.monotonic()
        proc=subprocess.run(invocation,cwd=src,timeout=120*len(group),text=True,capture_output=True,errors="replace")
        seconds=round(time.monotonic()-t,4)
        ok=proc.returncode==0
        if ok and sequence:
            for files in products.values():
                for p in files: (out/p.name).rename(p)
            out.rmdir()
        for case in group:
            index+=1
            required=products[case["id"]]
            ok=ok and all(p.is_file() and p.stat().st_size>0 for p in required)
            size=sum(p.stat().st_size for p in required if p.exists())
            total+=size
            record={**case,"ok":ok,"bytes":size,"warning":proc.stderr[:512]}
            if sequence: record.update(group_seconds=seconds,group_size=len(group))
            else: record["seconds"]=seconds
            with runs.open("a") as f: print(json.dumps(record),file=f,flush=True)
            if index%10==0 or index==len(cases) or not ok:
                print(f'{index}/{len(cases)} at {time.monotonic()-start:.1f} s, {total/1e9:.3f} GB',flush=True)
            if not ok: raise RuntimeError(f"Replay failed: {record}")
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("folders",nargs="*",type=Path)
    ap.add_argument("--list",type=Path,help="Additional capture directories, one per line")
    ap.add_argument("--manifest",type=Path,help="Use the exact cases from a previous study")
    ap.add_argument("--out",type=Path,required=True)
    ap.add_argument("--exe",required=True,type=Path)
    ap.add_argument("--tag",required=True)
    mode=ap.add_mutually_exclusive_group()
    mode.add_argument("--split",action="store_true",help="Require two source coverage images and rerun separation")
    mode.add_argument("--sequence",action="store_true",help="Retain measurements between linked poses at recorded times")
    mode.add_argument("--pair",action="store_true",help="Render both eyes using a single recorded lighting measurement")
    mode.add_argument("--mirror",action="store_true",help="Replay only the original reflection attachment and its exact saved guide")
    ap.add_argument("--limit-gb",type=float,default=12)
    args=ap.parse_args()
    paths=args.folders
    if args.list: paths+=args.list.read_text(encoding="utf-8-sig").splitlines()
    cases=manifest_cases(args.manifest) if args.manifest else list(list_inputs(paths,args.mirror))
    if args.split:
        cases=[r for r in cases if all((Path(r["input"])/f'{r["pose"]:02d}-0-{name}.f32').is_file()
            for name in ("coverage","accepted")) and (Path(r["input"])/"coverage.tsv").is_file()]
    if args.pair:
        cases=[r for r in cases if all((Path(r["input"])/f'{r["pose"]:02d}-1-{name}').is_file()
            for name in ("native.ppm","native-depth.f32"))]
    if not cases or not all(re.fullmatch(r'[0-9a-f]{20}',r['id']) and 0<=r['pose']<=99 for r in cases):
        ap.error("no eligible inputs or invalid manifest")
    print(f"{len(cases)} distinct inputs",flush=True)
    command="--study-split" if args.split else "--study-sequence" if args.sequence else "--study-pair" if args.pair else "--study"
    if args.mirror: command="--study-mirror"
    replay(args.exe,cases,args.out,args.tag,command,int(args.limit_gb*1e9))
if __name__=="__main__":
    main()
