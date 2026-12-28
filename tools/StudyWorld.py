"""Replay original pre-HUD captures in place into a separate bounded directory.

Study files are private. This program writes new outputs only, never a source
file. WARP is the default. The optional --gpu-incident mode replays a measured
lighting packet on hardware. Neither mode needs GW2 or a headset.
Dependencies: Python 3.10+, built LitStereoTests.exe.
"""
from __future__ import annotations
import argparse
from pathlib import Path
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import time

def has_light_packet(path):
    # The first picture can be a legitimate warm-up without a lighting
    # reference. It cannot test the shadow or lighting model. The C++
    # reader also checks resource sizes, transforms and packet identity.
    with path.open("rb") as f:
        h=f.read(16)
    return len(h)==16 and h[:4]==b'VLI1' and bool(struct.unpack_from('<I',h,12)[0] & 1)

def poses(src,mirror=False,incident=False):
    directory=Path(src)
    if not (directory/"camera.tsv").is_file() or not (directory/"eyes.tsv").is_file(): return
    cameras={int(r[0]) for s in (directory/"camera.tsv").read_text().splitlines() if len(r:=s.split())>=8}
    required=("world.ppm","depth.f32","before.ppm","after.ppm","clean.ppm","native.ppm","native-depth.f32",
              "reference.ppm","reference-depth.f32")
    if mirror: required=("mirror-source.ppm","mirror-depth.f32","mirror.ppm","native-depth.f32","refracted-depth.f32")
    if incident:
        required=tuple(s for s in required if s not in ("before.ppm","after.ppm"))+("lights.bin","incident.bin")
    found=set()
    for line in (directory/"eyes.tsv").read_text().splitlines():
        r=line.split()
        if len(r)<22 or r[1]!="0" or r[21] not in ("4","5","6"): continue
        pose=int(r[0])
        if pose<0 or pose>99 or pose not in cameras or pose in found: continue
        prefix=f"{pose:02d}-0-"
        if not all((directory/(prefix+k)).is_file() for k in required): continue
        if incident and not has_light_packet(directory/(prefix+"incident.bin")): continue
        found.add(pose)
        yield pose

def list_inputs(paths,mirror=False,incident=False,*,requested=None):
    # Collapse re-exports of the same input by comparing the actual pose,
    # original capture time and small distributed samples of opaque color.
    seen=set()
    for path in paths:
        p=Path(path).resolve()
        for n in sorted(poses(p,mirror,incident)):
            if requested is not None and (p,n) not in requested: continue
            key=hashlib.sha256()
            for name in ("eyes","camera"):
                for line in (p/(name+".tsv")).read_bytes().splitlines():
                    r=line.split()
                    if r and int(r[0])==n and (name=="camera" or r[1]==b"0"):
                        key.update(line); break
            samples=("world.ppm","native.ppm","native-depth.f32","clean.ppm","reference-depth.f32")
            if mirror: samples=("mirror-source.ppm","mirror-depth.f32","mirror.ppm","native-depth.f32","refracted-depth.f32")
            if incident:
                samples+=("lights.bin","incident.bin","depth.f32","reference.ppm")
                for name in ("eye-directions.ppm","reference-directions.ppm","refracted-depth.f32"):
                    if (p/f"{n:02d}-0-{name}").is_file():
                        samples+=(name,)
            for name in samples:
                with (p/f"{n:02d}-0-{name}").open("rb") as fp:
                    if incident:
                        # Even a few changed normals on a leaf, or a single
                        # projector row, can distinguish two studies.
                        key.update(name.encode('ascii'))
                        while chunk:=fp.read(1<<20):
                            key.update(chunk)
                        continue
                    size=fp.seek(0,2)
                    for i in range(5):
                        fp.seek(max(0,(size-4096)*i//4));key.update(fp.read(4096))
            digest=key.hexdigest()
            if digest in seen: continue
            seen.add(digest)
            yield {"input":str(p),"pose":n,"id":digest[:20]}

def verify_lighting(cases):
    """A manifest is a snapshot. A recorder can reuse a folder or change only a lamp."""
    requested={(Path(r["input"]),r["pose"]) for r in cases}
    paths=dict.fromkeys(p for p,_ in requested)
    checked={r["id"]:r for r in list_inputs(paths,incident=True,requested=requested)}
    for row in cases:
        if checked.get(row["id"])!=row:
            raise ValueError(f'changed or missing lighting input {row["id"]}')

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

def data_folder(path):
    """Keep even study metadata and scratch images off the Windows disk."""
    dest=Path(path).resolve()
    if os.name=="nt":
        parent=dest
        while not parent.exists() and parent!=parent.parent:
            parent=parent.parent
        windows=Path(os.environ["SystemRoot"]).resolve(strict=True)
        if not parent.is_dir() or parent.stat().st_dev==windows.stat().st_dev:
            raise ValueError("Choose a study folder under GW2VR_CAPTURE_ROOT off the Windows drive")
    return dest

def check_storage(exe,folder,size):
    # Share the recorder's volume checks, retained takes and free-space
    # reserve. Also refuse an older executable without storage support.
    exe=Path(exe).resolve(strict=True)
    if exe.name.lower()!="litstereotests.exe" or size<0:
        raise ValueError("use built LitStereoTests.exe and a nonnegative byte count")
    result=subprocess.run([exe,"--check-storage",folder,str(size)],text=True,capture_output=True,errors="replace")
    if result.returncode:
        raise RuntimeError(result.stderr.strip() or "Storage preflight failed")

def replay(exe,cases,dest,tag,mode,limit):
    exe=exe.resolve()
    if not exe.is_file() or exe.name.lower()!="litstereotests.exe": raise ValueError("use built LitStereoTests.exe")
    if not re.fullmatch("[A-Za-z0-9_]+",tag): raise ValueError("tag")
    dest=data_folder(dest)
    dest.mkdir(parents=True,exist_ok=True)
    check_storage(exe,dest,0)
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
        if total+expected>limit or shutil.disk_usage(dest).free<expected+(100<<30):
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
    mode.add_argument("--incident",action="store_true",help="Use the recorded lamps, shadow maps and lighting history on WARP")
    mode.add_argument("--gpu-incident",action="store_true",help="Use the recorded lighting on the hardware adapter")
    ap.add_argument("--limit-gb",type=float,default=12)
    args=ap.parse_args()
    paths=args.folders
    if args.list: paths+=args.list.read_text(encoding="utf-8-sig").splitlines()
    incident=args.incident or args.gpu_incident
    cases=manifest_cases(args.manifest) if args.manifest else list(list_inputs(paths,args.mirror,incident))
    if args.manifest and incident:
        verify_lighting(cases)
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
    if incident: command="--gpu-study-incident" if args.gpu_incident else "--study-incident"
    replay(args.exe,cases,args.out,args.tag,command,int(args.limit_gb*1e9))
if __name__=="__main__":
    main()
