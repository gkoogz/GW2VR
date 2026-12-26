import sys; sys.path.insert(0,'.')
from hop import *
for n in sys.argv[1:]:
    t=Take(n); m=t.meta; cam=t.cam[:,:3]; T=(m[-1,1]-m[0,1])/1000; sp=np.linalg.norm((cam[-1]-cam[0])[[0,2]])/T
    new=[i for i in range(1,t.n) if np.linalg.norm(cam[i]-cam[i-1])>.02]; F=[]; bad=0
    for i in new:
        r=fit(t,i,i-1)
        if r is None: bad+=1; continue
        F.append(np.linalg.norm(r[1]))
    F=np.array(F); d=m[:,38:]; w=d[:,0]>=12; print('%-8s %4.1f m/s | %2d new worlds, %d not to be fitted | off by over 5 cm: %2d, largest %.1f cm, median %.2f | registration: told %2d, corrected %2d, disputed %2d'%(n,sp,len(new),bad,(F>.05).sum(),100*F.max(),100*np.median(F),w.sum(),(d[w][:,1]>0).sum(),(d[w][:,5]>0).sum()))
