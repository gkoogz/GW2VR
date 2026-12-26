# hfalign.py take...: for running takes. Fits how far along its way each pair lies from where its recorded eye says (depth only), corrects it and judges the light again.
import sys,warnings,numpy as np; warnings.simplefilter('ignore')
from hfjudge import *
from take import Take
from detect import carry
def miss(t,i,j,o):
    k=t.eye[j].copy(); t.eye[j,6]+=o
    try:
        g=(slice(4,None,12),slice(4,None,12)); x,y,w=(np.asarray(q).reshape(t.h,t.w)[g] for q in carry(t,i,j)); box=(x>1)&(y>1)&(x<t.w-2)&(y<t.h-2)&(t.z(i)[g]>1e-7)
        zj=t.z(j)[np.round(np.where(box,y,0)).astype(int),np.round(np.where(box,x,0)).astype(int)]; want=.08/np.maximum(w,1e-6)
        return np.mean(np.minimum(np.abs(zj/np.maximum(want,1e-9)-1),.05)[box]) if box.any() else 1
    finally: t.eye[j]=k
def fit(t,i,j):
    c=np.arange(-.6,.61,.05); o=c[np.argmin([miss(t,i,j,v) for v in c])]; f=o+np.arange(-.04,.041,.01); return f[np.argmin([miss(t,i,j,v) for v in f])]
def go(n):
    t=Take(n); t.eye=t.eye.copy(); K=kinds(t); off=[0]; e0=t.eye.copy()
    for i in range(1,t.n): off.append(fit(t,i,i-1)) # where i-1 would have to be, against i
    off=np.array(off); L=[]
    for i in range(1,t.n-1):
        if K[i]=='unknown' or not t.adjacent[i]: continue
        t.eye[i-1,6]=e0[i-1,6]+off[i]; D,far,st=step(t,i,i-1); t.eye[i-1]=e0[i-1]
        t.eye[i+1,6]=e0[i+1,6]-off[i+1]; E,_,_=step(t,i,i+1); t.eye[i+1]=e0[i+1]
        both=np.isfinite(D[...,0])&np.isfinite(E[...,0]); m=np.nan_to_num(np.minimum(np.abs(D),np.abs(E))*(np.sign(D)==np.sign(E))).max(2); ok=np.isfinite(D[...,0]); v=np.nanmax(np.abs(D),2)
        L.append((('world','again','read').index(K[i]),(v[ok]>6).mean()*100,v[ok].mean(),(m[both]>6).mean()*100,st.sum()/max(1,far.sum())*100,off[i]*100))
    return n,np.array(L,float).reshape(-1,6)
if __name__=='__main__':
    with ProcessPoolExecutor(4) as ex:
        for n,L in ex.map(go,sys.argv[1:]):
            print(f'{n}: off by over 5 cm in {(abs(L[:,5])>5).sum()} of {len(L)} pairs: '+' '.join(f'{i+1}:{o:+.0f}' for i,o in enumerate(L[:,5]) if abs(o)>5))
            for k,nm in enumerate(('world','again','read')):
                q=L[L[:,0]==k]
                if len(q): print(f'   {nm:5s} {len(q):2d} pairs | light moves over 6 steps at {q[:,1].mean():.2f}% (median {np.median(q[:,1]):.2f}, worst {q[:,1].max():.1f}), mean {q[:,2].mean():.2f} | flash {q[:,3].mean():.3f}% (worst {q[:,3].max():.2f}) | stuck {q[:,4].mean():.2f}% (worst {q[:,4].max():.1f})',flush=True)
