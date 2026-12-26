# Does the video encoder hold back our next pair? Picture by picture, owner's session.
import csv,glob,numpy as np
P=[]
for f in sorted(glob.glob(r'C:\Program Files (x86)\Steam\logs\vrlink_aftm_2026-12-25-14-*.csv')):
    R=list(csv.reader(open(f,errors='replace')));h=R[0]
    ix=[h.index(k) for k in ('WGP Release','App Submit','VrCompositor GPU Done','VrLink GPU Done','Encode Start','Encode End','Present ID')]
    a=np.array([[float(x[i]) for i in ix] for x in R[1:] if len(x)>max(ix) and x[ix[0]].isdigit()])
    a=a[(a[:,:4]>0).all(1)];a=a[np.argsort(a[:,0])]
    if 'hop' and a[0,0]==0: continue
    rel,sub,done,link,es,ee=(a[:,i]/1e3 for i in range(6))
    n=np.arange(1,len(a)-1)
    ok=(ee[n]>link[n])&(done[n+1]-done[n]>5)&(done[n+1]-done[n]<60)&(np.diff(a[:,6])[n]>0)&(ee[n]-link[n]<20)
    n=n[ok]
    P.append(np.c_[done[n+1]-done[n],ee[n]-link[n],link[n]-done[n],sub[n+1]-done[n],done[n]-done[n-1],ee[n]-done[n],done[n+1]-ee[n],np.full(len(n),len(P))])
P=np.concatenate(P[1:])   # the first list holds the start and the waiting screen
d,enc,lk,sb,prev,tot,rest=P[:,:7].T
q=lambda v:'%.2f (%.2f to %.2f)'%(np.median(v),*np.percentile(v,[10,90]))
print(len(P),'pictures. done to next done',q(d),'| encoding',q(enc),'| done to end of encoding',q(tot),'| end of encoding to next done',q(rest))
print('spread: done to next done %.2f; end of encoding to next done %.2f (smaller would speak for the encoder)'%(d.std(),rest.std()))
g=P[:,7];dm=lambda v:v-np.array([v[g==k].mean() for k in range(int(g.max())+1)])[g.astype(int)] if False else v-np.bincount(g.astype(int),v)[g.astype(int)]/np.bincount(g.astype(int))[g.astype(int)]
D,E,Q=dm(d),dm(tot),dm(prev)
A=np.c_[E,Q];s,*_=np.linalg.lstsq(A,D,rcond=None)
rng=np.random.default_rng(2);B=[]
for _ in range(400):
    i=rng.integers(0,len(D),len(D));B.append(np.linalg.lstsq(A[i],D[i],rcond=None)[0][0])
print('one ms more until the encoder is done makes the next pair later by %.2f ms (95 %%: %.2f to %.2f). 1 = it waits for the encoder, 0 = it does not.'%(s[0],*np.percentile(B,[2.5,97.5])))
for lo,hi in ((0,10),(10,50),(50,90),(90,100)):
    a,b=np.percentile(tot,[lo,hi]);m=(tot>=a)&(tot<=b);print('  end of encoding %5.2f to %5.2f ms after done: next done after median %.2f, tenth percentile %.2f, n %d'%(a,b,np.median(d[m]),np.percentile(d[m],10),m.sum()))
print('next pair finished within the encoding time + 10.3 ms (our cheapest pair): %.1f %%'%(100*(rest<10.3).mean()))
