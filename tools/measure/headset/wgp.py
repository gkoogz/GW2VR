# What does the owner's runtime wait for? One line per picture in SteamVR's own frame lists (times in microseconds, PC clock).
import csv,glob,numpy as np
F=sorted(glob.glob(r'C:\Program Files (x86)\Steam\logs\vrlink_aftm_2026-12-25-14-*.csv'))
A=[]
for f in F:
    R=[r for r in csv.reader(open(f,errors='replace'))]
    h=R[0];ix=[h.index(k) for k in ('Present ID','WGP Release','App Submit','VrCompositor GPU Done','VrLink GPU Done','Encode Start','Predicted Display','Run Start At WGP Degate')]
    a=np.array([[float(r[i]) for i in ix] for r in R[1:] if len(r)>max(ix) and r[ix[1]].isdigit()])
    print(f[-23:],len(a),end='  ')
    if len(a)>50: A.append(a)
print()
P=[]
for a in A:
    a=a[np.argsort(a[:,1])]
    ok=(a[:,1:4]>0).all(1);a=a[ok]
    d=np.diff(a[:,1])/1e3
    use=(d[1:]>5)&(d[1:]<60)&(d[:-1]<60)
    rel,sub,done,link=a[:,1]/1e3,a[:,2]/1e3,a[:,3]/1e3,a[:,4]/1e3
    n=np.arange(1,len(a)-1)[use]
    P.append(np.c_[rel[n+1]-rel[n],sub[n]-rel[n],done[n]-rel[n],done[n]-sub[n],rel[n+1]-sub[n],rel[n+1]-done[n],rel[n+1]-done[n-1],sub[n]-done[n-1],done[n]-done[n-1],link[n]-done[n],a[n,6]/1e3-rel[n]])
P=np.concatenate(P);q=lambda v:'%6.2f  (%6.2f %6.2f %6.2f %6.2f)'%(np.median(v),*np.percentile(v,[5,25,75,95]))
for k,name in enumerate(('release to next release (period)','release to our submit','release to card done','submit to card done','our submit to next release','card done N to release N+1','card done N-1 to release N+1','card done N-1 to submit N','done to done','compositor done to link done','release to predicted display')):
    print('%-34s %s'%(name,q(P[:,k])))
per=P[:,0]
print('pictures',len(P),'correlation of the period with: submit-release %.2f, done-submit %.2f, done-release %.2f'%tuple(np.corrcoef(per,P[:,k])[0,1] for k in (1,3,2)))
hist,_=np.histogram(per,np.arange(8,48,2));print('period histogram, 2 ms from 8:',hist.tolist())
print('--- phase of "card done" against the refresh (release is on it), 11 bins of 1 ms, share in %')
r=11.1111
ph=np.mod(P[:,2],r);print(np.round(100*np.histogram(ph,np.linspace(0,r,12))[0]/len(ph),1).tolist())
late=P[:,7]                                    # submit N minus card done N-1
for lim in (.5,1,2,4): print('submit more than %.1f ms after the card finished the picture before: %.1f %% of pictures, mean delay there %.1f ms'%(lim,100*(late>lim).mean(),late[late>lim].mean()))
print('mean over all pictures of max(0,delay): %.2f ms; done to done: mean %.2f; without these pictures %.2f'%(np.maximum(late,0).mean(),P[:,8].mean(),P[late<=.5,8].mean()))
cpu=6.8                                          # begin over: prepare + record from our own log
room=-P[:,5]-cpu
print('next pair in the queue before the card finishes this one: median %.1f ms ahead, 5 %% %.1f; not in time in %.1f %%'%(np.median(room),np.percentile(room,5),100*(room<0).mean()))
print('release to release in refreshes:',{k:round(100*float((np.rint(per/r)==k).mean()),1) for k in (1,2,3,4)})
