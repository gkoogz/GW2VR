# What is "Submit Illumination"? Its grid, its distance to the predicted display, and what it follows.
import csv,glob,numpy as np
r=11.1111
P=[]
for f in sorted(glob.glob(r'C:\Program Files (x86)\Steam\logs\vrlink_aftm_2026-12-25-14-*.csv')):
    R=list(csv.reader(open(f,errors='replace')));h=R[0]
    c=['WGP Release','App Submit','VrLink GPU Done','Encode End','Receive','Decode Start','Decode End','Submit Illumination','Predicted Display','Receive (remote)','Decode End (remote)','Submit Illumination (remote)','Present ID','Run Start At WGP Degate']
    a=np.array([[float(x[h.index(k)]) for k in c] for x in R[1:] if len(x)>=len(h)-1 and x[h.index('WGP Release')].isdigit()])
    a=a[(a[:,[0,1,3,4,6,7,8]]>0).all(1)];a=a[np.argsort(a[:,0])];P.append(np.c_[a,np.full(len(a),len(P))])
a=np.concatenate(P);t=a[:,:12]/1e3;L=a[:,14]
q=lambda v:'%.2f (%.2f %.2f %.2f %.2f)'%(np.median(v),*np.percentile(v,[5,25,75,95]))
ill,pred,dec,rel=t[:,7],t[:,8],t[:,6],t[:,0]
print(len(a),'pictures')
print('illumination - predicted',q(ill-pred));k=np.rint((ill-pred)/r);v,n=np.unique(k,return_counts=True)
print('  in refreshes:',{int(x):'%.1f %%'%(100*y/len(k)) for x,y in zip(v,n) if y>50},' rest beside a whole refresh: median |%.2f| ms, 95 %% %.2f'%(np.median(abs(ill-pred-k*r)),np.percentile(abs(ill-pred-k*r),95)))
print('illumination - decoded',q(ill-dec),'  smallest',np.round(np.percentile(ill-dec,[0.1,1]),2))
same=np.r_[False,L[1:]==L[:-1]];d=np.diff(ill,prepend=np.nan);d=d[same];kk=np.rint(d/r)
v,n=np.unique(kk,return_counts=True);print('illumination to next illumination in refreshes:',{int(x):'%.1f %%'%(100*y/len(kk)) for x,y in zip(v,n) if y>50},' off the grid: median %.2f'%np.median(abs(d-kk*r)))
dr=np.diff(rel,prepend=np.nan)[same];print('same spacing as the releases: %.1f %%'%(100*(np.rint(dr/r)==kk).mean()))
rem=(t[:,10]>0)&(t[:,11]>0)
print('on the headset\'s own clock: illumination - decode end',q((t[:,11]-t[:,10])[rem]),' on the PC clock',q((ill-dec)[rem]))
# if it were the moment of showing, a picture decoded later than a refresh before would be shown later
slack=np.mod(ill-dec,r);print('phase of the end of decoding inside the refresh, share per ms:',np.round(100*np.histogram(slack,np.linspace(0,r,12))[0]/len(slack),1).tolist())
print('illumination - release',q(ill-rel),'; predicted - release',q(pred-rel))
for lo,hi in ((0,20),(20,50),(50,80),(80,100)):
    x=dec-rel;aa,bb=np.percentile(x,[lo,hi]);m=(x>=aa)&(x<=bb);print('  decoded %.1f to %.1f after the go: illumination %.1f after the go, %.1f after decoding; past the prediction %.2f refreshes'%(aa,bb,np.median((ill-rel)[m]),np.median((ill-dec)[m]),np.mean(k[m])))
