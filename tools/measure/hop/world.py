import sys; sys.path.insert(0,'.')
from hop import *
for n in sys.argv[1:]:
    t=Take(n); m=t.meta; cam=t.cam[:,:3]; u=(cam[-1]-cam[0])*[1,0,1]; u/=np.linalg.norm(u); off=0.; rows=[]
    new=np.r_[False,np.linalg.norm(np.diff(cam,axis=0),axis=1)>.02]
    for i in range(1,t.n):
        if new[i]:
            r=fit(t,i,i-1); off+= (r[1]@u if r else 0.); st=m[i,38:]; s2=m[i+1,38:] if i+1<t.n else st*0
            rows.append((i,m[i,1]-m[0,1],(cam[i]-cam[0])@u,(cam[i]-cam[i-1])@u,off,(r[1]@u if r else np.nan),int(m[i,2]),st,s2))
    print(n,'world offset along the run after each new world (cm); * = the registration line of this or the next picture says corrected')
    for r in rows: 
        a,b=r[7],r[8]; print('  pair %3d t %4.0f scene %d cam %6.2f step %+5.2f | fit %+5.1f offset %+6.1f | this: in %2.0f corr %1.0f by %.3f | next: in %2.0f corr %1.0f by %.3f'%(r[0],r[1],r[6],r[2],r[3],100*r[5],100*r[4],a[4],a[5],a[8],b[4],b[5],b[8]))
