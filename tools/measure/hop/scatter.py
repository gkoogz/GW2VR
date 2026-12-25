# What makes the 16 to 32 ms from picture to picture? Steam's list knows no worlds, p.log only 5 s windows.
from aftm import *
import re
I=[]
for f in fs:
    hh,a=load(f); c=[np.where(a[:,i]==0,np.nan,a[:,i])/1000 for i in range(8)]; S,V=c[2],c[3]; ok=np.isfinite(S)&np.isfinite(V); v=np.sort(V[ok]); d=np.diff(v); I.append(np.where((d>5)&(d<120),d,np.nan))
d=np.concatenate(I); print('intervals n %d mean %.2f sd %.2f'%(np.isfinite(d).sum(),np.nanmean(d),np.nanstd(d)))
def ac(k): p=np.array([(u,v) for x in I for u,v in zip(x[:-k],x[k:]) if np.isfinite(u+v)]); return np.corrcoef(*p.T)[0,1]
print('alike after k pictures:',' '.join('%d:%+.2f'%(k,ac(k)) for k in range(1,11)))
dv=[];sl=[]
for x in I:
    y=np.convolve(np.nan_to_num(x,nan=np.nanmean(x)),np.ones(41)/41,'same'); sl.append(y); dv.append(x-y)
print('slow part (over 41 pictures, a second) sd %.2f, quick part sd %.2f'%(np.concatenate(sl).std(),np.nanstd(np.concatenate(dv))))
W={}
for l in open('../play-1402/p.log',errors='ignore'):
    m=re.search(r'(Stereo work|Stereo window|Frame steps|GPU parts quiet|GPU parts|Game posts|Scene pipeline) (\d+)\. (.*)',l)
    if m: W.setdefault(int(m[2]),{})[m[1]]=m[3]
N=r'(\d+(?:\.\d+)?)'; g=lambda p,s:(lambda m:float(m[1]) if m else np.nan)(re.search(p,s))
K=('Intervals','fresh','over two periods','with fresh')
R=[]
for w in W.values():
    if not {'Stereo work','Stereo window'}<=set(w): continue
    a,b=w['Stereo window'],w['Stereo work']; R.append((g('Intervals '+N,a),g('fresh '+N,a),g('over two periods '+N,a),g(r'over two periods \d+, with fresh '+N,a),g('GPU eye spans '+N,b),g('mean '+N+' peak',b),g('peak '+N+' ms, over period',b),g('ms, over period '+N,b)))
R=np.array(R); k=np.isfinite(R[:,:4]).all(1); s=np.nansum(R[k],0)
print('our log: %d pairs, %d (%.0f%%) the first of a new world. Longer than two refreshes: first pairs %.0f%%, the others %.0f%%'%(s[0],s[1],100*s[1]/s[0],100*s[3]/s[1],100*(s[2]-s[3])/(s[0]-s[1])))
print('card time of our pair in a window: mean %.1f, longest %.1f ms (medians); timed pairs over one refresh %.0f%%'%(np.nanmedian(R[:,5]),np.nanmedian(R[:,6]),100*np.nansum(R[:,7])/np.nansum(R[:,4])))
p=s[1]/s[0]; 
for extra in(1.5,3.1,5.0): print('   if the first pair of a world cost %.1f ms more, that alone gives a scatter of %.2f ms, %.0f%% of the quick part\'s variance'%(extra,extra*np.sqrt(p*(1-p)),100*extra**2*p*(1-p)/np.nanvar(np.concatenate(dv))))
gp=np.array([g('Intervals '+N,w['Game posts'])/g(' in '+N,w['Game posts'])*1000 for w in W.values() if 'Game posts' in w]); r=np.nanmedian(gp)*np.nanmean(d)/1000
print('game pictures per picture of ours: %.2f. A whole one more or less at %s ms each gives'%(r,'4/6/9'),' '.join('%.1f'%(c*np.sqrt((r%1)*(1-r%1))) for c in(4,6,9)),'ms, if they fall evenly;',' '.join('%.1f'%(c*np.sqrt(r)) for c in(4,6,9)),'if by chance')
