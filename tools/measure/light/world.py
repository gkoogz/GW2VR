# world.py <take> [frames]: every point seen in the middle pair, followed through the take.
# fine = change from picture to picture (shimmer), drift = slow range of the soft brightness (morphing).
import sys, numpy as np
from scipy.ndimage import map_coordinates, gaussian_filter
from concurrent.futures import ThreadPoolExecutor
from PIL import Image, ImageDraw
sys.path.insert(0,'D:/GW2VR/Claude/swarm/scratch/motion')
from take import Take
from detect import carry, metres, luma, OUT
def follow(t,r,i):
    a=luma(t.rgb(i).astype(np.float32)); x,y,w=carry(t,r,i); at=[y.ravel(),x.ravel()]
    s=lambda im,o=1:map_coordinates(im,at,order=o,mode='nearest',prefilter=False).reshape(t.h,t.w).astype(np.float32)
    got=metres(s(t.z(i),0)); zr=t.z(r)
    ok=(x>1)&(y>1)&(x<t.w-2)&(y<t.h-2)&((np.abs(got-w)<.02*w+.03)|((zr<=1e-7)&(got>9e4)))
    return ok,s(gaussian_filter(a,1.0)),s(gaussian_filter(a,5.0))
def run(name,count=60,quiet=False):
    t=Take(name); r=t.n//2; n=min(count,t.n); lo=max(0,min(t.n-n,r-n//2)); idx=list(range(lo,lo+n))
    H,W=t.h,t.w; sq=np.zeros((H,W),np.float32); cnt=np.zeros((H,W),np.float32); worst=np.zeros((H,W),np.float32)
    mn=np.full((H,W),1e9,np.float32); mx=-mn; big=np.zeros((H,W),np.float32); csq=np.zeros((H,W),np.float32); prev=None; step=[]
    with ThreadPoolExecutor(6) as ex:
        for ok,f,c in ex.map(lambda i:follow(t,r,i),idx):
            mn=np.where(ok,np.minimum(mn,c),mn); mx=np.where(ok,np.maximum(mx,c),mx)
            if prev is not None:
                k=ok&prev[0]; d=np.where(k,f-prev[1],0); e=np.where(k,c-prev[2],0); sq+=d*d; csq+=e*e; cnt+=k; worst=np.maximum(worst,np.abs(d))
                step.append((np.sqrt((d[k]**2).mean()),np.sqrt((e[k]**2).mean())))
            prev=(ok,f,c)
    good=cnt>n*.5; fine=np.sqrt(sq/np.maximum(cnt,1))*good; coarse=np.sqrt(csq/np.maximum(cnt,1))*good; drift=np.where(good&(mx>mn),mx-mn,0)
    np.savez_compressed(OUT+name+'-w.npz',fine=fine.astype(np.float16),coarse=coarse.astype(np.float16),drift=drift.astype(np.float16),good=good)
    base=t.rgb(r)
    heat=lambda e,g:np.stack([np.clip(e*g,0,255),np.clip(e*g-160,0,255),np.where(good,0,70)],-1).astype(np.uint8)
    im=[Image.fromarray(v) for v in(base.copy(),heat(fine,30),heat(coarse,60),heat(drift,9))]
    w2=1000; h2=int(H*w2/W); o=Image.new('RGB',(w2*2,h2*2))
    for k,(m,l) in enumerate(zip(im,('picture','shimmer (fine, x30)','jumps (soft, x60)','drift (soft range, x9)'))):
        m=m.resize((w2,h2),Image.BILINEAR); ImageDraw.Draw(m).text((8,8),l,fill=(255,255,255)); o.paste(m,(k%2*w2,k//2*h2))
    o.save(OUT+name+'-w.png')
    q=lambda e:np.percentile(e[good],[50,90,99])
    print(f'{name}: {n} pairs, followed {good.mean()*100:.0f}% | shimmer rms {np.sqrt((fine[good]**2).mean()):.2f} p50/90/99 {q(fine).round(2)} | jumps rms {np.sqrt((coarse[good]**2).mean()):.2f} {q(coarse).round(2)} | drift {drift[good].mean():.2f} {q(drift).round(1)}')
    return fine,coarse,drift,good
if __name__=='__main__': run(sys.argv[1],int(sys.argv[2]) if len(sys.argv)>2 else 60)
