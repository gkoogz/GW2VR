"""Check stereo reflection geometry against the independent source attachment.

The input is a saved GW2 mirror, its already-resolved oblique guide and the
scene's original native and refractive depth. Score projected landmarks only
where the eye sees a measured water sheet. Score the entire sheet separately
to expose black gaps, including regions where the archive lacks sky data.
The final game water shader and its animated distortion are outside this test.
"""
from __future__ import annotations
import argparse
import json
from pathlib import Path
import re
import numpy as np
from scipy.ndimage import maximum_filter,minimum_filter
from CompareWorld import row, image, flat, project, camera, count, save, record_error, summarise
from CompareMotion import eye_point
from StudyWorld import manifest_cases

def rgb(a,x,y):
    h,w=a.shape[:2]
    x=x.clip(0,w-1); y=y.clip(0,h-1)
    i=x.astype(int); j=y.astype(int)
    u=np.minimum(i+1,w-1);v=np.minimum(j+1,h-1)
    fx=(x-i)[:,None];fy=(y-j)[:,None]
    return (a[j,i]*(1-fx)+a[j,u]*fx)*(1-fy)+(a[v,i]*(1-fx)+a[v,u]*fx)*fy

class Reflection:
    def __init__(self,r):
        self.r=r
        base=Path(r['input']);n=r['pose']
        self.file=lambda s:base/f"{n:02d}-0-{s}"
        self.e=e=row(base/'eyes.tsv',n,0)
        self.c=c=row(base/'camera.tsv',n)
        self.mirror=img=image(self.file('mirror.ppm'))
        self.src=image(self.file('mirror-source.ppm'))
        self.h,self.w=h,w=img.shape[:2]
        if (h<6 or w<6 or tuple(self.src.shape[:2])!=(e[4],e[3]) or c[1]<=.15):
            raise ValueError("invalid reflected scene")
        def depth(stem): return flat(self.file(stem+'-depth.f32'),img.shape)
        before=depth("native");after=depth("refracted")
        hit=(after>before+1e-6)&(after<=1)&(before>=0)
        y,x=np.where(hit)
        at=eye_point(x,y,.08/after[y,x],e,w,h)
        # The mirror has an inverted vertical texture address, unlike
        # the main desktop and eye colour. Identify the plane in metres.
        up=camera(c)[0][:,1]
        height=c[1]+at@up
        hit[y,x]=abs(height)<.1
        self.water=hit[::-1]
        guide=depth('mirror')
        gy,gx=np.where((guide>0)&(guide<=1))
        ray=np.column_stack((((gx+.5)*2/w-1)*e[6],((gy+.5)*2/h-1)*e[7],-np.ones_like(gy)))
        scale=.9/np.sqrt(1+e[6]**2+e[7]**2)
        den=(guide[gy,gx]-1)/scale-ray@up
        dist=c[1]/np.maximum(den,1.e-8)
        points=ray*dist[:,None]
        uv,z,inside=project(points,e)
        sx=uv[:,0]*w-.5;sy=(1-uv[:,1])*h-.5
        ix=(sx+.5).astype(int).clip(0,w-1);iy=(sy+.5).astype(int).clip(0,h-1)
        field=np.zeros((h,w),np.float32); field[gy,gx]=dist
        # Erode depth silhouettes and independently flag texture gradients.
        consistent=(minimum_filter(field,5)[gy,gx]>.95*dist)&(maximum_filter(field,5)[gy,gx]<1.05*dist)
        visible=inside&self.water[iy,ix]&(dist>.08)&(dist<e[5])&(sx>2)&(sy>2)&(sx<w-3)&(sy<h-3)
        self.sx=sx[visible];self.sy=sy[visible]
        self.ix=ix[visible];self.iy=iy[visible]
        self.stable=consistent[visible]
        self.dx=(gx[visible]+.5)*e[3]/w-.5
        self.dy=(gy[visible]+.5)*e[4]/h-.5
        self.target=rgb(self.src,self.dx,self.dy)
        self.defined=self.target.max(axis=1)>10
        self.flat=self.defined&self.stable
        for dx,dy in [(-1,0),(1,0),(0,-1),(0,1)]:
            colour=rgb(self.src,self.dx+dx,self.dy+dy)
            self.flat&=np.max(abs(colour-self.target),axis=1)<16
        self.dist=dist[visible];self.field=field
        self.gy=gy[visible];self.gx=gx[visible]
        self.box=None

    def integrate(self,owner,divisions=5):
        # Evaluate the eye pixel at many independent sub-rays. Construct
        # the plane normal directly from the 3D positions of neighbours,
        # not the shader's gradient approximation or its texture weights.
        w,h,e=self.w,self.h,self.e
        screen=np.flatnonzero(self.water&(owner>0))
        rng=np.random.default_rng(5797)
        if len(screen)>16000: screen=rng.choice(screen,size=16000,replace=False)
        y,x=screen//w,screen%w
        index=owner[y,x]&((1<<(w*h-1).bit_length())-1)
        j=(index//w).astype(int);i=(index%w).astype(int)
        ok=(i>=2)&(i<w-2)&(j>=2)&(j<h-2)
        ok&=minimum_filter(self.field,5)[j,i]>.96*self.field[j,i]
        ok&=maximum_filter(self.field,5)[j,i]<1.04*self.field[j,i]
        y,x,j,i=(v[ok] for v in (y,x,j,i))
        def at(i,j):
            return self.field[j,i,None]*np.column_stack((((i+.5)*2/w-1)*e[6],((j+.5)*2/h-1)*e[7],-np.ones_like(i)))
        x1=at(i+1,j);x0=at(i-1,j);y1=at(i,j+1);y0=at(i,j-1)
        mid=at(i,j)
        norm=np.cross(x1-x0,y1-y0)
        norm/=np.maximum(1.e-9,np.linalg.norm(norm,axis=1))[:,None]
        dot=lambda a,b:(a*b).sum(axis=1)
        ok=np.ones(len(i),bool)
        for test in (x1,x0,y1,y0):
            ok&=abs(dot(test-mid,norm))<.0007*self.field[j,i]
        length=dot(mid-e[14:17],norm)
        value=np.zeros((len(i),3))
        q=e[10:13]
        def ray(dx,dy):
            a=np.column_stack((e[17]+(e[18]-e[17])*(x+.5+dx)/w,
                               e[19]+(e[20]-e[19])*(y+.5+dy)/h,-np.ones_like(i)))
            return a+2*np.cross(q,np.cross(q,a)+e[13]*a)
        center=ray(0.,0.)
        sx=ray(1.,0.)-center;sy=ray(0.,1.)-center
        for di in range(divisions):
            for dj in range(divisions):
                direction=center+sx*((di+.5)/divisions-.5)+sy*((dj+.5)/divisions-.5)
                denom=dot(direction,norm)
                d=length/np.where(abs(denom)>.001,denom,1.)
                hit=e[14:17]+d[:,None]*direction
                ok&=(abs(denom)>.001)&(d>.08)&(hit[:,2]<-.08)
                uv=.5+.5*hit[:,:2]/np.maximum(.08,-hit[:,2,None])/e[6:8]
                ok&=np.all(abs(uv*[w,h]-.5-np.column_stack((i,j)))<=1.9,axis=1)
                xy=uv*e[3:5]-.5
                value+=rgb(self.src,xy[:,0],xy[:,1])
        self.box=(y[ok],x[ok],value[ok]/(divisions*divisions),owner[y[ok],x[ok]])

    def measure(self,tag,out,owner=None):
        if out.shape!=self.mirror.shape: raise ValueError("changed reflection dimensions")
        a=rgb(out,self.sx,self.sy)
        err=np.rint(np.max(abs(a-self.target),axis=1)).astype(int)
        p=self.r
        rec=dict(id=p['id'],scene=Path(p['input']).name,tag=tag,pose=p['pose'],
                 water=count(self.water),undefined=count(~self.defined),
                 total_black=count(out[self.water].max(axis=1)<=2))
        masks=dict(defined=self.defined,interior=self.defined&self.stable,flat=self.flat,
                   edge=self.defined&~self.stable)
        if owner is not None:
            w,h=self.w,self.h
            if owner.shape!=(h,w): raise ValueError("wrong owner dimensions")
            live=owner[self.iy,self.ix]>0
            address=owner[self.iy,self.ix]&((1<<(w*h-1).bit_length())-1)
            if np.any(address>=w*h): raise ValueError("invalid owner index")
            z=self.field[address//w,address%w]
            matched=live&(abs(z-self.dist)<.03*self.dist)
            masks.update(visible=self.flat&matched,blocked=self.defined&live&(z<.97*self.dist),
                         absent=self.defined&~live,wrong=self.flat&live&~matched)
            rec["owned_water"]=count(self.water&(owner>0))
            rec["black_owned_water"]=count(self.water&(owner>0)&(out.max(axis=2)<=2))
            rec["black_on_defined"]=count(self.defined&(a.max(axis=1)<=2))
            rec["black_on_matched"]=count(self.defined&matched&(a.max(axis=1)<=2))
            actual=self.mirror[owner>0].astype(int)
            candidate=out[owner>0].astype(int)
            rec["ownership_pixels"]=len(actual)
            rec["unchanged_owner_pixels"]=count(np.all(actual==candidate,axis=1))
            if self.box is None: self.integrate(owner)
            ys,xs,truth,initial=self.box
            rec["footprint_owner_changes"]=count(initial!=owner[ys,xs])
            dist=np.max(abs(out[ys,xs].astype(float)-truth),axis=1)
            record_error(rec,"footprint_",np.rint(dist).astype(int))
            rec["footprint_over8"]=count(dist>8)
            rec["footprint_over16"]=count(dist>16)
        for k,m in masks.items():
            record_error(rec,k+"_",err[m])
            rec[k+"_over16"]=count(err[m]>16)
        return rec

def run(root,tags,folder):
    rows=[];specs=None
    for tag in tags:
        if not re.fullmatch(r'[A-Za-z0-9_]+',tag) or tag in ("recorded","angular"): raise ValueError("tag")
        name=root/f"study-{tag}.json"
        if json.loads(name.read_text())["mode"]!="--study-mirror": raise ValueError("use StudyWorld --mirror")
        cases=manifest_cases(name)
        if specs is None: specs=cases
        if cases!=specs: raise ValueError("mismatched reflection replay")
    for r in specs:
        scene=Reflection(r)
        rows.append(scene.measure("recorded",scene.mirror))
        a=scene.file("mirror-angular.ppm")
        if a.exists(): rows.append(scene.measure("angular",image(a)))
        for tag in tags:
            base=root/r["id"]/f"{r['pose']:02d}-0-recheck-{tag}"
            owner=np.fromfile(str(base)+"-owner.u32",dtype="<u4").reshape(scene.h,scene.w)
            rows.append(scene.measure(tag,image(base.with_suffix(".ppm")),owner))
    folder.mkdir(parents=True,exist_ok=True)
    fields=list(dict.fromkeys(k for r in rows for k in r))
    save(folder/'reflections.csv',[{k:r.get(k,"") for k in fields} for r in rows])
    report={k:summarise([r for r in rows if r['tag']==k]) for k in sorted(set(r['tag'] for r in rows))}
    (folder/'reflections.json').write_text(json.dumps(report,indent=2))
    return report

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--report',type=Path,required=True)
    p.add_argument('--tag',action='append',required=True)
    a=p.parse_args()
    if len(a.tag)!=len(set(a.tag)): p.error("duplicate tag")
    for tag,r in run(a.out,a.tag,a.report).items():
        print(tag,r['cases'],r['defined_n'],r['defined_mean'],r['defined_over16'],r['flat_n'],r['flat_mean'],r['flat_over16'])
