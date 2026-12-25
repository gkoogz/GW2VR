# same.py old1 new1 new2 old2: is the picture the same in both orders of late-image, measured against two takes of one order?
import sys;sys.path.insert(0,'D:/GW2VR/Claude/swarm/scratch/motion')
import numpy as np
from take import Take
T=[Take(n) for n in sys.argv[1:5]]
def cmp(A,B,i=0,j=0):
    a,b=A.rgb(i).astype(int),B.rgb(j).astype(int);za,zb=A.z(i),B.z(j)
    still=np.abs(za-zb)<=.002*np.maximum(za,1e-6)
    d=np.abs(a-b).max(2);s=d[still]
    # blocks of 16 pixels: a shift or a missing piece makes whole blocks differ
    h,w=d.shape[0]//16*16,d.shape[1]//16*16
    blocks=np.where(still,d,0)[:h,:w].reshape(h//16,16,w//16,16).mean((1,3))
    return still.mean(),s.mean(),(s>4).mean(),(s>24).mean(),(blocks>8).mean(),np.percentile(blocks,99.9)
print('eyes at',[np.round(t.world(0)[1],3).tolist() for t in T],'scenes',[int(t.scene[0]) for t in T])
print('%-14s %7s %8s %8s %8s %10s %10s'%('','still','mean','>4','>24','blocks>8','worst 0.1%'))
R={}
for name,a,b in (('old-old',0,3),('new-new',1,2),('old-new first',0,1),('new-old last',2,3),('inside a take',0,0)):
    r=cmp(T[a],T[b],0,T[b].n-1 if a==b else 0);R[name]=r;print('%-14s %7.3f %8.3f %8.4f %8.4f %10.4f %10.2f'%(name,*r))
same=max(R['old-old'][k] for k in (3,)),max(R['new-new'][3],R['old-old'][3]);cross=max(R['old-new first'][3],R['new-old last'][3])
blk=max(R['old-old'][4],R['new-new'][4]);cb=max(R['old-new first'][4],R['new-old last'][4])
print('VERDICT:', 'no difference beyond that of equal states' if cross<=1.2*same[1]+1e-4 and cb<=1.2*blk+1e-4 else 'DIFFERENT, look at the pictures')
