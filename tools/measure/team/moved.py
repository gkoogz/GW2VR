# moved.py take...: did the game follow the head? A recording made while the game had lost the focus is worthless for anything in motion.
import sys,numpy as np
sys.path.insert(0,'D:/GW2VR/Claude/swarm/scratch/motion')
from take import Take
bad=0
for n in sys.argv[1:]:
    t=Take(n); c=t.cam; way=np.linalg.norm(np.diff(c[:,:3],axis=0),axis=1); front=np.unwrap(np.arctan2(c[:,3],c[:,5])); turn=np.degrees(np.ptp(front))
    q=np.array([[float(v) for v in l.split()[16:20]] for l in open(f'D:/GW2VR/Claude/swarm/scratch/motion/takes/{n}.txt')]); head=np.degrees(np.ptp(np.unwrap(2*np.arctan2(q[:,1],q[:,3]))))
    dead=head>3 and turn<.2*head; bad+=dead; print(f'{n}: head {head:.0f} deg, game camera {turn:.0f} deg, largest step {way.max():.2f} m, {len(set(t.scene))} game pictures ->','INVALID, the game did not follow (focus?)' if dead else 'ok')
sys.exit(1 if bad else 0)
