import re,numpy as np
t=open(r'D:\GW2VR\Claude\swarm\scratch\play-1402\p.log',errors='replace').read().replace('\0','').splitlines()
names=["other","acquire","source view","light match","light tiles","planes 1","planes 2","source end","mirror depth","solid","sky","recovery","light setup","light","background","mirror","glass","effects","late setup","late","resolve","interface","last","smooth edges","windows"]
def rows(key):
    out=[]
    for l in t:
        if key not in l: continue
        b=l.split(':',3)[-1] if key=='GPU parts quiet' else l
        d={}
        for n in names:
            m=re.search(r'(?<![a-z] )(?<![a-z])'+re.escape(n)+r' (\d+\.\d+)',l.split('priority')[-1] if 'priority' in l else l.split(' ms.')[-1])
            d[n]=float(m[1]) if m else 0.
        out.append([d[n] for n in names])
    return np.array(out)
M=[l for l in t if re.search(r'GPU parts \d+\.',l)];Q=[l for l in t if 'GPU parts quiet' in l]
print(M[50][60:700]);print(Q[50][60:700])
def table(L):
    R=np.zeros((len(L),len(names)))
    for i,l in enumerate(L):
        s=l[l.index('ms'):]
        for j,n in sorted(enumerate(names),key=lambda x:-len(x[1])):
            m=re.search(r'(?:^|[ .\d])'+re.escape(n)+r' (\d+\.\d+)',s)
            if m: R[i,j]=float(m[1]);s=s.replace(m[0],' ',1)
    return R
a,b=table(M),table(Q)
print(len(a),len(b));o=np.argsort(-np.median(b,0))
print('%-14s %8s %8s %8s'%('part','mean','quiet','q 90%'))
for j in o: print('%-14s %8.2f %8.2f %8.2f   in %3.0f %% of windows'%(names[j],np.median(a[:,j]),np.median(b[:,j]),np.percentile(b[:,j],90),100*(b[:,j]>0).mean()))
print('sum of row sums: mean %.2f quiet %.2f; without light quiet %.2f'%(np.median(a.sum(1)),np.median(b.sum(1)),np.median(b.sum(1)-b[:,names.index('light')])))
f=np.array([float(re.search(r'Intervals \d+, fresh (\d+)',l)[1])/float(re.search(r'Intervals (\d+)',l)[1]) for l in t if 'Stereo window' in l]);n=min(len(f),len(a));f=f[:n]
print('share of pairs with a new world: median %.2f, 5/95 %% %.2f %.2f'%(np.median(f),*np.percentile(f,[5,95])))
print('part: mean = every pair + per world x share; quiet per run x share')
for j in o[:22]:
    s,i=np.polyfit(f,a[:n,j],1);print('%-14s every pair %6.2f  per world %6.2f  corr %5.2f | mean/quiet %.2f'%(names[j],i,s,np.corrcoef(f,a[:n,j])[0,1],np.median(a[:n,j]/np.maximum(b[:n,j],.02))))
