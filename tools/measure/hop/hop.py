# hop.py take...: does the whole still scene change its place in the world when a new game picture arrives? Rigid fit (point to plane, robust) of the depth of pair i onto pair i-1, with the recorded poses. 0 = perfect.
import sys,numpy as np
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'light'))
from take import Take
S=6
def cloud(t,i):
    l,r,d,u=t.tangents(i); lo,hi=min(d,u),max(d,u); y,x=np.mgrid[2:t.h-2:S,2:t.w-2:S]; Z=t.z(i); z=Z[y,x]; m=np.where(z>1e-7,.08/np.maximum(z,1e-7),1e5)
    A,p=t.world(i); return p+(np.stack([l+(r-l)*(x+t.x+.5)/t.W,hi+(lo-hi)*(y+t.y+.5)/t.H,np.ones(m.shape)],-1)*m[...,None])@A,m
def fit(t,i,j):
    P,m=cloud(t,i); Q,mj=cloud(t,j); n=np.cross(np.roll(Q,-1,1)-Q,np.roll(Q,-1,0)-Q); ln=np.linalg.norm(n,axis=-1); n/=np.maximum(ln,1e-9)[...,None]
    e=np.maximum(np.abs(np.roll(mj,-1,1)-mj),np.abs(np.roll(mj,-1,0)-mj))<.06*mj; e[-1]=0; e[:,-1]=0
    A,p=t.world(j); l,r,d,u=t.tangents(j); lo,hi=min(d,u),max(d,u); c=p; k=(m>1)&(m<60); X=P[k]; R=np.eye(3); T=np.zeros(3); used=0
    for it in range(14):
        Y=(X-c)@R.T+c+T; q=(Y-p)@A.T; gx=((q[:,0]/q[:,2]-l)/(r-l)*t.W-t.x-.5-2)/S; gy=((q[:,1]/q[:,2]-hi)/(lo-hi)*t.H-t.y-.5-2)/S; ok=(gx>=0)&(gy>=0)&(gx<m.shape[1]-1.5)&(gy<m.shape[0]-1.5); a=(np.clip(gy,0,m.shape[0]-1)+.5).astype(int),(np.clip(gx,0,m.shape[1]-1)+.5).astype(int)
        N=n[a]; res=((Y-Q[a])*N).sum(1); dist=np.linalg.norm(Y-Q[a],axis=1); w=ok&e[a]&(dist<(1.2 if it<5 else .5)+.02*q[:,2]); 
        if w.sum()<800: return None
        sc=max(1.5*np.median(np.abs(res[w])),.004); g=w*1/(1+(res/sc)**2)/np.maximum(q[:,2],2); J=np.concatenate([np.cross(Y-c,N),N],1); H=(J*g[:,None]).T@J; H+=np.eye(6)*1e-6*np.trace(H); v=-np.linalg.solve(H,(J*g[:,None]).T@res); o=v[:3]; th=np.linalg.norm(o); K=np.array([[0,-o[2],o[1]],[o[2],0,-o[0]],[-o[1],o[0],0]]); dR=np.eye(3)+K+K@K/2; R=dR@R; T=dR@T+v[3:]; used=w.sum()
    ev=np.linalg.eigvalsh((N*g[:,None]).T@N); return np.degrees(np.arccos(np.clip((np.trace(R)-1)/2,-1,1))),T,used,np.median(np.abs(res[w])),ev[0]/ev[2]
if __name__=='__main__':
    for n in sys.argv[1:]:
        t=Take(n); cam=np.r_[0,np.linalg.norm(np.diff(t.cam[:,:3],axis=0),axis=1)]; new=[i for i in range(1,t.n) if t.change[i-1]==1]; old=[i for i in range(1,t.n) if t.change[i-1]==0][::7]
        unknown=[i for i in range(1,t.n) if t.adjacent[i-1] and t.change[i-1]<0]
        for nm,I in(('same picture',old),('new picture',new),('unknown',unknown)):
            if not I: continue
            R=[(i,fit(t,i,i-1)) for i in I]; R=[(i,r) for i,r in R if r]
            if not R: print(n,nm,'nothing to fit'); continue
            T=np.array([np.linalg.norm(r[1]) for _,r in R]); a=np.array([r[0] for _,r in R]); print('%-9s %-12s %2d fits: shift median %.3f m, 90%% %.3f, largest %.3f; turn median %.3f deg, largest %.2f'%(n,nm,len(R),np.median(T),np.percentile(T,90),T.max(),np.median(a),a.max()))
            if nm!='same picture':
                for k in np.argsort(-T)[:5]: i,r=R[k]; print('     pair %d (frame %d): %.3f m %s, turn %.2f deg, rest %.4f m, points %d, conditioning %.3f, game camera moved %.2f m'%(i,t.frame[i],T[k],r[1].round(3),r[0],r[3],r[2],r[4],cam[i]))
