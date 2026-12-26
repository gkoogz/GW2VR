# lejudge.py take...: running takes, near ground. How the soft light of a fixed place changes from pair to pair: within a world, and at a new one (told by the camera; the recorded scene number comes one pair late).
# The shift of each pair along the run is fitted from depth and taken out first (hfalign.fit). Changes in steps of 255. Near = under 10 m.
import sys,warnings,numpy as np; warnings.simplefilter('ignore')
from hfjudge import *
from hfalign import fit
from take import Take
def go(n):
    t=Take(n); t.eye=t.eye.copy(); e0=t.eye.copy(); new=np.r_[-1,t.change]; L=[]; W={0:(-1,),1:(-1,)}; off=[0]+[fit(t,i,i-1) for i in range(1,t.n)]
    for i in range(1,t.n-1):
        if new[i]<0 or not t.adjacent[i]: continue
        t.eye[i-1,6]=e0[i-1,6]+off[i]; D,_,_=step(t,i,i-1); t.eye[i-1]=e0[i-1]; t.eye[i+1,6]=e0[i+1,6]-off[i+1]; E,_,_=step(t,i,i+1); t.eye[i+1]=e0[i+1]
        ok=np.isfinite(D[...,0]); z=t.z(i)[1::ST,1::ST]; near=ok&(z>.008); v=np.where(ok,np.nanmax(np.abs(D),2),0); s=np.where(ok,D.mean(2),0)
        m=np.nan_to_num(np.minimum(np.abs(D),np.abs(E))*(np.sign(D)==np.sign(E))).max(2); both=near&np.isfinite(E[...,0]); lab,k=label((v>6)&near); blob=np.bincount(lab.ravel())[1:].max()*ST*ST if k else 0
        if near.sum()<500: continue
        L.append((new[i],v[near].mean(),(v[near]>4).mean()*100,(v[near]>8).mean()*100,s[near].mean(),blob,(m[both]>4).mean()*100 if both.any() else 0,off[i]*100,near.mean()*100))
        if blob>W[new[i]][0]: W[new[i]]=(blob,i,np.unravel_index(np.argmax(lab==1+np.argmax(np.bincount(lab.ravel())[1:])),lab.shape) if k else (0,0),v)
    for kd in(0,1):
        if W[kd][0]<0: continue
        _,i,(cy,cx),v=W[kd]; Y=int(np.clip(cy*ST-150,0,t.h-400));X=int(np.clip(cx*ST-200,0,t.w-400)); d=np.asarray(Image.fromarray(np.clip(v*12,0,255).astype(np.uint8)).resize((t.w,t.h)))[Y:Y+400,X:X+400]
        Image.fromarray(np.concatenate([t.rgb(q)[Y:Y+400,X:X+400] for q in(i-1,i,i+1)]+[np.repeat(d[...,None],3,2)],1).astype(np.uint8)).save(f'{S}le-{n}-{"new" if kd else "within"}.png')
    return n,np.array(L,float).reshape(-1,9)
if __name__=='__main__':
    with ProcessPoolExecutor(4) as ex:
        for n,L in ex.map(go,sys.argv[1:]):
            print(f'{n}: near ground is {L[:,8].mean():.0f}% of the window; shifted by over 5 cm: {(abs(L[:,7])>5).sum()} of {len(L)} pairs')
            for k,nm in((0,'within a world'),(1,'at a new world')):
                q=L[L[:,0]==k]
                if not len(q): continue
                print(f'   {nm}: {len(q)} pairs | change mean {q[:,1].mean():.2f} | over 4 at {q[:,2].mean():.2f}% (worst pair {q[:,2].max():.1f}), over 8 at {q[:,3].mean():.2f}% ({q[:,3].max():.1f}) | whole ground brighter/darker by {np.abs(q[:,4]).mean():.2f} | largest patch {np.median(q[:,5]):.0f} px, worst {q[:,5].max():.0f} | there and back {q[:,6].mean():.3f}%',flush=True)
