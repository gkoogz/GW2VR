"""Compare opaque binocular correspondence on records with both native eyes.

Each source point is sampled once per reference eye. Require an independent
depth match across all four neighbours in the opposite eye. Reject flat
screen parallax, true occlusion, large material gradients and refraction as
evidence of binocular lighting error. Always report rejection denominators.
"""
from __future__ import annotations
import argparse
import json
from pathlib import Path
import re
from CompareMotion import Frame
from CompareWorld import count, magnitude, record_error, save, summarise
from StudyWorld import manifest_cases
import numpy as np

def direction(r,a,b,side,columns,tags):
    p,y,x=a.sample(columns)
    both,by,bx,near,inside=b.paired(p)
    # Ensure the right eye did not see water or another scene reader on top.
    raw=a.eye[y,x]
    d=magnitude(raw,b.eye[by,bx])
    stable=both&(d<=12)
    for f,u,v in [(a,y,x),(b,by,bx)]:
        for k,j in [(0,-1),(0,1),(-1,0),(1,0)]:
            stable&=magnitude(f.eye[u,v],f.eye[(u+k).clip(0,f.h-1),(v+j).clip(0,f.w-1)])<=24
    cm,c=a.source(p)
    records=[]
    for tag in tags:
        ac,az=a.runs[tag]; bc,bz=b.runs[tag]
        status=(abs(az[y,x]-a.nz[y,x])<.0075*a.nz[y,x])&(abs(bz[by,bx]-b.nz[by,bx])<.0075*b.nz[by,bx])
        err=magnitude(ac[y,x],bc[by,bx])
        selected=status&stable
        row=dict(id=r['id'],tag=tag,eye=side,pose=r['pose'],native=len(p),
                 both=count(both),parallax=count(inside&near),outside=count(~inside),
                 stable=count(stable),replaced=count(stable&~status))
        record_error(row,'input_',d[selected])
        record_error(row,'match_',err[selected])
        record_error(row,'visible_',err[selected&cm['lit']])
        record_error(row,'hidden_',err[selected&cm['occluded']])
        record_error(row,'fringe_',err[selected&cm['edge']])
        record_error(row,'desktop_',magnitude(ac[y,x],c)[selected&cm['lit']])
        records.append(row)
    return records

def run(root,tags,destination,columns):
    records=[]
    cases=None
    for tag in tags:
        if not re.fullmatch('[A-Za-z0-9_]+',tag): raise ValueError("invalid tag")
        src=root/f"study-{tag}.json"
        if json.loads(src.read_text())["mode"]!="--study-pair": raise ValueError("use StudyWorld --pair")
        current=manifest_cases(src)
        done={r["id"] for line in (root/f"study-{tag}.jsonl").read_text().splitlines() if (r:=json.loads(line))["ok"]}
        if any(r["id"] not in done for r in current): raise ValueError("incomplete study")
        if cases is None: cases=current
        if cases!=current: raise ValueError("match the stereo corpus")
    for r in cases:
        a,b=(Frame(r,root,tags,i) for i in [0,1])
        if not np.array_equal(a.e[2:10],b.e[2:10]) or a.eye.shape!=b.eye.shape:
            raise ValueError("mismatched stereo capture")
        records.extend(direction(r,a,b,0,columns,tags))
        records.extend(direction(r,b,a,1,columns,tags))
    result={tag:summarise([v for v in records if v['tag']==tag]) for tag in tags}
    destination.mkdir(parents=True,exist_ok=True)
    save(destination/"stereo.csv",records)
    (destination/"stereo.json").write_text(json.dumps(dict(columns=columns,pairs=len(cases),tags=result),indent=2))
    return result

if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tag",action="append",required=True)
    ap.add_argument("--out",type=Path,required=True)
    ap.add_argument("--report",type=Path,required=True)
    ap.add_argument("--columns",type=int,default=384)
    a=ap.parse_args()
    if not 32<=a.columns<=1024 or len(set(a.tag))!=len(a.tag): ap.error("use unique tags and 32 through 1024 columns")
    for tag,s in run(a.out,a.tag,a.report,a.columns).items():
        print(tag,s["match_n"],s["match_mean"],s["match_over24"],s["match_over64"])
