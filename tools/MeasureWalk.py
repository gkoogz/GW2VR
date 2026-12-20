"""Measure WalkingTests courtyard PPMs. Pass the output folder as an argument."""
import sys
from pathlib import Path
import numpy as np
root=Path(sys.argv[1])
def frame(i,eye):
 d=(root/f'pose{i}-{eye}.ppm').read_bytes().split(b'\n',3)[3]
 return np.frombuffer(d,np.uint8).reshape(800,896,3).astype(np.int16)
def mask(v):return v.max(-1)>8
def pc(n,d):return round(100*n/d,3) if d else 0
totals=np.zeros(5,dtype=np.int64)
for a in range(12):
 counts=np.zeros(5,dtype=np.int64)
 for s in 'LR':
  b,h,t=(frame(i+a,s) for i in (0,12,24))
  x,y,z=map(mask,(b,h,t))
  recovered=~x&y&z
  accurate=(abs(h-t).max(-1)<=8)
  counts += [(x&z).sum(),(y&z).sum(),z.sum(),recovered.sum(),(accurate&recovered).sum()]
 totals+=counts
 print(a*30,'present / with history / recovered matching color',pc(counts[0],counts[2]),pc(counts[1],counts[2]),pc(counts[4],counts[3]))
print('Total',totals,pc(totals[0],totals[2]),pc(totals[1],totals[2]),pc(totals[4],totals[3]))
