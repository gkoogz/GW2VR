from aftm import *
P=1000/90.; X=[]
for f in fs:
    hh,a=load(f); c=[np.where(a[:,i]==0,np.nan,a[:,i])/1000 for i in range(14)]
    Y=np.stack([c[1],c[2],c[3],c[6],c[11],c[12],c[13]],1); Y=Y[np.isfinite(Y).all(1)]; X.append(Y[np.argsort(Y[:,1])])
print(sum(map(len,X)),'complete pictures in',len(X),'pieces'); R,S,V,EE,DE,IL,PD=[np.concatenate([x[:,i] for x in X]) for i in range(7)]
print('--- 3: shown against predicted'); e=IL-PD; k=np.round(e/P); print('illumination - predicted, ms: %s'%q(e)); print('off a whole number of refreshes: median %.3f ms, 95%% %.3f'%(np.median(np.abs(e-k*P)),np.percentile(np.abs(e-k*P),95))); print('refreshes late:',{int(j):'%.1f%%'%(100*(k==j).mean()) for j in np.unique(k) if (k==j).mean()>.002})
print('predicted - release in refreshes: %s'%q((PD-R)/P)); z=(IL-R)/P; print('illumination - release off the grid, ms: %.3f'%np.median(np.abs(z-np.round(z))*P))
print('decoded until shown: %s | shown before decoded: %.1f%%'%(q(IL-DE),100*(IL<DE).mean()))
for n,i in(('shown',5),('predicted',6)):
    g=np.concatenate([np.diff(x[:,i]) for x in X]); g=g[(g>-1)&(g<100)]; h=np.round(g/P); print('from picture to picture, %s, refreshes:'%n,{int(j):'%.1f%%'%(100*(h==j).mean()) for j in range(0,6)},'mean %.2f'%h.mean())
print('refreshes late against release->done: correlation %.2f; against release->decoded: %.2f'%(np.corrcoef(k,V-R)[0,1],np.corrcoef(k,DE-R)[0,1]))
print('--- 2: how long a finished recording waits'); L=np.concatenate([x[1:,1]-(x[1:,0]+11.7) for x in X]); L=L[(L>-30)&(L<60)]
print('from recorded (release + 11.7, cautious) to taken by SteamVR: %s'%q(L))
for d in(2,4,6,8,10): print('   start %2d ms later: handed over late in %.0f%% (cautious), %.0f%% if the 4.9 ms of begin lie before the release'%(d,100*(L<d).mean(),100*(L+4.9<d).mean()))
print('--- 1: how much shorter for an even 45'); D=[]
for x in X: d=np.diff(x[:,2]); D.append(np.where((d>5)&(d<120),d,np.nan))
al=np.concatenate(D); pr=np.array([(u,v) for d in D for u,v in zip(d[:-1],d[1:]) if np.isfinite(u+v)]); print('done to done: %s, neighbours alike %.2f, mean %.1f'%(q(al),np.corrcoef(*pr.T)[0,1],np.nanmean(al)))
T=2*P
for x in(0,1,2,3,4,5,6,8,10):
    s=[]
    for b in(0,5,10):
        miss=tot=0
        for d in D:
            late=0.
            for w in d:
                if not np.isfinite(w): late=0.;continue
                late=max(0.,late+(w-x)-T);tot+=1
                if late>b: miss+=1;late=max(0.,late-P*np.ceil((late-b)/P))
        s.append(100*(1-miss/tot))
    print('   %2d ms less (mean %.1f): two refreshes kept with a reserve of 0 / 5 / 10 ms: %.0f%% / %.0f%% / %.0f%%'%(x,np.nanmean(al)-x,*s))
