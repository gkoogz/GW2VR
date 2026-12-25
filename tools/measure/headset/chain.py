# The way of one world, owner's session: where the time goes and what sets the pace.
import re,sys,numpy as np
t=open(sys.argv[1] if len(sys.argv)>1 else r'D:\GW2VR\Claude\swarm\scratch\play-1402\p.log',errors='replace').read().replace('\0','').splitlines()
W={}
for l in t:
    if len(l)>30: W.setdefault(l[11:23],[]).append(l)
def g(ls,p):
    for l in ls:
        m=re.search(p,l)
        if m: return float(m[1])
    return np.nan
K=[('armed/s',r'Captures armed (\d+)',.2),('published/s',r'published (\d+)',.2),('flight',r'In flight mean ([\d.]+)',1),('draw',r'ms draw ([\d.]+)',1),('gpu',r'peak ms draw [\d./]+, GPU ([\d.]+)',1),
 ('pickup',r'pickup ([\d.]+)',1),('decode',r'timed, decode ([\d.]+)',1),('queue',r'decode [\d./]+, queue ([\d.]+)',1),('upload',r'queue [\d./]+, upload ([\d.]+)',1),('adopt',r'adopt ([\d.]+)',1),('builder',r'of that the builder ([\d.]+)',1),
 ('fresh/s',r'Stereo window \d+\. Intervals \d+, fresh (\d+)',.2),('pairs/s',r'Stereo window \d+\. Intervals (\d+)',.2),('posts/s',r'Game posts \d+\. Intervals (\d+)',.2),('age',r'World age mean ([\d.]+)',1),('longest refresh',r'longest refresh ([\d.]+)',1),
 ('poses/s',r'intervals / changes \d+/(\d+)',.2),('early',r'Early builds (\d+)',1),('slots',r'Slots (\d+)',1)]
R=np.array([[g(ls,p)*s for _,p,s in K] for ls in W.values() if any('Scene pipeline' in l for l in ls) and any('Game posts' in l for l in ls)])
n=[k for k,_,_ in K];c=lambda k:R[:,n.index(k)]
print(len(R),'windows')
for k in n: print('%-16s median %7.2f   10%% %7.2f  90%% %7.2f'%(k,np.nanmedian(c(k)),*np.nanpercentile(c(k),[10,90])))
post=1000/c('posts/s');cap=1000/c('armed/s');chain=c('draw')+c('gpu')+c('pickup')+c('decode')+c('queue')+c('upload')
print('time between two captures %.1f ms; one game picture %.1f; captures every %.2f game pictures'%(np.nanmedian(cap),np.nanmedian(post),np.nanmedian(cap/post)))
print('draw+gpu+pickup+decode+queue+upload %.1f ms, share of the capture interval %.2f; plus adopt %.1f'%(np.nanmedian(chain),np.nanmedian(chain/cap),np.nanmedian(chain+c('adopt'))))
print('rest of the interval after the upload %.1f ms = %.2f game pictures'%(np.nanmedian(cap-chain),np.nanmedian((cap-chain)/post)))
for k in ('draw','gpu','pickup','decode','queue','upload','adopt','posts/s','pairs/s'):
    m=np.isfinite(c(k)+cap);print('correlation of the capture interval with %-8s %.2f'%(k,np.corrcoef(cap[m],c(k)[m])[0,1]))
