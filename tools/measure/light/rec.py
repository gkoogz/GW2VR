# rec.py name pairs x y w h -- control lines...   waits until the files are there
import sys,time,os
a=sys.argv[1:7]; extra=sys.argv[7:]
c='D:/GW2VR/Claude/swarm/scratch/rig/control.txt'; f='D:/GW2VR/Claude/swarm/scratch/motion/takes/'+a[0]+'.txt'
if os.path.exists(f): os.remove(f)
home=['center']+([f"head yaw {os.environ['BASE']} x 0"] if 'BASE' in os.environ else [])
lines=home+extra+['record '+' '.join(a)]
open(c,'w').write('\n'.join(home)+'\n# %f\n'%time.time()); time.sleep(1.5)
d=float(os.environ.get('DELAY','0'))
if d:
    open(c,'w').write('\n'.join(lines[:-1])+'\n# %f\n'%time.time()); time.sleep(d); lines=lines[-1:]
open(c,'w').write('\n'.join(lines)+'\n# %f\n'%time.time())
for _ in range(110):
    time.sleep(.5)
    if os.path.exists(f): print(a[0],'done',sum(1 for _ in open(f)),'pairs'); break
else: print('no file; ',[l for l in open('D:/GW2VR/Claude/swarm/scratch/rig/status.txt') if 'control' in l or 'saved' in l])
