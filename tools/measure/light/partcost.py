# partcost.py TAG flag[+flag] [rounds]: what a live switch costs on the graphics card, PART BY PART (log line "GPU parts", every 5 s).
# Why not gpucost.py: that one adds up the whole pair, whose windows scatter by 1.3 ms; the light alone scatters by 0.22.
# One round = off and on, 16 s each, by turns 0110 1001. 6 rounds take 3.3 minutes and see about 0.1 ms in the light.
# Several flags joined with + are switched together. Afterwards every flag gets back the value it had before.
# Judge only the part you named BEFORE the run; among 20 parts one looks "clear" by chance now and then.
# partcost.py --dry: no switching, only runs the evaluation over the last 5 minutes of the log (made-up states, must show about 0).
import os,re,sys,time,numpy as np
from pathlib import Path
from take import RIG
R=str(RIG)+os.sep; C=R+'control.txt'
L=Path(os.environ.get('GW2VR_LOG') or Path(os.environ.get('ProgramFiles(x86)', '.'))/'Steam/steamapps/common/Guild Wars 2/addons/GW2VR/GW2VR.log')
HOLD,SETTLE,WINDOW=16.,.8,5.05
ONCE=('source view','light match','light tiles','planes 1','mirror depth','acquire')      # once per world or not ours: scatter, no effect expected

def windows(since):
    t=L.read_text(encoding='utf-8',errors='ignore'); out=[]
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
    if len(sys.argv)<2 or (sys.argv[1]!='--dry' and len(sys.argv)<3): sys.exit('partcost.py TAG flag[+flag] [rounds] or --dry')
    if not L.is_file(): sys.exit('Set GW2VR_LOG to the local add-on log')
    if sys.argv[1]=='--dry':
        w=windows(0)
        if not w: sys.exit('No timing windows in the log')
        end=w[-1][0]; k=8; a=end-k*2*HOLD
        evaluate('dry','made-up states',[(a+i*HOLD,a+(i+1)*HOLD,(0,1,1,0)[i%4]) for i in range(2*k)]); sys.exit()
    tag,flags=sys.argv[1],sys.argv[2].split('+'); rounds=int(sys.argv[3]) if len(sys.argv)>3 else 6
    status=RIG/'status.txt'
    if not status.is_file() or time.time()-status.stat().st_mtime>10: sys.exit('No recent status from the simulator')
    now=dict(re.findall(r'([a-z][a-z0-9-]*)=([01])',status.read_text(errors='ignore')))
    for f in flags:
        if f not in now: sys.exit(f'{f} is missing from rig status. Cannot restore its original value')
    def put(vals, moving=True):
        lines=['center']+[f'flag {f} {v}' for f,v in vals]
        if moving: lines.append('wave yaw 3 3 2')
        (RIG/'partcost.tmp').write_text('\n'.join(lines)+f'\n# {time.time()}\n', encoding='ascii')
        os.replace(RIG/'partcost.tmp',C)
    states=[]
    try:
        for r in range(rounds):
            for v in ((0,1) if (r+(r>>1))%2==0 else (1,0)):
                put([(f,v) for f in flags]); a=time.time(); time.sleep(HOLD); states.append((a,time.time(),v))
                bad=re.search(r'(\d+) not understood',status.read_text(errors='ignore'))
                if bad and bad[1]!='0': sys.exit('the game did not understand a switch: wrong name for this build')
    finally: put([(f,now[f]) for f in flags],False); print('requested restore of',{f:now[f] for f in flags})
    time.sleep(1); evaluate(tag,sys.argv[2],states)
