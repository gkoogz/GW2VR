"""Local, pre-interface visual proof for True Depth. Never score this take for speed."""
import hashlib
import json
from pathlib import Path
import struct

import numpy as np

HEADER=struct.Struct("<4Id20f")
SIZE=640
MARKS=(6.,9.56,10.12,11.94,15.41,21.38,22.63,27.72)


def proof(path):
    if path.stat().st_size!=HEADER.size+16*SIZE*SIZE:
        raise ValueError("Incomplete world proof")
    raw=path.read_bytes()
    magic,n,mark,eye,time,*data=HEADER.unpack_from(raw)
    if (magic!=0x31504454 or n!=SIZE or eye not in (0,1) or mark>=len(MARKS)
            or not MARKS[mark]<=time<MARKS[mark]+.8 or not np.isfinite(data).all()):
        raise ValueError("Invalid world proof")
    right,up,fwd,lens,fov=np.array(data).reshape(5,4)
    if not (fov[0]<0<fov[1] and fov[2]<0<fov[3] and lens[0]>0>lens[1] and lens[2]>.08 and 0<lens[3]<=1):
        raise ValueError("Invalid projection")
    stack=np.frombuffer(raw,offset=HEADER.size,dtype=np.uint8).reshape(4,n,n,4)
    a,b,black,white=stack[:,:,:,:3]
    mask=white.astype(np.int16)-black
    if np.min(mask)<-1 or np.ptp(mask,axis=2).max()>2:
        raise ValueError("Inconsistent linear dye response")
    fraction=np.clip(mask.mean(axis=2)/255.,0.,1.)
    delta=np.max(abs(b.astype(np.int16)-a),axis=2)
    x=(np.arange(n)+.5)/n
    h=(fov[0]+x*(fov[1]-fov[0]))[None,:]
    v=(fov[3]+x*(fov[2]-fov[3]))[:,None]
    ray=[h*right[i]+v*up[i]+fwd[i] for i in range(3)]
    forward=np.maximum(ray[2],.001)
    aperture=np.maximum(abs(ray[0]/forward*lens[0]),abs(ray[1]/forward*lens[1]))
    core=(aperture<.38)&(ray[2]>.001)
    outer=(aperture>.55)|(ray[2]<=.001)
    center=(abs(h)<.20)&(abs(v)<.20)
    feather=(fraction>.01)&(fraction<.99)
    def share(m,value):
        return round(100*float(np.mean(value[m])),3) if np.any(m) else None
    record=dict(mark=mark,eye=eye,seconds=round(time,4),fileSha256=hashlib.sha256(raw).hexdigest(),
                angle=round(float(np.degrees(np.arccos(np.clip(fwd[2],-1.,1.)))),3),
                distance=round(float(np.linalg.norm([v[3] for v in (right,up,fwd)])),3),
                live=round(float(fraction.mean())*100,3),core=share(core,fraction),
                coreHolePct=share(core,fraction<.01),outer=share(outer,fraction),
                coreArea=round(100*float(core.mean()),3),center=share(center,fraction),
                feather=round(float(feather.mean())*100,3),change=share(core,delta>8),
                outerDiff=share(fraction==0,delta>1),blendShift=share(feather,delta>64))
    return record,a,b,fraction


def inspect(folder):
    run=json.loads((folder/"Run.json").read_text(encoding="utf-8-sig"))
    trial=run["trial"]
    if trial["variant"]!="tdinspect" or trial["takes"][-1]["arm"]!="V":
        raise ValueError("No independent untimed take requested")
    n=len(trial["takes"])
    paths=[folder/f"center-{n:02}-{m:02}-{i}.tdp" for m in range(len(MARKS)) for i in range(2)]
    if set(paths)!=set(folder.glob("*.tdp")):
        raise ValueError("Unexpected or missing stereo samples")
    records=[]
    for j,path in enumerate(paths):
        r=proof(path)[0]
        if (r["mark"]!=j//2 or r["eye"]!=j%2 or
                (j%2 and r["seconds"]!=records[-1]["seconds"])):
            raise ValueError("Unpaired display poses")
        records.append(r)
    return records


if __name__=="__main__":
    import argparse
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory",type=Path)
    args=parser.parse_args()
    print(json.dumps(inspect(args.directory),indent=2,allow_nan=False))
