# paths.py take...: the runner's body and the player's eye in the world, against an even run. Which of the two is uneven?
import sys,numpy as np
from take import Take
for n in sys.argv[1:]:
    t=Take(n); B=[];E=[];C=[]; T=np.array([float(l.split()[1]) for l in open(f'takes/{n}.txt')])/1000; T-=T[0]
    for i in range(t.n):
        im=t.rgb(i).astype(int); z=t.z(i); m=np.where(z>1e-7,.08/np.maximum(z,1e-7),1e5); c=(im[...,0]>im[...,1]+25)&(im[...,2]>im[...,1]+25)&(m<14); y,x=np.nonzero(c); A,p=t.world(i); l,r,dn,up=t.tangents(i); lo,hi=min(dn,up),max(dn,up)
        E.append(p); C.append(t.cam[i][:3])
        if len(y)<800: B.append((np.nan,)*3); continue
        k=y<np.percentile(y,60); y=y[k];x=x[k];d=m[y,x]; q=np.stack([l+(r-l)*(x+t.x+.5)/t.W,hi+(lo-hi)*(y+t.y+.5)/t.H,np.ones(len(x))],1)*d[:,None]; B.append(np.median(p+q@A,0))
    B,E,C=map(np.array,(B,E,C)); ok=~np.isnan(B[:,0]); w=B[ok][-1]-B[ok][0]; w[1]=0; u=w/np.linalg.norm(w)
    def rough(P,name):
        s=(P-P[ok][0])@u; f=np.polyfit(T[ok],s[ok],1); e=s-np.polyval(f,T); v=np.diff(s)/np.diff(T); print(f'   {name}: {f[0]:.2f} m/s, off an even run rms {np.nanstd(e)*100:.0f} cm, largest {np.nanmax(np.abs(e))*100:.0f} cm; speed from picture to picture {np.nanpercentile(v,5):.1f}..{np.nanpercentile(v,95):.1f} m/s, standing or backwards in {(v<.3).sum()} of {len(v)}'); return s
    print(n,f'picture every {np.median(np.diff(T))*1000:.0f} ms'); b=rough(B,'body'); e=rough(E,'eye '); rough(C,'game camera'); g=b-e; print(f'   body ahead of the eye: {np.nanmedian(g):.2f} m, varies by rms {np.nanstd(g)*100:.0f} cm, jumps over 10 cm between pictures: {(np.abs(np.diff(g))>.1).sum()}')
