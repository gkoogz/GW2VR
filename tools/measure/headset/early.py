# Why the early import never opens for the owner, and what opening it would bring. Real picture times from SteamVR's lists.
import re,numpy as np,io,contextlib
t=open(r'D:\GW2VR\Claude\swarm\scratch\play-1402\p.log',errors='replace').read().replace('\0','').splitlines()
W={}
for l in t:
    if len(l)>30: W.setdefault(l[11:23],[]).append(l)
def g(ls,p):
    for l in ls:
        m=re.search(p,l)
        if m:return float(m[1])
    return np.nan
N=r'(\d+(?:\.\d+)?)'
R=np.array([[g(ls,p) for p in ('prepare '+N+'/','record eyes '+N+'/','decode [0-9./]+, queue '+N+'/','queue [0-9./]+, upload '+N+'/','of that the builder '+N+'/','blocked in xrEndFrame '+N+'/','begin '+N+'/',r'Intervals (\d+), fresh','adopt '+N+'/',r'Early builds (\d+)',r'fresh (\d+), period')] for ls in W.values()])
R=R[np.isfinite(R[:,:9]).all(1)];cpu=R[:,0]+R[:,1];up=R[:,3];bld=R[:,4];end=R[:,5]
P=11.111;s=lambda c:'%.0f %%'%(100*c.mean())
print(len(R),'windows; conditions met by the window means:')
print(' import cost <= a third of a refresh (3.67):',s(up<=.33*P),' median cost %.1f'%np.median(up))
print(' own work + import <= 0.72 refresh (8.0):',s(cpu+up<=.72*P),' median %.1f'%np.median(cpu+up))
print(' block >= max(3/4 refresh, cost+7), twelve times running: window mean above it',s(end>=np.maximum(.75*P,up+7)))
print(' old rule, block >= 1.25 refresh (13.9) three times running: window mean above it',s(end>=1.25*P))
print(' both cost conditions:',s((up<=.33*P)&(cpu+up<=.72*P)),'; windows with any early build',s(R[:,9]>0),'; early builds %d of %d worlds'%(np.nansum(R[:,9]),np.nansum(R[:,10])))
src=open('wgp.py').read().split('P=[]\n')[0]
with contextlib.redirect_stdout(io.StringIO()): exec(src)
rng=np.random.default_rng(3)
def replay(policy,scale=1.,cost=4.4,work=6.8,prep=.6):
    age=[];late=[];queue=[]
    for a in A:
        a=a[np.argsort(a[:,1])];a=a[(a[:,1:4]>0).all(1)]
        rel,sub=a[:,1]/1e3,a[:,2]/1e3
        prepare=rel+prep;ready=rel+work+prep            # both eyes recorded
        ret=np.maximum(sub,ready)                       # xrEndFrame returns
        T=np.arange(rel[40]+100,rel[-1]-200,89.3);T=T+rng.uniform(0,60,len(T))
        for x in T:
            i=np.searchsorted(ret,x);cand=ret[i]        # today: right after the next return
            if policy:
                k=np.searchsorted(ready,x)
                if 33<k<len(ret) and ready[k]<cand:
                    gaps=np.diff(ret[k-33:k])
                    ok=policy=='always' or ready[k]-ret[k-1]+cost<=np.percentile(gaps,10 if policy=='tenth' else 0)
                    if ok: cand=ready[k];late.append(max(0,cand+cost-ret[k]))
            fin=cand+cost+scale*rng.gamma(6,15.3/6);j=np.searchsorted(prepare,fin)
            if j<len(prepare) and prepare[j]-x<300: age.append(prepare[j]-x);queue.append(cand-x)
    late=np.array(late if late else [0.]);return np.mean(age),np.mean(queue),(late>0).mean(),late[late>0].mean() if (late>0).any() else 0,len(late)/max(1,len(age))
print('arrival of a world until the first pair that uses it:')
for name,p,sc in (('today, builder 15.3',None,1),('early if it fits (lowest of 32)','low',1),('early if it fits (tenth percentile)','tenth',1),('early always','always',1),('today, builder 8',None,8/15.3),('early tenth, builder 8','tenth',8/15.3),('early always, builder 8','always',8/15.3),('today, builder 4',None,4/15.3)):
    m,q,l,by,sh=replay(p,sc);print('  %-38s %5.1f ms  queue %4.1f  early %3.0f %%  late %4.1f %% by %.1f ms'%(name,m,q,100*sh if p else 0,100*l if p else 0,by if p else 0))
print('measured: queue %.1f + adopt %.1f = %.1f (upload included in one of them)'%(np.median(R[:,2]),np.median(R[:,8]),np.median(R[:,2]+R[:,8])))
