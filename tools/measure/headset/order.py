# order.py <log>: the old and the new order of taking the headset's picture (src/LateImage.h, versions 0.9.51.6 and 0.9.51.7).
# A new block is compared with the old blocks next to it, and only with windows of the same world size.
import re,sys,numpy as np
from collections import OrderedDict
if len(sys.argv)<2: sys.exit('order.py <log>')
with open(sys.argv[1],encoding='utf-8',errors='replace') as f:
    T=f.read().replace('\0','')
W=OrderedDict();N=r'(-?\d+(?:\.\d+)?)'
# The logger timestamps each line independently. A single report can span
# several milliseconds. All its lines carry the same window number instead.
report=re.compile(r'\b(Stereo window|Stereo work|Image order|Card|Game posts|Frame steps) (\d+)\.')
session=last=0
def g(p,l):
    m=re.search(p,l);return float(m[1]) if m else np.nan
for l in T.splitlines():
    hit=report.search(l)
    if not hit: continue
    serial=int(hit[2])
    if serial<last: session+=1
    last=serial
    w=W.setdefault((session,serial),dict(session=session))
    if 'Image order ' in l:
        m=re.search(r'Image order \d+\. (\w+), block (\d+), pairs old (\d+) new (\d+), changes (\d+)',l)
        if m: w.update(order=m[1],block=int(m[2]),changes=int(m[5]),failed='failed' in l,alternating=', alternating' in l and ', background' not in l,rate=g('Pairs/s '+N,l),period=g('period '+N,l),image=g('at the headset image '+N,l),
                       size=int(g(r'world (\d+)',l)) if 'world' in l else 1,ended=int(g(r'ended early (\d+)',l)) if 'ended early' in l else 0)
    elif hit[1]=='Card':
        w.update(game=g('the game '+N+' ms',l),eyes=g('eyes '+N,l),none=g('neither '+N,l),pic=g(r'Game pictures \d+ at '+N,l))
        if 'Order early' in l: w['image2']=0.
        for k,p in (('idle',r'card waited for us '+N),('held',r'busy elsewhere or held back '+N),('image2',r'Held at the headset image '+N),('ahead',r'Display time told '+N),('refreshes',r'\), '+N+' refreshes')):
            v=g(p,l)
            if v==v: w[k]=v
    elif 'Stereo work' in l: w['gpu']=g(r'GPU eye spans \d+, mean '+N,l)
    elif 'Game posts' in l:
        a,b=g(r'Intervals (\d+)',l),g(r'in '+N+' ms',l);w['posts']=1000*a/b if b else np.nan
    elif 'Frame steps' in l: w['end']=g('blocked in xrEndFrame '+N,l)
    elif 'Stereo window' in l: w['age']=g('World age mean '+N,l)
rows=[w for w in W.values() if 'order' in w]
if not rows: sys.exit('no line "Image order" in this log')
good=[w for w in rows if w['alternating'] and not w['failed'] and w['order'] in ('old','new') and not w['changes'] and w['size']>0]
P=re.findall(r'Pictures of an eye (\d+).*?after (\d+) at the earliest',T)
if P: print('pictures of an eye:',sorted(set(p[0] for p in P)),', the same one again after at least',min((int(p[1]) for p in P if int(p[1])),default='unknown'))
ended=max(w['ended'] for w in rows)
print('%d windows, %d left out (fixed order, background, failure, change of order or size)%s'%(len(rows),len(rows)-len(good),'. THE NEW ORDER FAILED' if any(w['failed'] for w in rows) else ''))
if ended: print('NEW BLOCKS ENDED EARLY BECAUSE THEY WERE SLOWER: %d. That is a result against the new order; the table below then shows only the parts that ran.'%ended)
B=OrderedDict()
for w in good: B.setdefault((w['session'],w['block'],w['order']),[]).append(w)
# pairs: each new block against the old windows of the blocks up to two away, at the size it was held at
pairs=[]
for (run,b,o),ws in B.items():
    if o!='new' or len(ws)<2: continue
    s=ws[0]['size']
    if any(w['size']!=s for w in ws):
        print('block %d: the held size changed, left out'%b)
        continue
    near=[w for (r,c,x),v in B.items() if x=='old' and run==r and abs(c-b)<=2 for w in v if w['size']==s]
    if len(near)>=3: pairs.append((b,s,ws,near))
    else: print('block %d: no old windows of the same size (%d) near it, left out'%(b,s))
print('new blocks compared: %d, at world sizes %s'%(len(pairs),sorted(set(p[1] for p in pairs))))
keys=[('rate','headset pictures/s'),('period','ms per pair'),('image','held at the image, timed pairs, ms'),('image2','held at the image, all pairs, ms'),('idle','card waited for us, ms per pair'),('held','busy elsewhere or held back, ms'),
      ('game','game, ms of card a second'),('pic','one game picture, ms'),('eyes','eyes, ms of card a second'),('none','neither, ms a second'),('gpu','our pair spans the card, ms'),('posts','game pictures/s'),('end','blocked in xrEndFrame, ms'),('age','age of the world, ms'),('ahead','display time told ahead, ms'),('refreshes','  the same in refreshes')]
rng=np.random.default_rng(1)
print('%-36s %9s %9s %10s %10s %22s'%('median over the blocks','old','new','new - old','scatter','sure? 95 % range'))
md=lambda ws,k:np.nanmedian([w.get(k,np.nan) for w in ws]) if np.isfinite([w.get(k,np.nan) for w in ws]).any() else np.nan
for k,name in keys:
    v=np.array([(md(o,k),md(n,k)) for _,_,n,o in pairs]).reshape(-1,2);v=v[np.isfinite(v).all(1)]
    if len(v)<2: print('%-36s   not in this log or too few blocks'%name);continue
    d=v[:,1]-v[:,0];s=[rng.choice(d,len(d)).mean() for _ in range(4000)];lo,hi=np.percentile(s,[2.5,97.5])
    print('%-36s %9.2f %9.2f %10.2f %10.2f   %8.2f to %7.2f %s'%(name,np.median(v[:,0]),np.median(v[:,1]),d.mean(),d.std(ddof=1),lo,hi,'yes' if lo>0 or hi<0 else 'no'))
if len(pairs)<5: print('Fewer than 5 new blocks: do not decide on this.')
