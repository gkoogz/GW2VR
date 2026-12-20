"""Measure original pre-HUD GW2 captures against equivalent stereo rays.

Usage: python CompareWorld.py --out ... --tag control [--tag treatment]
Takes the manifests produced by StudyWorld.py. Read-only on source data.
All comparisons use metres and pixel centres. Points outside the eye, foreground
occlusion and texture boundaries are reported separately. A colour residual is
a lead, not a declaration that the eye is wrong. In particular no archived
transparent material can be re-executed without its shader, resources and mesh.
Requires Python 3.10 and numpy.
"""
from __future__ import annotations
import argparse
from collections import Counter
import csv
import json
from pathlib import Path
import re
import numpy as np

def surface_projection(raw, accepted, meta):
    """Read the original [0,1) or current [0,0.5] depth encoding. Clear is always 1."""
    if len(meta) not in (7,8):
        raise ValueError("Invalid surface coverage record")
    slope, offset=map(float,meta[5:7])
    end=float(meta[7]) if len(meta)==8 else 1.
    if not (end in (.5,1.) and np.isfinite([slope,offset]).all() and slope>=1 and offset<0):
        raise ValueError("Invalid surface depth projection")
    depth=raw/np.float32(end)
    valid=(raw>0)&(raw<1)&(depth<=1)
    return depth,valid & (raw==accepted),slope,offset

def image(path):
    with path.open("rb") as fp:
        match=re.match(br"P6\s+(\d+)\s+(\d+)\s+255\r?\n",fp.read(128))
        if not match: raise ValueError(f"invalid PPM header {path}")
    w,h=map(int,match.groups())
    if not 0<w<=8192 or not 0<h<=8192 or path.stat().st_size!=match.end()+w*h*3:
        raise ValueError(f"invalid PPM length {path}")
    return np.memmap(path,dtype=np.uint8,mode="r",offset=match.end(),shape=(h,w,3))

def flat(path,size):
    h,w=size[:2]
    if path.stat().st_size!=4*w*h: raise ValueError(f"invalid depth length {path}")
    return np.memmap(path,dtype="<f4",mode="r",shape=(h,w))

def row(path,n,eye=None):
    for line in path.read_text().splitlines():
        r=line.split()
        if r and int(r[0])==n and (eye is None or int(r[1])==eye):
            a=np.array(r,dtype=np.float64)
            if not np.isfinite(a).all(): raise ValueError(f"bad pose in {path}")
            return a
    raise ValueError(f"missing pose {n} in {path}")

def grid(h,w,columns):
    rows=max(1,int(columns*h/w+.5))
    # Offset the samples to avoid periodic correlation with pixel or tile
    # boundaries. Use the same samples on both runs and on successive frames.
    rng=np.random.default_rng(854159)
    yy,xx=np.mgrid[:rows,:columns]
    y=((yy.ravel()+rng.uniform(.1,.9,yy.size))*h/rows).astype(np.int32)
    x=((xx.ravel()+rng.uniform(.1,.9,xx.size))*w/columns).astype(np.int32)
    return y.clip(2,h-3),x.clip(2,w-3)

def unproject(x,y,z,E):
    return np.stack((((x+.5)*2/E[3]-1)*E[6]*z,(1-(y+.5)*2/E[4])*E[7]*z,-z),axis=1)

def project(p,E,eye=True):
    if eye:
        v=p-E[14:17]
        q=E[10:13]
        v=v+2*np.cross(q,np.cross(q,v)-E[13]*v)
        left,right,down,up=E[17:21]
    else:
        v=p
        left,right,down,up=-E[6],E[6],-E[7],E[7]
    z=-v[:,2]
    uv=(v[:,:2]/np.maximum(z[:,None],.00001)-[left,up])/[right-left,down-up]
    inside=(z>=.08)&np.all((uv>=0)&(uv<1),axis=1)
    return uv,z,inside

def camera(C):
    return np.stack((np.cross(C[5:8],C[2:5]),C[5:8],-C[2:5])),C[[8,1,9]]

def change_camera(p,C0,C1):
    a,x=camera(C0); b,y=camera(C1)
    return (p@a+(x-y))@b.T

def classifier(uv,z,depth,forward_scale=None):
    h,w=depth.shape
    xy=uv.clip(0,1)*[w,h]-.5
    x,y=np.floor(xy).astype(np.int32).T
    xs=(x[:,None]+[0,1,0,1]).clip(0,w-1)
    ys=(y[:,None]+[0,0,1,1]).clip(0,h-1)
    raw=depth[ys,xs]
    if forward_scale is None:
        metric=np.where(raw>0,.08/np.maximum(raw,1.e-9),1.e8)
    else:
        metric=np.where((raw>0)&(raw<.998),raw*forward_scale,1.e8)
    dz=metric-z[:,None]
    tol=np.maximum(.04,.0075*z)
    agree=np.abs(dz)<=tol[:,None]
    d2=(xs-xy[:,0:1])**2+(ys-xy[:,1:2])**2
    nearest=(d2+1.e3*~agree).argmin(axis=1)
    index=(np.arange(len(z)),nearest)
    same=agree.any(axis=1)
    occluded=(~same)&(dz.min(axis=1)<-tol)
    return same,occluded,agree.all(axis=1),ys[index],xs[index]

def magnitude(a,b):
    return np.max(np.abs(a.astype(np.int16)-b.astype(np.int16)),axis=1)

def count(a):
    return int(np.count_nonzero(a))

def report_coverage(out,prefix,valid,test):
    same,near,inner,_,_=test
    for name,m in (("match",same),("occluded",near),("gap",~same&~near),("interior",inner)):
        out[prefix+name]=count(valid&m)

def record_error(out,prefix,values):
    out[prefix+"n"]=int(len(values))
    out[prefix+"sum"]=int(values.sum(dtype=np.int64))
    out[prefix+"over24"]=count(values>24)
    out[prefix+"over64"]=count(values>64)
    out[prefix+"p95"]=round(float(np.percentile(values,95)),2) if len(values) else None

def record_tiles(r,tag,out,x,y,E,base,error,kind,threshold=32):
    # A tile is expressed in the original viewport for traceability. A single
    # isolated highlight has a different meaning from a missing silhouette.
    bins=(x*16//int(E[3]))+16*(y*9//int(E[4]))
    hits=np.bincount(bins[base&(error>threshold)],minlength=144)
    totals=np.bincount(bins[base],minlength=144)
    for i in hits.argsort()[::-1][:4]:
        if hits[i]<2: break
        out.append(dict(id=r["id"],pose=r["pose"],tag=tag,kind=kind,tile_x=int(i%16),
                        tile_y=int(i//16),hits=int(hits[i]),tested=int(totals[i])))

def perturbed_source(rgb,d,z,y,x,scale):
    src=rgb[y,x].astype(np.int16)
    continuity=(z>.08)&(z<.998*scale)
    smooth=continuity.copy()
    for v,u in ((-2,0),(0,-2),(0,2),(2,0)):
        adjacent=d[y+v,x+u]*scale
        continuity&=np.abs(z-adjacent)<=np.maximum(.04,.012*z)
        smooth&=magnitude(src,rgb[y+v,x+u])<=18
    return continuity,smooth&continuity

class Sample:
    def __init__(self,r,columns):
        self.r=r
        p=Path(r["input"]); n=r["pose"]
        self.src=lambda name:p/f"{n:02d}-0-{name}"
        self.E=E=row(p/"eyes.tsv",n,0)
        self.C=row(p/"camera.tsv",n)
        if len(E)<22 or abs(np.linalg.norm(E[10:14])-1)>.002 or min(E[3:8])<=0:
            raise ValueError(f"invalid camera {p}")
        self.world=world=image(self.src("world.ppm"))
        self.native=image(self.src("native.ppm"))
        self.reference=image(self.src("reference.ppm"))
        self.depth=depth=flat(self.src("depth.f32"),world.shape)
        self.clean=clean=image(self.src("clean.ppm"))
        h,w=world.shape[:2]
        if (w,h)!=(E[3],E[4]) or min(w,h)<8 or clean.shape!=world.shape:
            raise ValueError("world size mismatch")
        self.y,self.x=y,x=grid(h,w,columns)
        self.z=z=depth[y,x]*E[5]
        self.p=unproject(x,y,z,E)
        self.uv,self.eye_z,inside=project(self.p,E)
        self.solid=(z>.08)&(z<E[5]*.998)
        self.stable,self.smooth=perturbed_source(world,depth,z,y,x,E[5])
        self.before=image(self.src("before.ppm"))
        self.after=image(self.src("after.ppm"))
        self.changed=magnitude(self.after[y,x],self.before[y,x])>6
        self.unchanged=~self.changed
        self.visible=inside&self.stable
        self.native_test=classifier(self.uv,self.eye_z,flat(self.src("native-depth.f32"),self.native.shape))
        self.reference_test=classifier((np.stack((x,y),1)+.5)/[w,h],z,
            flat(self.src("reference-depth.f32"),self.reference.shape))
        self.keys=dict(id=r["id"],pose=n,scene="/".join(p.parts[-3:]),seq=int(E[2]),
                       captured_ms=int(self.C[10]) if len(self.C)>10 else None,
                       path=int(E[21]),shift_m=round(float(np.linalg.norm(E[14:17])),4),
                       samples=len(y),solid=count(self.solid),surface=count(self.stable),
                       outside=count(self.stable&~inside),shared=count(self.visible),
                       smooth=count(self.smooth&self.visible),effect=count(self.changed),
                       effect_sky=count(self.changed&(z>=.998*E[5])),
                       effect_bright=count(self.changed&((self.after[y,x].astype(int)-self.before[y,x]).max(axis=1)>48)))
        report_coverage(self.keys,"mesh_",self.visible,self.native_test)
        report_coverage(self.keys,"reference_",self.stable,self.reference_test)
        self.owner=None
        if all(self.src(n).is_file() for n in ["accepted.f32","coverage.f32"]) and (p/"coverage.tsv").is_file():
            a=flat(self.src("accepted.f32"),world.shape)[y,x]
            c=flat(self.src("coverage.f32"),world.shape)[y,x]
            c,native,slope,offset=surface_projection(c,a,row(p/"coverage.tsv",n))
            distance=offset/np.where(c!=slope,c-slope,1)
            self.owner=(c>0)&(c<1)&(distance>.08)&(distance<E[5])
            self.accepted=self.owner&native
            self.front=self.owner&(distance+np.maximum(.015,.001*z)<z)
            self.fxUV,self.fxZ,self.fxVisible=project(unproject(x,y,distance,E),E)
            self.keys.update(dict(effect_z=count(self.changed&self.owner),
                effect_noz=count(self.changed&~self.owner),effect_front=count(self.changed&self.front),
                effect_accepted=count(self.changed&self.accepted),effect_nearer=count(self.changed&self.front&~self.accepted)))
        self.results={}

    def measure(self,root,tag,tiles):
        r=self.r
        product=lambda suffix:root/r["id"]/f'{r["pose"]:02d}-0-recheck-{tag}{suffix}'
        disp=image(product(".ppm"))
        if disp.shape!=self.native.shape: raise ValueError("size mismatch")
        depth=flat(product(".f32"),disp.shape)
        test=classifier(self.uv,self.eye_z,depth)
        match,near,inner,sy,sx=test
        out=self.keys.copy()
        out["tag"]=tag
        report_coverage(out,"recovered_",self.visible,test)
        initially=self.native_test[0]
        out["lost_mesh"]=count(self.visible&initially&~match&~near)
        out["repaired"]=count(self.visible&~initially&~self.native_test[1]&match)
        y,x=self.y,self.x
        rgb=disp[sy,sx].astype(np.int16)
        true=self.world[y,x].astype(np.int16)
        delta=magnitude(true,rgb)
        compare=self.visible&self.unchanged&inner&self.smooth
        self.results[tag]=(depth,disp,compare,rgb-true,match,near)
        record_error(out,"colour_",delta[compare])
        record_error(out,"detail_",delta[self.visible&self.unchanged&inner&~self.smooth])
        record_error(out,"light_",delta[compare&self.reference_test[2]])
        record_error(out,"unmeshed_",delta[compare&~initially])
        out["black"]=count(compare&(rgb.max(axis=1)<5)&(true.max(axis=1)>40))
        record_tiles(r,tag,tiles,x,y,self.E,compare,delta,"opaque")
        record_tiles(r,tag,tiles,x,y,self.E,self.visible,((~match&~near)*255),"gap")
        if self.owner is not None:
            split=product("-clean.ppm").is_file()
            out["resplit"]=int(split)
            clean=image(product("-clean.ppm")) if split else self.clean
            residual=product("-particle-depth.f32") if split else self.src("particle-depth.f32")
            if residual.is_file():
                particles=flat(residual,self.world.shape)[y,x]
                resolved=(particles>0)&(particles<1)
                owned=self.changed&self.front&self.accepted
                out["double_owner"]=count(owned&resolved)
                out["fallback"]=count(self.changed&self.front&~self.accepted&resolved)
                out["fallback_absent"]=count(self.changed&self.front&~self.accepted&~resolved)
                out["unresolved"]=count(self.changed&~self.owner&~resolved)
                out["unresolved_bright"]=count(self.changed&~self.owner&~resolved&
                    ((self.after[y,x].astype(int)-self.before[y,x]).max(axis=1)>48))
                # If the front material has an owner, the ungraded background
                # must remain the incident colour, even for dark subtractive FX.
                leak=magnitude(clean[y,x],self.before[y,x])
                record_error(out,"receiver_",leak[owned])
                record_tiles(r,tag,tiles,x,y,self.E,self.changed&~self.owner&~resolved,
                             magnitude(self.after[y,x],self.before[y,x]),"unowned")
        return out

    def pair(self,tag0,tag1):
        _,_,a,err_a,hit_a,near_a=self.results[tag0]
        _,_,b,err_b,hit_b,near_b=self.results[tag1]
        valid=a&b
        common=self.visible&~near_a&~near_b
        out=dict(id=self.r["id"],pose=self.r["pose"],scene=self.keys["scene"],base=tag0,new=tag1,
                 eligible=count(common),gap_added=count(common&hit_a&~hit_b),gap_fixed=count(common&~hit_a&hit_b),
                 excluded_added=count(self.visible&~near_a&near_b),excluded_removed=count(self.visible&near_a&~near_b))
        a=np.abs(err_a[valid]).max(1); b=np.abs(err_b[valid]).max(1)
        record_error(out,"base_",a)
        record_error(out,"new_",b)
        out["improved"]=count(b+8<a)
        out["regressed"]=count(a+8<b)
        return out

    def temporal(self,prior,tag):
        if len(self.C)<11 or len(prior.C)<11: return
        dt=self.C[10]-prior.C[10]
        if dt<=0 or dt>2000 or self.E[2]<=prior.E[2]: return
        moved=change_camera(prior.p,prior.C,self.C)
        uv,z,common=project(moved,self.E,False)
        _,_,interior,y,x=classifier(uv,z,self.depth,self.E[5])
        rgb=self.world[y,x].astype(np.int16)
        visible=common&interior&prior.results[tag][2]
        stable=visible&(magnitude(prior.world[prior.y,prior.x],rgb)<=6)
        stable&=magnitude(self.before[y,x],self.after[y,x])<=6
        uv,z,common=project(moved,self.E)
        depth,disp,_,_,_,_=self.results[tag]
        hit,near,inner,ey,ex=classifier(uv,z,depth)
        measurable=stable&common
        valid=measurable&inner
        residual=disp[ey,ex].astype(np.int16)-rgb
        diff=magnitude(residual,prior.results[tag][3])
        out=dict(id=self.r["id"],prev=prior.r["id"],tag=tag,dt=int(dt),
                 stable=count(measurable),nearer=count(measurable&near),
                 exposed=count(measurable&~hit&~near))
        record_error(out,"pulse_",diff[valid])
        return out

def save(dest,rows):
    keys=dict.fromkeys(k for r in rows for k in r)
    with dest.open('w',encoding='utf-8',newline='') as f:
        writer=csv.DictWriter(f,fieldnames=list(keys))
        writer.writeheader()
        writer.writerows(rows)

def summarise(rows):
    skip={"pose","seq","captured_ms","path","shift_m","dt"}
    answer=Counter()
    for r in rows:
        for k,v in r.items():
            if k not in skip and not k.endswith("p95") and type(v) is int: answer[k]+=v
    summaries=dict(answer)
    summaries['cases']=len(rows)
    for name,d in answer.items():
        if name.endswith('_n') and d:
            summaries[name[:-1]+'mean']=round(answer[name[:-1]+'sum']/d,4)
    return summaries

from StudyWorld import manifest_cases, select

def compare(root,tags,report,columns=320,partial=False,subset=None):
    datasets={}
    for tag in tags:
        if not re.fullmatch('[A-Za-z0-9_]+',tag): raise ValueError("invalid tag")
        rows=select(manifest_cases(root/f"study-{tag}.json"),subset)
        done={r["id"] for line in (root/f"study-{tag}.jsonl").read_text().splitlines()
              if (r:=json.loads(line))["ok"]}
        if not partial and any(r["id"] not in done for r in rows):
            raise ValueError(f"incomplete study {tag}. --partial allows explicit partial results")
        datasets[tag]={r["id"]:r for r in rows if r["id"] in done}
    ids=set.intersection(*(set(d) for d in datasets.values()))
    if not ids: raise ValueError("no shared cases")
    cases=[datasets[tags[0]][i] for i in ids]
    for r in cases:
        if any(r!=d[r["id"]] for d in datasets.values()): raise ValueError("mismatched manifests")
    report.mkdir(parents=True,exist_ok=True)
    ordered=sorted(cases,key=lambda r:(r["input"],r["pose"]))
    totals,regions,pairs,motion=[],[],[],[]
    prior=None
    for i,r in enumerate(ordered,1):
        s=Sample(r,columns)
        for tag in tags:
            totals.append(s.measure(root,tag,regions))
            if prior and prior.r['input']==r['input']:
                row_=s.temporal(prior,tag)
                if row_: motion.append(row_)
            if tag!=tags[0]: pairs.append(s.pair(tags[0],tag))
        if i%25==0 or i==len(ordered): print(f"{i} / {len(ordered)}",flush=True)
        prior=s
    for name,rows in [('frames',totals),('tiles',regions),('paired',pairs),('motion',motion)]:
        save(report/f'{name}.csv',rows)
    data=dict(grid_columns=columns,shared=len(ids),partial=partial,counts={t:len(d) for t,d in datasets.items()},
              per_tag={tag:summarise([r for r in totals if r["tag"]==tag]) for tag in tags},
              motion={tag:summarise([r for r in motion if r["tag"]==tag]) for tag in tags},
              paired={tag:summarise([r for r in pairs if r["new"]==tag]) for tag in tags[1:]})
    (report/'comparison.json').write_text(json.dumps(data,indent=2))
    return data

if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tag",action="append",required=True)
    ap.add_argument("--out",type=Path,required=True,help="directory of study outputs")
    ap.add_argument("--report",type=Path,required=True)
    ap.add_argument("--columns",type=int,default=320)
    ap.add_argument("--partial",action="store_true")
    ap.add_argument("--subset",type=Path,help="A manifest of required test poses")
    args=ap.parse_args()
    if not 32<=args.columns<=1024: ap.error("use 32 to 1024 columns")
    if len(set(args.tag))!=len(args.tag): ap.error("duplicate tag")
    compare(args.out,args.tag,args.report,args.columns,args.partial,args.subset)
