"""Test refraction separation using the subset of archived eye samples
that wrote a nearer depth AND changed colour in the actual refractive pass.
No assumption about water level, RGB tint or shader name. No holes are
filled in this offline witness. Empty pixels are negative controls.
Run after StudyWorld.py --split. Requires Python 3.10 and numpy.
"""
from __future__ import annotations
import argparse
import json
import re
import shutil
import numpy as np
from pathlib import Path
from CompareWorld import image, flat, row, magnitude, count, save, summarise
from StudyWorld import check_storage, data_folder, replay

def input_file(r,key):
    return Path(r['input'])/f"{r['pose']:02d}-0-{key}"

def product(root,r,tag,suffix):
    return root/r['id']/f"{r['pose']:02d}-0-recheck-{tag}{suffix}"

def witness(r,root,base):
    src=lambda name:input_file(r,name)
    e=row(Path(r['input'])/'eyes.tsv',r['pose'],0)
    zfar=e[5]
    after=image(src('refracted.ppm'))
    before=image(src('recovered.ppm'))
    h,w=before.shape[:2]
    if after.shape!=before.shape: raise ValueError("eye colour size mismatch")
    depth=flat(src("refracted-depth.f32"),before.shape)
    opaque=flat(src("native-depth.f32"),before.shape)
    previous=flat(product(root,r,base,".f32"),before.shape)
    scene=image(src("world.ppm"))
    dh,dw=scene.shape[:2]
    d=flat(src("depth.f32"),scene.shape)
    # Reject depth-only changes in recovery, and ordinary mesh fragments.
    # The after-pass depth must be closer than both a cold reconstruction
    # and the captured pre-recovery native z. Strict margin on silhouettes.
    ok=(depth>1.e-5)&(depth<=1)&(depth>np.maximum(previous,opaque)*1.003+2.e-7)
    y,x=np.nonzero(ok)
    delta=magnitude(before[y,x],after[y,x])>4
    y,x=y[delta],x[delta]
    z=.08/depth[y,x]
    xy=np.column_stack((e[17]+(x+.5)/w*(e[18]-e[17]),e[20]+(y+.5)/h*(e[19]-e[20]),-np.ones(len(x))))
    v=xy*z[:,None]
    q=e[10:13]
    p=e[14:17]+v+2*np.cross(q,np.cross(q,v)+e[13]*v)
    near=-p[:,2]
    uv=.5+p[:,:2]*[.5/e[6],-.5/e[7]]/np.maximum(near[:,None],1.e-6)
    valid=(near>.08)&(near<.998*zfar)&np.all((uv>=0)&(uv<1),axis=1)
    dx,dy=(uv[valid]*[dw,dh]).astype(int).T
    near=near[valid]
    in_front=(d[dy,dx]*zfar>near+.01)
    dst=np.zeros((dh,dw),dtype="<f4")
    # Only direct evidence. Grain is expected in this synthetic coverage
    # mask because the saved eye was substantially lower resolution.
    np.maximum.at(dst,(dy[in_front],dx[in_front]),.08/near[in_front])
    return dst,len(x)

def metrics(r,root,base,tag):
    frame=image(input_file(r,"before.ppm"))
    raw=image(input_file(r,"after.ppm"))
    m=flat(product(root,r,tag,"-witness.f32"),frame.shape)
    measured=m>0
    a=image(product(root,r,base,"-clean.ppm"))
    b=image(product(root,r,tag,"-clean.ppm"))
    changed=0
    leaks=0
    affected=0
    stayed=0
    count_nonzero=0
    wrong=0
    for start in range(0,len(a),128):
        j=slice(start,start+128)
        diff=lambda f,g:magnitude(f[j].reshape(-1,3),g[j].reshape(-1,3))
        scope=measured[j].ravel()
        changed+=count(diff(b,a)>0)
        wrong+=count((~scope)&(diff(b,a)>0))
        useful=scope&(diff(raw,frame)>6)
        affected+=count(useful)
        leaks+=count(useful&(diff(a,frame)>6))
        stayed+=count(useful&(diff(b,frame)>6))
        count_nonzero+=count(scope)
    opaque=flat(product(root,r,base,".f32"),image(product(root,r,base,".ppm")).shape)
    test=flat(product(root,r,tag,".f32"),opaque.shape)
    return dict(id=r["id"],src="/".join(Path(r['input']).parts[-3:]),pose=r["pose"],measured=count_nonzero,
                changed=changed,unrelated_change=wrong,visible_change=affected,leak_before=leaks,leak_after=stayed,
                eye_depth_change=count(test!=opaque))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out',required=True,type=Path)
    p.add_argument('--exe',required=True,type=Path)
    p.add_argument('--tag',required=True)
    p.add_argument('--base',required=True)
    p.add_argument('--limit-gb',type=float,default=25)
    a=p.parse_args()
    if any(not re.fullmatch("[A-Za-z0-9_]+",t) for t in [a.tag,a.base]) or a.tag==a.base:
        p.error("distinct simple tags required")
    root=data_folder(a.out)
    records=json.loads((root/f"study-{a.base}.json").read_text())
    if records["mode"]!="--study-split": p.error("use a --split baseline")
    used=sum(k.stat().st_size for k in root.rglob("*") if k.is_file())
    limit=int(1.e9*a.limit_gb)
    cases=[]
    for r in records["cases"]:
        if any(not input_file(r,t).is_file() for t in ["refracted.ppm","recovered.ppm","refracted-depth.f32"]):
            continue
        if not re.fullmatch('[0-9a-f]{20}',r["id"]) or not 0<=r["pose"]<=99: p.error("invalid manifest")
        mask,n=witness(r,root,a.base)
        dest=product(root,r,a.tag,"-witness.f32")
        if dest.exists():
            if not np.array_equal(flat(dest,mask.shape),mask): raise ValueError("use a new witness tag")
        else:
            if used+mask.nbytes>limit or shutil.disk_usage(root).free<mask.nbytes+(100<<30):
                raise RuntimeError("evidence storage budget")
            if dest.parent.resolve().parent!=root: raise ValueError("mask outside study")
            check_storage(a.exe,dest.parent,mask.nbytes+4096)
            with dest.open("xb") as f: mask.tofile(f)
            used+=mask.nbytes
        cases.append(r)
    if not cases: p.error("no captures with recorded refraction")
    print(f"{len(cases)} qualified frames",flush=True)
    replay(a.exe,cases,root,a.tag,"--study-witness",limit)
    results=[metrics(r,root,a.base,a.tag) for r in cases]
    save(root/f"readers-{a.tag}.csv",results)
    summary=summarise(results)
    print(summary,flush=True)
    (root/f"readers-{a.tag}.json").write_text(json.dumps(summary,indent=2))
    if summary["unrelated_change"] or summary["leak_after"] or summary["eye_depth_change"]:
        raise RuntimeError("check witness boundary")
if __name__=="__main__": main()
