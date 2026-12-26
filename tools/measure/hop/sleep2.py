import re,sys,numpy as np
S=[];O=[];F=[]
want=('Game camera','Physical mouse','Waiting for','Camera yielded','Guild Wars 2 is','VR panel','Modifier','Game text','Game menu','Aiming','Rechecking','Game steering','Independent','Released','Pointer over')
t=lambda l:(lambda m:int(m[1])*3600+int(m[2])*60+float(m[3]) if m else None)(re.search(r'(\d\d):(\d\d):(\d\d\.\d+)',l[:30]))
for l in open(sys.argv[1],errors='ignore'):
    x=t(l); b=re.sub(r'^.*?\]\s+\[\w+\s*\]\s+','',l).strip()
    if x is None: continue
    if b.startswith(want): S.append((x,b[:70]))
    m=re.search(r'Head steering (\d), overlap (\d+\.\d+)/(\d+\.\d+)',l)
    if m: O.append((x,int(m[1]),float(m[2]),float(m[3])))
print(len(S),'status changes,',len(O),'overlap samples'); from collections import Counter
print(Counter(b for _,b in S).most_common(14))
hh=lambda x:'%02d:%02d:%04.1f'%(x//3600,x%3600//60,x%60)
def state(x):
    q=[b for a,b in S if a<=x+.05]; return q[-1] if q else '?'
O=[(x,h,a,b,state(x)) for x,h,a,b in O]; low=[o for o in O if o[2]<.7]
print('overlap of view and game picture under 0.7 in %d of %d samples'%(len(low),len(O))); print(Counter(o[4] for o in low)); print('all samples by state',Counter(o[4] for o in O).most_common(8))
for o in low[:25]: print('  ',hh(o[0]),'steering',o[1],'overlap',o[2],o[3],'|',o[4])
# how long does "aligned" last before the camera is taken again
A=[(a,b0,b1-a) for (a,b0),(b1,_) in zip(S,S[1:])]; d=np.array([x for a,b0,x in A if b0.startswith('Game camera aligned')]); print('"aligned" lasts s: median %.1f, 95%% %.1f, longest %.1f, over 10 s %d of %d'%(np.median(d),np.percentile(d,95),d.max(),(d>10).sum(),len(d))) if len(d) else 0
for name in('Waiting for clear world pixels','Waiting for headset direction','Physical mouse in control','Game camera captured','Camera yielded','Game camera did not','Aiming'):
    d=np.array([x for a,b0,x in A if b0.startswith(name)]); 
    if len(d): print('%-34s n %3d, s: median %.2f, 95%% %.2f, longest %.1f, over 1 s: %d, together %.0f s'%(name,len(d),np.median(d),np.percentile(d,95),d.max(),(d>1).sum(),d.sum()), '| at', ' '.join(hh(a) for a,b0,x in A if b0.startswith(name) and x>2)[:120])
