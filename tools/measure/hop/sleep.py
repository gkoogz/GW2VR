# Does the game's camera stop following the head? Lines "Cone steering" of a session log.
import re,sys,numpy as np
f=sys.argv[1]; R=[]
for l in open(f,errors='ignore'):
    m=re.match(r'(?:\S+ )?(\d\d):(\d\d):(\d\d\.\d+).*?Cone steering (\w+)\. (.*?) Camera yaw (-?[\d.]+), character yaw (-?[\d.]+), pitch (-?[\d.]+) deg\. Head error (-?[\d.]+) deg, moves (\d+), samples (\d+),.*?Manual yields (\d+), resumed (\d+)',l)
    if m: g=m.groups(); R.append((int(g[0])*3600+int(g[1])*60+float(g[2]),g[3],g[4],float(g[5]),float(g[8]),int(g[9]),int(g[10]),int(g[11]),int(g[12])))
print(len(R),'lines,',R[0][0],R[-1][0]); from collections import defaultdict
T=defaultdict(float);N=defaultdict(int);E=defaultdict(list);long=[]
for a,b in zip(R,R[1:]):
    d=min(b[0]-a[0],30); k=(a[1],a[2][:60]); T[k]+=d;N[k]+=1;E[k].append(abs(a[4]))
tot=sum(T.values())
for k in sorted(T,key=lambda k:-T[k])[:14]: print('%5.0f s %4.1f%% n %4d | error deg median %.1f 95%% %.1f max %.1f | %s: %s'%(T[k],100*T[k]/tot,N[k],np.median(E[k]),np.percentile(E[k],95),max(E[k]),*k))
print('stretches of 2 s and more with the camera more than 15 deg off the head:')
s=None
for i,r in enumerate(R+[(R[-1][0]+1,'','',0,0,0,0,0,0)]):
    bad=abs(r[4])>15
    if bad and s is None:s=i
    if not bad and s is not None:
        d=r[0]-R[s][0]
        if d>=2: q=R[s:i]; print('  %02d:%02d:%04.1f %5.1f s, error up to %.0f, moves +%d, states: %s'%(R[s][0]//3600,R[s][0]%3600//60,R[s][0]%60,d,max(abs(x[4]) for x in q),q[-1][5]-q[0][5],'; '.join(sorted(set(x[1]+' '+x[2][:40] for x in q)))[:170]))
        s=None
