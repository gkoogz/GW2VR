# How much longer is one picture of each world? Quick part of the intervals against a model: every cycle of 3 or 4 pictures one is longer by x.
from aftm import *
I=[]
for f in fs:
    hh,a=load(f); c=[np.where(a[:,i]==0,np.nan,a[:,i])/1000 for i in range(8)]; S,V=c[2],c[3]; ok=np.isfinite(S)&np.isfinite(V); v=np.sort(V[ok]); d=np.diff(v); d=np.where((d>5)&(d<120),d,np.nan); y=np.nan_to_num(d,nan=np.nanmean(d)); I.append(y-np.convolve(y,np.ones(41)/41,'same'))
var=np.concatenate(I).var(); cov=lambda L,k:np.concatenate([x[:-k]*x[k:] for x in L]).mean()
C=[cov(I,k) for k in range(1,12)]; print('quick part: variance %.1f ms2; shared after k pictures:'%var,' '.join('%d:%+.1f'%(k+1,v) for k,v in enumerate(C)))
rng=np.random.default_rng(3)
def model(x,j,two=0.):  # cycles 3,4,5 as often as needed for a mean of 3.65; j: how surely it is the same place in the cycle
    y=[]
    while len(y)<60000:
        n=rng.choice([3,4,5],p=[.45,.45,.10]); z=np.zeros(n); z[0 if rng.random()<j else rng.integers(n)]+=x; z[1]+=two; y+=list(z)
    y=np.array(y); y=y-np.convolve(y,np.ones(41)/41,'same'); return y.var(),[cov([y],k) for k in range(1,12)]
best=[]
for x in np.arange(3,14,.5):
    for j in(1.,.85,.7):
        v,c=model(x,j); e=sum((a-b)**2 for a,b in zip(c[2:8],C[2:8])); best.append((e,x,j,v,c))
best.sort(key=lambda b:b[0])
for e,x,j,v,c in best[:4]: print('one picture per world longer by %.1f ms, same place in %.0f%%: explains %.0f%% of the quick variance; shared'%(x,100*j,100*v/var),' '.join('%+.1f'%q for q in c[:8]),'| misfit %.1f'%e)
# is it one long picture, or a long one followed by a short one?
q=np.concatenate(I); p=np.percentile(q,[1,5,25,50,75,95,99]); print('quick part, 1/5/25/50/75/95/99%%: %s, skew %.2f'%(p.round(1),((q-q.mean())**3).mean()/q.std()**3))
