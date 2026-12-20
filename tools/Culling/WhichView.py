"""Count which recorded game view supplied winning tagged depth in stereo."""
from pathlib import Path
from collections import Counter
import re
import numpy as np
import MeasureRegisteredRear as m

def count(root,key):
    frames={int(seq):float(yaw) for seq,yaw in re.findall(
        r"Trace frame \d+ \| sequence (\d+) \| yaw ([\d.]+)",(root/"trace.txt").read_text())}
    results={}
    for eye in "LR":
        path=root/"build"/"eyes"/f"tags{key}-{eye}.bin"
        low,z=m.read(path,tagged=True)
        tags=np.fromfile(path,"<u4",count=m.W*m.H).reshape(z.shape)
        valid=(tags!=0xffffffff)&(tags!=0)&(z>0)
        index=np.flatnonzero(valid)
        for region,mask in m.regions(index,low).items():
            if "flank" in region:continue
            seq=tags.ravel()[index[mask]]>>16
            ids,num=np.unique(seq,return_counts=True)
            results.setdefault(region,Counter()).update({frames[int(i)]:int(n) for i,n in zip(ids,num)})
    print("Pose",key)
    for region,row in results.items():
        print(region,sum(row.values()),dict(row))
if __name__=="__main__":
    import sys
    for k in (62,79,93):count(Path(sys.argv[1]),k)

