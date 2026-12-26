# detect.py <take> [step]: what changes in the picture beyond the movement of the head.
# Every pixel of pair i is carried by its depth and the two true eye poses into pair i+1.
import sys, numpy as np, json
from scipy.ndimage import map_coordinates, gaussian_filter, minimum_filter, maximum_filter
from concurrent.futures import ThreadPoolExecutor
from PIL import Image
sys.path.insert(0,'D:/GW2VR/Claude/swarm/scratch/motion')
from take import Take
OUT='D:/GW2VR/Claude/swarm/scratch/motion/'
def metres(z):
    with np.errstate(divide='ignore'): return np.where(z>1e-7,.08/np.maximum(z,1e-7),1e5)
def carry(t,i,j,z=None):
    """pixel positions in pair j of the points seen in pair i, and their depth there"""
    A,p=t.world(i); B,q=t.world(j); l,r,d,u=t.tangents(i); L,R,D,U=t.tangents(j)
    A,p,B,q=[v.astype(np.float32) for v in(A,p-q,B,q*0)]; l,r,d,u,L,R,D,U=[np.float32(v) for v in(l,r,d,u,L,R,D,U)]
    xs=(np.arange(t.w,dtype=np.float32)+.5+t.x)/np.float32(t.W); ys=(np.arange(t.h,dtype=np.float32)+.5+t.y)/np.float32(t.H)
    tx=(l+(r-l)*xs)[None,:]; ty=(u+(d-u)*ys)[:,None]
    m=metres(t.z(i)) if z is None else z
    M=A@B.T; o=(p-q)@B.T
    x=m*(tx*M[0,0]+ty*M[1,0]+M[2,0])+o[0]
    y=m*(tx*M[0,1]+ty*M[1,1]+M[2,1])+o[1]
    w=m*(tx*M[0,2]+ty*M[1,2]+M[2,2])+o[2]
    w=np.maximum(w,1e-3)
    return ((x/w-L)/(R-L)*t.W-.5-t.x),((y/w-U)/(D-U)*t.H-.5-t.y),w
def luma(c): return (c@np.array([.299,.587,.114],np.float32)).astype(np.float32)
def pair(t,i,j):
    a=luma(t.rgb(i).astype(np.float32)); b=luma(t.rgb(j).astype(np.float32))
    x,y,w=carry(t,i,j); at=[y.ravel(),x.ravel()]
    zi=t.z(i); zj=t.z(j)
    s=lambda im,o=1:map_coordinates(im,at,order=o,mode='nearest',prefilter=False).reshape(t.h,t.w).astype(np.float32)
    inside=(x>1)&(y>1)&(x<t.w-2)&(y<t.h-2)
    got=metres(s(zj,0)); same=np.abs(got-w)<.03*w+.05
    sky=(zi<=1e-7)&(s(zj,0)<=1e-7); ok=inside&(same|sky)
    # a carried copy is a little softer than a drawn one: soften both alike first
    f=1.0
    fa=gaussian_filter(a,f); fb=s(gaussian_filter(b,f)); fine=np.where(ok,fb-fa,0)
    ca=gaussian_filter(a,6); cb=s(gaussian_filter(b,6)); coarse=np.where(ok,cb-ca,0)
    return ok,fine.astype(np.float16),coarse.astype(np.float16),float(np.hypot(x-np.arange(t.w)[None],y-np.arange(t.h)[:,None])[ok].mean() if ok.any() else 0)
if __name__=='__main__':
    t=Take(sys.argv[1]); step=int(sys.argv[2]) if len(sys.argv)>2 else 1
    idx=[i for i in range(0,t.n-1,step) if t.frame[i+1]==t.frame[i]+1]
    new=[i for i in idx if t.scene[i]!=t.scene[i+1]]; old=[i for i in idx if t.scene[i]==t.scene[i+1]]
    pick=lambda q,n:[q[int(k*len(q)/n)] for k in range(n)] if len(q)>n else q
    idx=sorted(pick(new,28)+pick(old,28))
    acc={k:[np.zeros((t.h,t.w)),np.zeros((t.h,t.w)),np.zeros((t.h,t.w)),0,[]] for k in('same','new')}
    rows=[]
    with ThreadPoolExecutor(8) as ex:
        for i,(ok,f,c,mv) in zip(idx,ex.map(lambda i:pair(t,i,i+1),idx)):
            k='same' if t.scene[i]==t.scene[i+1] else 'new'; a=acc[k]
            f=f.astype(np.float32);c=c.astype(np.float32)
            a[0]+=f*f;a[1]+=c*c;a[2]+=ok;a[3]+=1
            rows.append((i,k,mv,np.sqrt((f[ok]**2).mean()),np.sqrt((c[ok]**2).mean()),(np.abs(f[ok])>10).mean()*100,ok.mean()*100))
    print(f'{sys.argv[1]}: {t.n} pairs of {t.frame[-1]-t.frame[0]+1}, {t.w}x{t.h} at {t.x},{t.y} of {t.W}, scenes {len(set(t.scene))} in {(t.ms[-1]-t.ms[0])/1000:.2f} s')
    for k in acc:
        q=[r for r in rows if r[1]==k]
        if q: print(f'  {k:5s} {len(q):4d} steps  movement {np.mean([r[2] for r in q]):.2f} px  fine rms {np.mean([r[3] for r in q]):.2f}  coarse rms {np.mean([r[4] for r in q]):.2f}  jump>10 {np.mean([r[5] for r in q]):.2f}%  comparable {np.mean([r[6] for r in q]):.0f}%')
    base=t.rgb(t.n//2)
    tiles=[base]
    for k in('same','new'):
        a=acc[k]
        for q in(0,1):
            e=np.sqrt(a[q]/np.maximum(a[2],1)); g=np.clip(e*(12 if q==0 else 30),0,255).astype(np.uint8)
            tiles.append(np.stack([g,np.clip(e*4,0,255).astype(np.uint8),np.where(a[2]<.3*max(a[3],1),90,0).astype(np.uint8)],-1))
    W=min(700,t.w); H=int(t.h*W/t.w); sheet=Image.new('RGB',(W*3,H*2))
    for n,im in enumerate(tiles): sheet.paste(Image.fromarray(im).resize((W,H),Image.BILINEAR),((n%3)*W if n<3 else (n-2)*W,H*(n>=3)))
    sheet.save(OUT+sys.argv[1]+'.png'); np.save(OUT+sys.argv[1]+'.npy',np.array([(r[0],r[1]=='new',*r[2:]) for r in rows],float))
