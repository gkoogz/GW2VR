# hfjudge.py TAG [t|l]: judges halfmove2 takes TAG{t,l}{a,b}-{0,1}. What the soft light of a fixed place does from one pair to the next (both eye poses and depth known), sorted by what happens to the estimates in that pair:
# world = first pair of a scene, again = made again within it (the 1.98 degree / 3 cm rule, worked out from the eye poses), read = only read. Way 0 (half-estimates off) is sorted by the same rule though nothing is made again there.
# flash = a place that leaves and comes back within three pairs. stuck = a place that should have moved by over 3 px and fits its old spot on the screen better than its right one.
import sys,os,numpy as np
from concurrent.futures import ProcessPoolExecutor
from scipy.ndimage import map_coordinates,gaussian_filter,maximum_filter,minimum_filter,label
from PIL import Image
from take import ROOT, result_dir
ST=3; S=result_dir()
def kinds(t):
    out=[];last=None
    for i in range(t.n):
        if not i or t.change[i-1]<0:
            out.append('unknown');last=None;continue
        if t.change[i-1]==1: out.append('world');last=i;continue
        if last is None: out.append('unknown');continue
        a,b=t.eye[i],t.eye[last]
        if abs((a[:4]*b[:4]).sum())<=.99985 or np.linalg.norm(a[4:7]-b[4:7])>=.03: out.append('again');last=i
        else: out.append('read')
    return out
def step(t,i,j):
    """soft difference of the places of pair i to pair j on a grid of every third pixel, where they are the same surface; and stuck places"""
    from detect import carry
    g=(slice(1,None,ST),slice(1,None,ST)); x,y,w=(np.asarray(q).reshape(t.h,t.w)[g] for q in carry(t,i,j))
    zi=t.z(i);zj=t.z(j);d=zi[g];sky=d<=1e-7; box=(x>1)&(y>1)&(x<t.w-2)&(y<t.h-2)
    xf=np.floor(np.where(box,x,1)).astype(int);yf=np.floor(np.where(box,y,1)).astype(int); want=np.where(sky,0,.08/np.maximum(w,1e-6)); gz=(maximum_filter(zi,3)-minimum_filter(zi,3))[g]; tol=.012*want+np.minimum(gz,.1*want)+1e-7
    ok=box.copy()
    for a in(0,1):
        for b in(0,1): ok&=np.abs(zj[yf+a,xf+b]-want)<=tol
    ok&=~sky; A=t.rgb(i).astype(np.float32);B=t.rgb(j).astype(np.float32)
    a=A[g];b=np.stack([map_coordinates(B[...,k],[np.where(box,y,0),np.where(box,x,0)],order=1) for k in range(3)],-1)
    m=gaussian_filter(ok.astype(np.float32),2.5); D=np.stack([gaussian_filter(np.where(ok,(a-b)[...,k],0),2.5)/np.maximum(m,1e-3) for k in range(3)],-1); D[~(ok&(m>.35))]=np.nan
    py,px=np.mgrid[1:t.h:ST,1:t.w:ST]; far=ok&(np.hypot(x-px,y-py)>3); right=gaussian_filter(np.abs(a-b).max(2),2.5); old=gaussian_filter(np.abs(a-B[g]).max(2),2.5)
    return D,far,far&(old+4<right)
def one(n):
    from take import Take
    t=Take(n);K=kinds(t);R=[];last=None;worst=(-1,)
    for i in range(1,t.n):
        if K[i]=='unknown': continue
        D,far,stuck=step(t,i,i-1); v=np.nanmax(np.abs(D),2) if np.isfinite(D).any() else np.zeros(D.shape[:2]); ok=np.isfinite(D[...,0]); v=np.where(ok,v,0); lab,k=label(v>6); blob=np.bincount(lab.ravel())[1:].max() if k else 0
        a,b=t.eye[i],t.eye[i-1]; turned=np.degrees(2*np.arccos(min(1,abs((a[:4]*b[:4]).sum()))))
        # A flash: this pair away from both neighbours, the same way. Asked at the same spot of the grid of the pair after it.
        flash=np.nan
        if i+1<t.n and t.adjacent[i]: E,_,_=step(t,i,i+1); both=np.isfinite(D[...,0])&np.isfinite(E[...,0]); m=np.minimum(np.abs(D),np.abs(E))*(np.sign(D)==np.sign(E)); flash=(np.nan_to_num(m).max(2)[both]>6).mean()*100 if both.any() else np.nan
        R.append((('world','again','read').index(K[i]),(v[ok]>6).mean()*100 if ok.any() else 0,v[ok].mean() if ok.any() else 0,blob*ST*ST,flash,stuck.sum()/max(1,far.sum())*100,turned))
        if K[i]=='again' and blob>worst[0]: worst=(blob,i,np.unravel_index(np.argmax(lab==1+np.argmax(np.bincount(lab.ravel())[1:])),lab.shape) if k else (0,0),v)
    if worst[0]>=0:
        _,i,(cy,cx),v=worst; Y=int(np.clip(cy*ST-150,0,t.h-400));X=int(np.clip(cx*ST-200,0,t.w-400)); im=[t.rgb(k)[Y:Y+400,X:X+400] for k in(i-1,i,min(i+1,t.n-1))]; d=np.asarray(Image.fromarray(np.clip(v*12,0,255).astype(np.uint8)).resize((t.w,t.h)))[Y:Y+400,X:X+400]
        Image.fromarray(np.concatenate(im+[np.repeat(d[...,None],3,2)],1).astype(np.uint8)).save(f'{S}hf-{n}.png')
    return np.array(R,float).reshape(-1,7)
if __name__=='__main__':
    tag=sys.argv[1]; T=str(ROOT)+os.sep
    for mv in (sys.argv[2] if len(sys.argv)>2 else 'tlr'):
        N=[(v,r,f'{tag}{mv}{r}-{v}') for v in(0,1) for r in('','a','b') if os.path.exists(f'{T}{tag}{mv}{r}-{v}.txt')]
        if not N: print(mv,'no takes');continue
        with ProcessPoolExecutor(4) as ex: Q=dict(zip([(v,r) for v,r,_ in N],ex.map(one,[n for *_,n in N])))
        print({'t':'turning','l':'leaning','r':'running'}[mv])
        for k,nm in enumerate(('world','again','read')):
            for v in(0,1):
                for r in('','a','b'):
                    if (v,r) not in Q: continue
                    q=Q[v,r];q=q[q[:,0]==k]
                    if len(q): print(f'   {nm:5s} half {v}{r}: {len(q):3d} pairs, turned {np.median(q[:,6]):.1f} deg each | light moves over 6 steps at {q[:,1].mean():.2f}% of places (worst pair {q[:,1].max():.1f}), mean {q[:,2].mean():.2f} | largest patch {np.median(q[:,3]):.0f} px, worst {q[:,3].max():.0f} | flash {np.nanmean(q[:,4]):.2f}% (worst {np.nanmax(q[:,4]):.2f}) | stuck {np.nanmean(q[:,5]):.2f}%',flush=True)
