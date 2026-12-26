"""Offline GPU comparisons using the handover/light-tool LightingCost executable.

Inputs stay read-only. No game or headset is started. The optional no-fine
variant is a cost ceiling, never a candidate to enable in a player's build.
"""
import argparse
import csv
import io
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import numpy as np

LIMIT={'GW2VR_COST_LIMIT':'11,1'}
LATER={'GW2VR_COST_REPEAT':'1'}
VARIANTS={
    'fresh':{},
    'prior':LATER,
    'lasting':dict(LATER,**LIMIT),
    'no-fine':dict(LATER,**LIMIT,GW2VR_COST_NOFINE='1'),
    'kept':dict(LATER,**LIMIT,GW2VR_SWITCH_ON='keep-picture'),
    'strip':dict(LATER,GW2VR_SWITCH_ON='strip-estimates'),
}
PATHS={'still':{}}
PATHS.update({f'{i}deg':{'GW2VR_COST_TURN':str(i)} for i in (1,3,6)})
PATHS.update({f'{i}cm':{'GW2VR_COST_MOVE':str(i/100)} for i in (20,40,80)})


def read_times(output,size,pose,samples):
    rows=list(csv.DictReader(io.StringIO(output)))
    if len(rows)!=samples:
        raise ValueError(f'{len(rows)} measured pairs, expected {samples}')
    values=[]
    for i,line in enumerate(rows):
        if (int(line['pose']),int(line['width']),int(line['height']),int(line['repeat']))!=(pose,size,size,i):
            raise ValueError(f'Unexpected measurement dimensions, pose or sequence: {line}')
        values.append([float(line[k]) for k in ('eye_gpu_ms','second_eye_gpu_ms')])
    sides=np.array(values)
    if not np.isfinite(sides).all() or not (sides>0).all():
        raise ValueError('Missing or invalid GPU timestamps')
    return sides.sum(axis=1)


def run(exe,folder,pose,mode,path,side,samples,dump=None,lens=None):
    env={k:v for k,v in os.environ.items() if not k.startswith(('GW2VR_COST_','GW2VR_SWITCH_'))}
    env.update(VARIANTS[mode])
    if mode!='fresh':
        env.update(PATHS[path])
    if lens:
        env['GW2VR_COST_LENS']=lens
    if dump:
        env.update(GW2VR_COST_HASH='1',GW2VR_COST_DUMP=str(dump))
    proc=subprocess.run([str(exe),'--gpu','--scale',str(side),str(side),str(samples),str(pose)],
                        cwd=folder,env=env,capture_output=True,text=True,timeout=180)
    if proc.returncode:
        raise RuntimeError(f'LightingCost failed ({proc.returncode}): {proc.stderr[-640:]}')
    values=read_times(proc.stdout,side,pose,samples)
    image=None
    if dump:
        if dump.stat().st_size!=side*side*4:
            raise ValueError('Wrong byte count in the rendered eye')
        image=np.fromfile(dump,dtype=np.uint8).reshape(side,side,4)
        dump.unlink()
    return float(np.median(values)),image


def difference(base,other):
    delta=np.abs(base[:,:,:3].astype(np.int16)-other[:,:,:3].astype(np.int16)).max(axis=2)
    return float(delta.mean()),float(np.mean(delta>8)*100),float(np.mean(delta>20)*100),int(delta.max())


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe',required=True,type=Path,help='LightingCost.exe from the isolated light tool branch')
    parser.add_argument('--scene',nargs=3,action='append',required=True,metavar=('NAME','DIRECTORY','POSE'))
    parser.add_argument('--size',default=1822,type=int,help='Square eye width, unchanged across all variants')
    parser.add_argument('--rounds',default=5,type=int)
    parser.add_argument('--samples',default=8,type=int)
    parser.add_argument('--motion',nargs='+',choices=PATHS,default=['still'])
    parser.add_argument('--variants',nargs='+',choices=VARIANTS,default=['lasting','no-fine'])
    parser.add_argument('--lens',help='Signed tangents and optional yaw, as supported by LightingCost')
    parser.add_argument('--csv',type=Path,help='New local file for individual round medians and errors')
    args=parser.parse_args()
    if not (256<=args.size<=4096 and 1<=args.samples<=30 and 1<=args.rounds<=50):
        parser.error('Invalid eye size, sample count or rounds')
    exe=args.exe.resolve(strict=True)
    work=[]
    for name,folder,number in args.scene:
        base=Path(folder).resolve(strict=True)
        if not 0<=int(number)<100 or not (base/'eyes.tsv').is_file() or not (base/'camera.tsv').is_file():
            parser.error('Each scene needs its camera tables and a pose index from 0 to 99')
        work.append((name,base,int(number)))
    if len(set(args.variants))!=len(args.variants) or len(set(args.motion))!=len(args.motion):
        parser.error('Duplicate motion or variant')
    output=args.csv.open('x',newline='',encoding='utf-8') if args.csv else None
    try:
        if output:
            writer=csv.writer(output)
            writer.writerow(['scene','pose','eye_px','motion','method','round','pair_ms',
                             'avg_max_channel_error','percent_over_8','percent_over_20','max_error'])
        with TemporaryDirectory(prefix='gw2vr-light-') as directory:
            dump=Path(directory)/'sample.bin'
            for name,folder,pose in work:
                _,ref=run(exe,folder,pose,'fresh','still',args.size,1,dump,args.lens)
                print(f'{name}, pose {pose}, {args.size} px, {args.samples} samples per round',flush=True)
                for path in args.motion:
                    rounds={v:[] for v in args.variants}
                    errors={}
                    for q in range(args.rounds):
                        # Reverse the order on alternate rounds to balance drift.
                        for mode in (args.variants if q%2==0 else args.variants[::-1]):
                            ms,eye=run(exe,folder,pose,mode,path,args.size,args.samples,
                                       dump if q==0 else None,args.lens)
                            if eye is not None:
                                errors[mode]=difference(ref,eye)
                            rounds[mode].append(ms)
                            if output:
                                writer.writerow([name,pose,args.size,path,mode,q,ms,*errors[mode]])
                                output.flush()
                    for mode,values in rounds.items():
                        mean,eight,twenty,worst=errors[mode]
                        print(f'  {path:>6} {mode:>8}  {np.median(values):6.3f} ms/pair '
                              f'({min(values):.3f} to {max(values):.3f})   vs fresh eye '
                              f'mean {mean:.3f}, >8 {eight:.3f}%, >20 {twenty:.3f}%, max {worst}',flush=True)
                    if len(args.variants)>1:
                        first=args.variants[0]
                        for mode in args.variants[1:]:
                            diff=np.array(rounds[mode])-rounds[first]
                            print(f'    {mode} minus {first} median paired change {np.median(diff):+.3f} ms, '
                                  f'faster {int((diff<0).sum())}/{len(diff)} rounds',flush=True)
    finally:
        if output:
            output.close()


if __name__=='__main__':
    try:
        main()
    except (ValueError,RuntimeError,OSError,subprocess.TimeoutExpired) as error:
        sys.exit(str(error))
