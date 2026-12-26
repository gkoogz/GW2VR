# SteamVR's own share on the card: pictures in which ours was tiny (loading, waiting for the world).
import csv,glob,numpy as np,datetime as dt
r=11.1111
for f in sorted(glob.glob(r'C:\Program Files (x86)\Steam\logs\vrlink_aftm_2026-12-25-*.csv')):
    R=list(csv.reader(open(f,errors='replace')));h=R[0]
    ix=[h.index(k) for k in ('WGP Release','App Submit','VrCompositor GPU Done','VrLink GPU Done','Encode Start','Encode End','WGP Release (realtime)','Send End')]
    a=np.array([[float(x[i]) for i in ix] for x in R[1:] if len(x)>max(ix) and x[ix[0]].isdigit()])
    if len(a)<50: continue
    a=a[(a[:,:4]>0).all(1)];a=a[np.argsort(a[:,0])]
    rel,sub,done,link,es,ee=(a[:,i]/1e3 for i in range(6));real=a[:,6]/1e6
    clock=[dt.datetime.fromtimestamp(x).strftime('%H:%M:%S') for x in (real[0],real[-1])] if real[0]>1e9 else ['?','?']
    per=np.diff(rel);gap=sub[1:]-done[:-1]      # >0: the card was free of the picture before when this one was handed over
    d=done-sub
    free=np.r_[False,gap>1]
    q=lambda v:'%5.2f %5.2f %5.2f'%tuple(np.percentile(v,[5,50,95])) if len(v)>5 else '   -  '
    enc=ee-link
    print(f[-23:-4],clock,len(a),'period %.1f'%np.median(per),'| submit->compositor done 5/50/95:',q(d),'| handed over to a free card (%4d):'%free.sum(),q(d[free]),'| compositor->link',q(link-done),'| link->encoded',q(enc[ee>0]))
