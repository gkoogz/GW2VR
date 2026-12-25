from aftm import *
A=[load(f) for f in fs]
G=[[],[],[],[],[]]
for hh,a in A:
    c={n:a[:,i] for i,n in enumerate(hh) if i<a.shape[1]}
    for k in c: c[k]=np.where(c[k]==0,np.nan,c[k])
    R,S,V=[c[hh[i]]/1000 for i in(1,2,3)]; ok=np.isfinite(S)&np.isfinite(V)&np.isfinite(R)
    o=np.argsort(S[ok]); S,V,R=S[ok][o],V[ok][o],R[ok][o]; k=np.r_[True,np.diff(S)>.5]; S,V,R=S[k],V[k],R[k]
    d=np.diff(S); j=np.nonzero((d>5)&(d<120))[0]
    G[0].append(d[j]);G[1].append((V-S)[j]);G[2].append(S[j+1]-V[j]);G[3].append(np.diff(V)[j]);G[4].append((S-R)[j])
D,W,L,Q,B=[np.concatenate(x) for x in G]
p=lambda n,v:print('%-64s %s   (n %d)'%(n,q(v),len(v)))
if __name__=='__main__':
    print('columns',A[0][0][:16]); print('ms, 5/25/50/75/95%'); p('interval, submit to submit',D);p('submit to done on the card',W);p('done N to submit N+1 (negative: N+1 is handed over before)',L);p('done N to done N+1',Q);p('release to submit',B)
    print('N+1 handed over before N is done in %.1f%%; at least 3 ms before in %.1f%%'%(100*(L<0).mean(),100*(L<-3).mean()))
    H,_=np.histogram(D,np.arange(8,62,2)); print('intervals by 2 ms from 8, %:',' '.join('%.1f'%(100*x/len(D)) for x in H))
    print('within 1.5 ms of a multiple of 11.1: %.0f%% (evenly spread: 27%%)'%(100*np.mean(np.abs((D/11.11+.5)%1-.5)<1.5/11.11)))
