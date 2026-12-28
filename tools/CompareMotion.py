"""Inspect a stationary world point as the desktop frustum moves.

The matching rays are selected by the saved native geometry before reading
any candidate colour. Two or more source observations of an uncovered point
must agree, and at least one comes from a different frame. Separately report
surface loss, motion under an occluder, motion across the flat camera's
edge and continuously visible regions. This diagnoses recoverable flicker
and parallax. It does not treat legitimately unseen pixels as a match.
"""
from __future__ import annotations
import argparse
from collections import defaultdict
import json
from pathlib import Path
import re
import numpy as np
from StudyWorld import manifest_cases, select, verify_lighting
from CompareWorld import classifier, image, flat, row, grid, camera, change_camera, project
from CompareWorld import count, magnitude, record_error, save, summarise

def eye_point(x,y,z,E,w,h):
    u=E[17]+(x+.5)/w*(E[18]-E[17])
    v=E[20]+(y+.5)/h*(E[19]-E[20])
    pos=np.column_stack((u,v,-np.ones_like(v)))*z[:,None]
    q=E[10:13]
    return E[14:17]+pos+2*np.cross(q,np.cross(q,pos)+E[13]*pos)

def active(f,xy):
    y,x=xy
    # Avoid isolated details, emissive surfaces and refractive samples.
    c=f.world[y,x]
    good=magnitude(c,f.world[y,(x+2).clip(0,f.dw-1)])<=24
    good&=magnitude(c,f.world[(y+2).clip(0,f.dh-1),x])<=24
    good&=magnitude(c,f.world[y,(x-2).clip(0,f.dw-1)])<=24
    good&=magnitude(c,f.world[(y-2).clip(0,f.dh-1),x])<=24
    good&=magnitude(f.before[y,x],f.after[y,x])<=6
    return good,c

class Frame:
    def __init__(self,r,root,tags,side=0,*,lighting=False):
        self.r=r
        p=Path(r["input"]);n=r["pose"]
        src=lambda name:p/f"{n:02d}-0-{name}"
        view=lambda name:p/f"{n:02d}-{side}-{name}"
        self.e=row(p/"eyes.tsv",n,side)
        self.c=row(p/"camera.tsv",n)
        self.time=self.c[10] if len(self.c)>10 else 0
        self.world=image(src("world.ppm"))
        if lighting:
            # An isolated lighting replay contains no re-split before/after
            # pair. Exclude pixels changed by the original transparent pass.
            self.before=image(src("clean.ppm"))
            self.after=self.world
        else:
            self.before=image(src("before.ppm"))
            self.after=image(src("after.ppm"))
        self.dh,self.dw=self.world.shape[:2]
        self.z=flat(src("depth.f32"),self.world.shape)
        self.eye=image(view("native.ppm"))
        self.h,self.w=self.eye.shape[:2]
        self.nz=flat(view("native-depth.f32"),self.eye.shape)
        self.refr=flat(view("refracted-depth.f32"),self.eye.shape) if view("refracted-depth.f32").is_file() else None
        self.runs={}
        for tag in tags:
            prefix=root/r["id"]/f"{n:02d}-{side}-recheck-{tag}"
            rgb=image(prefix.with_suffix(".ppm"))
            if rgb.shape!=self.eye.shape: raise ValueError("changed output size")
            self.runs[tag]=(rgb,flat(prefix.with_suffix(".f32"),self.eye.shape))
    def sample(self,columns):
        return self.sample_at(*grid(self.h,self.w,columns))
    def sample_at(self,y,x):
        z=self.nz[y,x]
        clean=z>1.e-5
        for j,i in [(-1,0),(1,0),(0,1),(0,-1)]:
            clean&=np.abs(self.nz[y+j,x+i]-z)<.012*z
        if self.refr is not None: clean&=self.refr[y,x]<=z*1.003+2.e-7
        y=y[clean];x=x[clean]
        return eye_point(x,y,.08/z[clean],self.e,self.w,self.h),y,x
    def source(self,p):
        uv,z,inside=project(p,self.e,False)
        same,near,whole,y,x=classifier(uv,z,self.z,self.e[5])
        eligible,c=active(self,(y,x))
        # Use only points in front of the source plane for fringe metrics.
        # Behind-camera points still count for the separately named blind region.
        margin=np.minimum(uv,1-uv).min(axis=1)
        edge=(z>.08)&(margin>-.15)&(margin<.035)
        m=dict(lit=inside&whole&eligible,occluded=inside&near,
               missing=inside&~near&~same,edge=edge,outside=~inside,behind=z<=.08)
        return m,c
    def paired(self,p):
        uv,z,inside=project(p,self.e)
        _,near,whole,y,x=classifier(uv,z,self.nz)
        valid=inside&whole
        if self.refr is not None: valid&=self.refr[y,x]<=self.nz[y,x]*1.003+2.e-7
        return valid,y,x,near,inside

def compare(prev,cur,others,columns,tags):
    p,y,x=cur.sample(columns)
    if not len(x): return []
    past=change_camera(p,cur.c,prev.c)
    valid,py,px,near,inside=prev.paired(past)
    raw=cur.eye[y,x]
    invariant=magnitude(raw,prev.eye[py,px])<=12
    stable=valid&invariant
    cm,cs=cur.source(p)
    pm,ps=prev.source(past)
    # Two original, well-resolved, unchanged colours are required for
    # a held-out reference. Never select the closest colour to a candidate.
    have=pm["lit"]|cm["lit"]
    witness=np.where(cm['lit'][:,None],cs,ps)
    good=pm["lit"]&cm["lit"]&(magnitude(cs,ps)<=8)
    conflict=pm["lit"]&cm["lit"]&(magnitude(cs,ps)>8)
    for other in others:
        candidates=stable&~good&~conflict
        ix=np.nonzero(candidates)[0]
        if not len(ix): break
        om,os=other.source(change_camera(p[ix],cur.c,other.c))
        agree=magnitude(os,witness[ix])<=8
        seen=om["lit"]
        good[ix]|=seen&have[ix]&agree
        conflict[ix]|=seen&have[ix]&~agree
        witness[ix]=np.where(have[ix,None],witness[ix],os)
        have[ix]|=seen
    confirmed=stable&good
    conditions={"lit":cm["lit"]&pm["lit"],"emerge":cm["occluded"]&pm["lit"],
                "clear":pm["occluded"]&cm["lit"],"hidden":cm["occluded"]&pm["occluded"],
                "fringe":cm["edge"]|pm["edge"],"blind":cm["outside"]|pm["outside"]}
    output=[]
    for tag in tags:
        before,bz=prev.runs[tag]
        now,nz=cur.runs[tag]
        ref=nz[y,x]
        terrain=(abs(ref-cur.nz[y,x])<.0075*cur.nz[y,x])&(abs(bz[py,px]-prev.nz[py,px])<.0075*prev.nz[py,px])
        a=before[py,px];b=now[y,x]
        elapsed=cur.time-prev.time
        record=dict(id=cur.r["id"],previous=prev.r["id"],scene="/".join(Path(cur.r["input"]).parts[-3:]),
                    tag=tag,pose=cur.r["pose"],dt=int(elapsed),native=count(valid),static=count(stable),
                    confirmed=count(confirmed),outside=count(~inside),near=count(inside&near),
                    rejected=count(confirmed&~terrain))
        d=magnitude(a,b)
        err=magnitude(b,witness)
        # First group deliberately includes regions without an independent
        # reference. This is a motion candidate, never a claim of true error.
        record_error(record,"all_delta_",d[stable&terrain])
        record_error(record,"anchored_",d[confirmed&terrain])
        for label,mask in conditions.items():
            record_error(record,label+"_delta_",d[stable&terrain&mask])
            record_error(record,label+"_verified_",d[confirmed&terrain&mask])
            record_error(record,label+"_visible_",err[confirmed&terrain&mask])
        output.append(record)
    return output

def common_cases(root,tags,subset=None):
    records={}
    shared=None
    lighting=None
    for tag in tags:
        if not re.fullmatch('[A-Za-z0-9_]+',tag): raise ValueError("invalid tag")
        manifest=root/f"study-{tag}.json"
        incident=json.loads(manifest.read_text()).get("mode") in ("--study-incident","--gpu-study-incident")
        if lighting is not None and lighting!=incident:
            raise ValueError("cannot combine isolated lighting and full compositor studies")
        lighting=incident
        rows=select(manifest_cases(manifest),subset)
        done={r["id"] for line in (root/f"study-{tag}.jsonl").read_text().splitlines()
              if (r:=json.loads(line))["ok"]}
        if any(r["id"] not in done for r in rows): raise ValueError(f"incomplete study {tag}")
        current={r['id']:r for r in rows}
        for k,v in current.items():
            if records.setdefault(k,v)!=v: raise ValueError("mismatched pose")
        shared=set(current) if shared is None else shared.intersection(current)
    if not shared: raise ValueError("no shared cases")
    cases=[records[k] for k in sorted(shared)]
    if lighting:
        verify_lighting(cases)
    return cases, lighting


def run(root,tags,out,columns,max_ms,subset=None):
    rows,lighting=common_cases(root,tags,subset)
    groups=defaultdict(list)
    for r in rows:
        groups[r["input"]].append(r)
    results=[]
    for i,folder in enumerate(sorted(groups),1):
        group=sorted(groups[folder],key=lambda r:r["pose"])
        if len(group)<2: continue
        frames=[Frame(r,root,tags,lighting=lighting) for r in group]
        frames=[f for f in frames if f.time>0]
        for a,b in zip(frames,frames[1:]):
            if not 0<b.time-a.time<=max_ms or not b.e[2]>a.e[2]: continue
            neighbours=[f for f in frames if f not in (a,b) and 0<abs(f.time-b.time)<=max_ms*2]
            neighbours.sort(key=lambda f:abs(f.time-b.time))
            results+=compare(a,b,neighbours[:4],columns,tags)
        if i%10==0: print(i,len(groups),len(results),flush=True)
    out.mkdir(parents=True,exist_ok=True)
    if not results: raise ValueError("no eligible motion pairs")
    save(out/'motion-pairs.csv',results)
    report={t:summarise([r for r in results if r['tag']==t]) for t in tags}
    (out/'motion.json').write_text(json.dumps(dict(max_ms=max_ms,columns=columns,tags=report),indent=2))
    print("Pairs",len(results)//len(tags),flush=True)
    return report
if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out',type=Path,required=True)
    ap.add_argument('--report',type=Path,required=True)
    ap.add_argument('--tag',action="append",required=True)
    ap.add_argument('--columns',type=int,default=224)
    ap.add_argument('--ms',type=int,default=3000)
    ap.add_argument('--subset',type=Path,help='A manifest of required test poses')
    a=ap.parse_args()
    if len(set(a.tag))!=len(a.tag) or not 16<=a.columns<=1024 or not 0<a.ms<=15000:
        ap.error("invalid tag or sampling limits")
    if len(set(a.tag))!=len(a.tag): ap.error("duplicate tag")
    run(a.out,a.tag,a.report,a.columns,a.ms,a.subset)
