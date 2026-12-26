# parts.py: where the time of one eye (left) goes, by pass, head still. first/later pair, kept picture off/on.
import subprocess,os,numpy as np
A='D:/GW2VR/Claude/swarm/scratch/capture/cost/'; E='D:/GW2VR/Claude/swarm/out/panes/l/LightingCost.exe'
N=['before mark 0','copy of plain picture','gap search','gap filling','sky bands','estimates','main or kept pass','rest pass','keeping, end']
for sc in ('turn10','jungle'):
  for nm,env in [('now, first',{}),('now, later',{'GW2VR_COST_REPEAT':'1'}),('kept, first',{'GW2VR_SWITCH_ON':'keep-picture'}),('kept, later',{'GW2VR_SWITCH_ON':'keep-picture','GW2VR_COST_REPEAT':'1'})]:
    M=[];X=[]
    for _ in range(4):
        q=subprocess.run([E,'--gpu','8','8'],cwd=A+sc,env={**os.environ,**env,'GW2VR_COST_PARTS':'1'},capture_output=True,text=True)
        M+=[list(map(float,l.split()[1:])) for l in q.stderr.splitlines() if l.startswith('parts')]; X+=[[float(v) for v in l.split(',')[5:7]] for l in q.stdout.splitlines()[1:]]
    M=np.median(M,0);X=np.median(X,0); print(f'{sc} {nm}: eye 1 {X[0]:.2f}, eye 2 {X[1]:.2f} ms | '+', '.join(f'{a} {b:.3f}' for a,b in zip(N,M)),flush=True)
