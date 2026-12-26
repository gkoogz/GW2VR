import sys,numpy as np
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'light'))
from take import Take
from detect import metres
from scipy import ndimage as nd
# magenta glow of the left glove against the dark purple glove itself
for n in sys.argv[1:]:
    t=Take(n); out=[]
    for i in range(t.n):
        c=t.rgb(i)[250:560,100:330].astype(np.float32); m=metres(t.z(i))[250:560,100:330]
        g=(c[...,0]>110)&(c[...,1]<.35*c[...,0])&(c[...,2]>.35*c[...,0])&(c[...,2]<.95*c[...,0])
        y,x=np.nonzero(g)
        if len(x)<12: out.append(None); continue
        cx,cy=np.median(x),np.median(y)
        near=nd.binary_opening(m<9.7,np.ones((3,3))); yy,xx=np.nonzero(near)
        d=np.hypot(xx-cx,yy-cy).min() if len(xx) else np.nan
        out.append((cx+100,cy+250,len(x),d))
    ok=[o for o in out if o]
    print(n,'glow seen in',len(ok),'of',t.n,'| gap to nearest body pixel: median %.1f px, 90%% %.1f, over 5 px in %d'%(np.median([o[3] for o in ok]),np.percentile([o[3] for o in ok],90),sum(o[3]>5 for o in ok)) if ok else '')
    print('  ',' '.join('-' if not o else '%d:%.0f'%(o[2],o[3]) for o in out))
