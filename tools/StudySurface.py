"""Inventory historical GW2VR_EYE_AUDIT scanlines and native replay submissions.

Run on directories containing changes.tsv and/or replay.tsv. Two sampled
scanlines cover only part of a frame. Scanline order and replay order can
differ. In particular a replay failure is not attributed to a drawn pixel
by proximity in a file. Keep depth writers separate from late overlays.
"""
import argparse
import collections
import csv
import hashlib
import json
import re
from pathlib import Path


def key(path):
    h=hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda:f.read(1<<20),b""):
            h.update(block)
    return h.digest()


def unique(paths,filename):
    seen=set()
    for folder in sorted(set(paths)):
        path=folder/filename
        if not path.is_file():
            continue
        ident=key(path)
        if ident not in seen:
            yield path,ident.hex()
            seen.add(ident)


def rejection(mask):
    if mask==1:
        return "registered"
    if not mask:
        return "unseen"
    return "+".join(label for value,label in
                    ((4,"no b0"),(8,"texture"),(16,"ID"),(32,"loop"),(64,"b1"))
                    if mask&value) or "other"


def scan(paths):
    # Keep separate denominators for sampled scanlines and linked submissions.
    stats=collections.Counter()
    profiles=collections.defaultdict(collections.Counter)
    passes=collections.defaultdict(collections.Counter)
    sources=[]
    for file,ident in unique(paths,"changes.tsv"):
        stats["scan_files"]+=1
        seqs=set()
        counts=collections.Counter()
        with file.open(encoding="ascii") as f:
            for i,line in enumerate(f,1):
                fields=list(map(int,line.split()))
                if not fields: continue
                if len(fields)!=16:
                    raise ValueError(f"{file} line {i} is not a scan sample")
                seq,index,upper,lower,n,instances,base,top,src,dst,test,write,vs,stride,eligible,staged=fields
                seqs.add(seq)
                if not test: route="no depth"
                elif write: route="depth writer"
                elif not eligible: route="state"
                elif not staged: route="inputs"
                else: route="staged"
                k=(route,top,src,dst,test,write,rejection(vs),stride,int(instances!=0))
                a=profiles[k]
                a["draws"]+=1
                if upper+lower:
                    a["active"]+=1
                    a["pixel_changes"]+=upper+lower
                    a["upper"]+=upper
                    a["lower"]+=lower
                    counts[route+"_draws"]+=1
                    counts[route+"_changes"]+=upper+lower
                    if (eligible and not staged) or route=="state":
                        a["largest"] = max(a["largest"],upper+lower)
                counts["draws"]+=1
        counts["frames"]=len(seqs)
        stats.update(counts)
        sources.append(dict(series=file.parent.name,sha256=ident,kind="scan",**counts))
    for file,ident in unique(paths,"replay.tsv"):
        stats["submission_files"]+=1
        seqs=set()
        counts=collections.Counter()
        with file.open(encoding="ascii") as f:
            for i,line in enumerate(f,1):
                # Earlier probes appended source constant locations instead
                # of blend factors to a nine-column submission record.
                raw=line.split()
                if len(raw)>9 and all(re.fullmatch(r"\d+:\d+:\d+:r",s) for s in raw[9:]):
                    raw=raw[:9]
                v=list(map(int,raw))
                if not v: continue
                if len(v) not in (8,9,11):
                    raise ValueError(f"{file} line {i} is not a replay sample")
                seq,idx,n,overlay,images,cubes,ready,native=v[:8]
                seqs.add(seq)
                screen,src,dst=(v[8:]+[-1]*3)[:3]
                reason=("no blend" if overlay==0 else "not linked" if not ready else
                        "pass unavailable" if not native else "linked")
                k=(reason,overlay,images,cubes,screen,src,dst)
                a=passes[k]
                a["draws"]+=1
                a["indices"]+=n
                counts["replay_draws"]+=1
                counts[reason+"_draws"]+=1
        counts["replay_frames"]=len(seqs)
        stats.update(counts)
        sources.append(dict(series=file.parent.name,sha256=ident,kind="replay",**counts))
    def table(profiles,names,order):
        return [dict(zip(names,k),**v) for k,v in sorted(profiles.items(),key=lambda kv:-kv[1][order])]
    return dict(counts=dict(stats),sources=sources,
                samples=table(profiles,("route","topology","src","dst","test","write","vs","stride","instanced"),"pixel_changes"),
                submissions=table(passes,("status","overlay","textures","cubes","screen","src","dst"),"draws"))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders",type=Path,nargs="+")
    parser.add_argument("--report",type=Path,required=True)
    args=parser.parse_args()
    result=scan(args.folders)
    if not result["sources"]: raise ValueError("no historical audit files")
    target=args.report
    target.mkdir(parents=True,exist_ok=True)
    for name,rows in result.items():
        if name=="counts" or not rows: continue
        with (target/(name+".csv")).open("w",encoding="utf-8",newline="") as f:
            columns=list(dict.fromkeys(k for row in rows for k in row))
            w=csv.DictWriter(f,fieldnames=columns)
            w.writeheader()
            w.writerows(rows)
    text=json.dumps(result["counts"],indent=2,sort_keys=True)
    (target/"counts.json").write_text(text+"\n",encoding="utf-8")
    print(text)


if __name__=="__main__":
    main()
