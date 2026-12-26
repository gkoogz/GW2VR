# partcost.py TAG flag[+flag] [rounds]: what a live switch costs on the graphics card, PART BY PART (log line "GPU parts", every 5 s).
# Why not gpucost.py: that one adds up the whole pair, whose windows scatter by 1.3 ms; the light alone scatters by 0.22.
# One round = off and on, 16 s each, by turns 0110 1001. 6 rounds take 3.3 minutes and see about 0.1 ms in the light.
# Several flags joined with + are switched together. Afterwards every flag gets back the value it had before.
# Judge only the part you named BEFORE the run; among 20 parts one looks "clear" by chance now and then.
# partcost.py --dry: no switching, only runs the evaluation over the last 5 minutes of the log (made-up states, must show about 0).
import re,sys,time,numpy as np
R='D:/GW2VR/Claude/swarm/scratch/rig/'; C=R+'control.txt'
L='C:/Program Files (x86)/Steam/steamapps/common/Guild Wars 2/addons/GW2VR/GW2VR.log'
HOLD,SETTLE,WINDOW=16.,.8,5.05
ONCE=('source view','light match','light tiles','planes 1','mirror depth','acquire')      # once per world or not ours: scatter, no effect expected

def windows(since):
    t=open(L,encoding='utf-8',errors='ignore').read(); out=[]
    for m in re.finditer(r'(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d)\.(\d+)[^\n]*?GPU parts \d+\. Mean ms per pair over (\d+), priority \d+\.([^\n]*)',t):
        s=time.mktime(time.strptime(m[1],'%Y-%m-%d %H:%M:%S'))+float('0.'+m[2])
        if s<since or int(m[3])<20: continue
        p={k.strip():float(v) for k,v in re.findall(r'([a-z][a-z ]*?(?: 1)?) (\d+\.\d+)(?= |\.|$)',m[4])}
        p['all but once-per-world parts']=sum(v for k,v in p.items() if k not in ONCE); out.append((s,p))
    return out

def evaluate(tag,name,states):                       # states: (from, to, value)
    got=[]                                           # (index of the state, value, parts), only windows lying wholly inside one state
    for s,p in windows(states[0][0]):
        for i,(a,b,v) in enumerate(states):
            if s-WINDOW>=a+SETTLE and s<=b: got.append((i,v,p))
    n=[sum(g[1]==v for g in got) for v in(0,1)]
    print(f'{tag} {name}: windows off/on {n[0]}/{n[1]}')
    if min(n)<6: sys.exit('too few windows, no result')
    names=sorted({k for g in got for k in g[2]},key=lambda k:-np.mean([g[2].get(k,0) for g in got]))
    print(f'{"part":30}   off     on    on-off   standard error')
    for k in names:
        m={i:(v,np.mean([g[2].get(k,0) for g in got if g[0]==i])) for i,v in {(g[0],g[1]) for g in got}}
        d=np.array([(m[2*r+1][1]-m[2*r][1])*(1 if m[2*r+1][0] else -1) for r in range(len(states)//2) if 2*r in m and 2*r+1 in m])
        if len(d)<3: continue
        e=d.std(ddof=1)/len(d)**.5; o=[np.mean([x for v,x in m.values() if v==w]) for w in(0,1)]
        print(f'{k:30} {o[0]:6.2f} {o[1]:6.2f}   {d.mean():+6.2f}   {e:5.2f}{"   <-- clear" if abs(d.mean())>3*e and abs(d.mean())>=.03 else ""}')

if __name__=='__main__':
    if sys.argv[1]=='--dry':
        w=windows(0); end=w[-1][0]; k=8; a=end-k*2*HOLD
        evaluate('dry','made-up states',[(a+i*HOLD,a+(i+1)*HOLD,(0,1,1,0)[i%4]) for i in range(2*k)]); sys.exit()
    tag,flags=sys.argv[1],sys.argv[2].split('+'); rounds=int(sys.argv[3]) if len(sys.argv)>3 else 6
    now=dict(re.findall(r'([a-z][a-z0-9-]*)=([01])',open(R+'status.txt',errors='ignore').read()))
    for f in flags:
        if f not in now: now[f]='1'; print(f'{f}: not in the status list (it is cut off after 512 characters), taken as starting ON')
    def put(vals): open(C,'w').write('\n'.join(['center']+[f'flag {f} {v}' for f,v in vals]+['wave yaw 3 3 2'])+f'\n# {time.time()}\n')
    states=[]
    try:
        for r in range(rounds):
            for v in ((0,1) if (r+(r>>1))%2==0 else (1,0)):
                put([(f,v) for f in flags]); a=time.time(); time.sleep(HOLD); states.append((a,time.time(),v))
                bad=re.search(r'(\d+) not understood',open(R+'status.txt',errors='ignore').read())
                if bad and bad[1]!='0': sys.exit('the game did not understand a switch: wrong name for this build')
    finally: put([(f,now[f]) for f in flags]); print('switches back to',{f:now[f] for f in flags})
    time.sleep(1); evaluate(tag,sys.argv[2],states)
