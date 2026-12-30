"""Isolated hardware timing after the corresponding WARP gate. No game or display work."""
import argparse
import hashlib
import json
import re
from pathlib import Path
from statistics import median
import subprocess
import tempfile
import time

import WarpHalfCheck as w
from BenchLab import SOURCE, Lab, directory, exclusive, load_json, plain, sha, write_json
from BenchPlan import MIB
from BenchRun import checked_id, host_info, now
from WarpHalfCheck import check, once

MODES=('paired','split','sham')


def identity():
    return dict(w.fingerprint(),driver=sha(plain(SOURCE/'tools/PairHalfGate.py')),
                template=sha(plain(SOURCE/'tools/PairHalfGate.inl')))


def assemble():
    lit,cpp=w.harness()
    cpp=once(cpp,'throw std::runtime_error("WARP mismatch");',
             'throw std::runtime_error("Hardware mismatch");')
    raw=plain(SOURCE/'tools/PairHalfGate.inl').read_text('utf8')
    device,loop,main=raw.split('//@@\n')
    lit=once(lit,'float gatePoison{};', '''float gatePoison{};
    ID3D11Query *gateBegin{},*gateEnd{},*gateStats{};''')
    lit=once(lit,'guided{},read{},first{};', 'guided{},read{},first{},rest{};')
    lit=once(lit,'ctx->OMSetDepthStencilState(restOnly_.Get(),0);',
             'gate.rest=true;ctx->OMSetDepthStencilState(restOnly_.Get(),0);')
    lit=once(lit,'''ctx->ClearRenderTargetView(to[1],sentinel);
                shadeEye(ctx);''', '''if(gateFirst)ctx->ClearRenderTargetView(to[1],sentinel);
                if(gateStats)ctx->Begin(gateStats);
                if(gateBegin)ctx->End(gateBegin);
                shadeEye(ctx);
                if(gateEnd)ctx->End(gateEnd);
                if(gateStats)ctx->End(gateStats);''')
    cpp=cpp[:cpp.index('    Cost() {')]+device+cpp[cpp.index('    void finish() {'):]
    cpp=once(cpp,'void run(unsigned id,const std::string& suite) {',
             'void run(unsigned id,const std::string& suite,bool tail) {')
    token='        const auto sourceZ=pull<float>'
    cpp=once(cpp,token,loop+token)
    cpp=cpp[:cpp.index('int main(')]+main
    check(cpp.count('D3D11CreateDevice(')==cpp.count('D3D_DRIVER_TYPE_UNKNOWN')==1 and
          'D3D_DRIVER_TYPE_WARP' not in cpp and 'D3D_DRIVER_TYPE_HARDWARE' not in cpp,
          'Adapter selection drift')
    return lit,cpp


def compile_gate(lab,tmp,prior):
    cfg=lab.cache()
    env={k:v for k,v in lab.dev_env().items() if not k.upper().startswith('GW2VR_')
         and k.upper() not in ('CL','_CL_','LINK','_LINK_')}
    hdr,video=w.dependencies(lab)
    compiler=Path(cfg['CMAKE_CXX_COMPILER'])
    inputs=dict(fixed=sha(hdr),video=sha(video),compiler=sha(compiler))
    check(all(prior[k]==v for k,v in inputs.items()),'Retained support or compiler changed')
    w.headers(tmp)
    lit,cpp=assemble()
    for name,source in (('WarpGateLit.h',lit),('PairHalfGate.cpp',cpp)):
        with (tmp/name).open('xb') as out:
            out.write(source.encode('utf8'))
    flags='/nologo /std:c++17 /EHsc /O2 /MT /utf-8 /permissive- /bigobj /DNDEBUG ' \
          '/DGW2VR_FIXED_SHADERS /DNOMINMAX /DUNICODE /D_UNICODE /DWIN32 /D_WINDOWS /DWIN32_LEAN_AND_MEAN'
    inc=(tmp/'tests',hdr.parent,tmp/'tools',tmp/'src',tmp/'third_party'/'good_render')
    libs='d3d11 dxgi d3dcompiler user32 gdi32 dwmapi dwrite d2d1 windowscodecs ole32 shell32 advapi32 bcrypt'
    cmd=[compiler,*flags.split(),*('/I'+str(p) for p in inc),'PairHalfGate.cpp','/FePairHalfGate.exe',
         video,*(n+'.lib' for n in libs.split())]
    result=subprocess.run(cmd,cwd=tmp,env=env,timeout=300,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    if result.returncode:
        print(result.stdout.decode('utf8',errors='replace')[-2000:])
        raise ValueError('Compilation failed')
    check(inputs==dict(fixed=sha(hdr),video=sha(video),compiler=sha(compiler)),'Support changed')
    exe=plain(tmp/'PairHalfGate.exe')
    return exe,dict(inputs,exe=sha(exe),header=sha(tmp/'WarpGateLit.h'),source=sha(tmp/'PairHalfGate.cpp'))


def prerequisite(lab,record):
    path=plain(lab.lab/('warp-half-'+checked_id(record)+'.json'))
    old=load_json(path)
    check(old['status']=='equal on exercised WARP paths' and old['model']=='warp-half-exact-1' and
          old['control']==w.B and old['candidate']==w.S and old['receipt']==w.VIEWS and
          old['suite'] in ('smoke','matrix') and old['build']==w.fingerprint(),
          'Require successful corresponding WARP receipt with the same source')
    for key,src in zip(('header','source'),w.harness()):
        check(hashlib.sha256(src.encode('utf8')).hexdigest()==old['binaries'][key],'WARP source mismatch')
    plan=w.plan(lab,old['suite'])
    check([(k,t,[x['inputSha256'] for x in refs]) for k,_,t,refs in plan]==
          [(g['key'],g['kind'],g['inputs']) for g in old['groups']],'Changed input set')
    return old,plan,sha(path)


def invoke(lab,exe,adapter,mode,folder,kind,refs,record):
    w.steady(lab)
    check(record['identity']==identity() and record['binary']['exe']==sha(exe),'Probe changed')
    env={k:v for k,v in lab.env.items() if not k.upper().startswith('GW2VR_')}
    env['GW2VR_SHADER_CACHE']=lab.env['GW2VR_SHADER_CACHE']
    if kind=='incident':
        env['GW2VR_COST_INCIDENT']='1'
    proc=subprocess.run([exe,'--hardware',str(adapter),mode,*(str(x['pose']) for x in refs)],
                        cwd=folder,env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=240)
    if proc.returncode:
        record['groups'][-1]['failedExit']=proc.returncode
        error=proc.stderr.decode('utf8',errors='replace').replace('\r','')
        attempts=re.findall(r'^pose (\d+) step (\d+) side (\d+)$',error,re.M)
        if attempts:
            record['groups'][-1]['lastAttempt']=list(map(int,attempts[-1]))
        match=re.search(r'^(half RGBA16F|valid half depth|D16|recovery owner|first RGBA|final RGBA|final D32)'
                        r' changed (\d+) of (\d+) samples',error,re.M)
        if match:
            record['groups'][-1]['mismatch']=dict(attachment=match[1],different=int(match[2]),count=int(match[3]))
        print(error[-700:])
        raise ValueError('Hardware draw, equality or query failure')
    lines=[json.loads(l) for l in proc.stdout.decode('ascii').splitlines()]
    seen=[r['adapter'] for r in lines if 'adapter' in r]
    check(len(seen)==(len(refs) if kind=='incident' else 1) and
          all(a[0]==adapter and record.setdefault('adapter',a)==a for a in seen),'Unexpected adapter')
    check(all(w.input_key(folder,kind,x['pose'])==x['inputSha256'] for x in refs),'Fixture changed')
    check(record['identity']==identity() and record['binary']['exe']==sha(exe),'Changed during run')
    return [r for r in lines if 'adapter' not in r]


def band(pairs,ratio):
    # Input is (B ms, S ms, leading arm, timestamp tick ms) at each sequence.
    b,s,lead,tick=zip(*pairs)
    d=[x-y for x,y in zip(b,s)]
    mid=median(d)
    mad=median(abs(x-mid) for x in d)
    threshold=max(ratio*median(b),mad,8*max(tick))
    orders=[median(x for x,o in zip(d,lead) if o==side) for side in (0,1)]
    return dict(b=median(b),s=median(s),delta=mid,mad=mad,orders=orders,limit=threshold,
                pairedPct=100*mid/median(b) if median(b)>0 else None,
                wins=sum(x>0 for x in d),above=min(orders)>threshold and sum(x>0 for x in d)*4>=3*len(d),
                drift=abs(mid)>threshold or max(map(abs,orders))>max(threshold,2*mad),
                maxB=max(b),maxS=max(s))


def evaluate(rows,ref,programs,mode,cached):
    n=4 if cached else 8
    check(len(rows)==2*n,'Missing timed rows')
    series={key:[] for key in ('charged','eyes','call0','call1','copy','issue')}
    if not cached:
        series['reference']=[]
        if mode=='split':
            series['grid']=[]
    for i in range(n):
        lead=(i^(i>>1))&1
        pair=rows[2*i:2*i+2]
        check([r['order'] for r in pair]==[0,1] and pair[0]['flags']==pair[1]['flags'],'Order or flags')
        values=[]
        for arm in (0,1):
            r=pair[lead^arm]
            check(r['iteration']==i and r['arm']==arm and r['cache']==cached and r['built']==2*(1-cached)
                  and [r['width'],r['height']]==ref['size'] and r['hz']>0 and
                  r['program']==programs[0 if mode=='sham' else arm],'Inconsistent timed row')
            tick=1000/r['hz']
            a,b,c,d,g,h=[x*tick for x in r['ticks']]
            check(b>0 and d>0 and c>=0 and (cached or a>0) and
                  ((0<g<=b and 0<h<=d) if mode=='split' and not cached else (g==h==0)),'Clock span')
            values.append(dict(charged=b+d+(0 if cached else a),eyes=b+d,reference=a,
                               call0=b,call1=d,copy=c,issue=r['issueUs']/1000,grid=g+h,tick=tick))
        for name,target in series.items():
            b,s=values
            target.append((b[name],s[name],lead,max(b['tick'],s['tick'])))
    return {k:band(v,.015 if k=='eyes' else .03) for k,v in series.items()}


def verify(group,prev,refs):
    proof=group['check']
    check([(r['pose'],r['step']) for r in proof]==[(r['pose'],i) for r in refs for i in range(7)],
          'Missing hardware proof steps')
    for nowrow,oldrow in zip(proof,prev['observations'],strict=True):
        check(all(nowrow[k]==oldrow[k] for k in ('pose','step','width','height','side','before','built',
                  'guide','read','B','S','translator','fixedHalf')),'WARP and hardware selections differ')


def inspect(group,refs,mode):
    summaries=[]
    proof=group['check']
    raw=group['raw']
    check(all(r['pose'] in [x['pose'] for x in refs] and r['cache'] in (0,1) for r in raw),'Unknown view')
    for ref in refs:
        pose=ref['pose']
        natural=next(r for r in proof if r['pose']==pose)
        data=[r for r in raw if r['pose']==pose]
        tail=group['kind']=='incident' or ref is refs[-1]
        check(len(data)==20+(10 if tail else 0),'Unexpected sample count')
        ps=[r['ps'] for r in data if r.get('point')==0]
        check(len(ps)==2 and min(ps)>0,'No half invocation counts')
        endpoints=[r for r in data if 'point' in r]
        check(sorted((r['cache'],r['point'],r['arm']) for r in endpoints)==
              [(c,e,a) for c,e in ([(0,0),(0,1)]+([(1,1)] if tail else [])) for a in (0,1)],
              'Missing endpoint checks')
        def metrics(cache):
            subset=[r for r in data if 'point' not in r and r['cache']==cache]
            return evaluate(subset,ref,[natural['B'],natural['S']],mode,cache)
        fresh=metrics(0)
        reuse=metrics(1) if tail else {}
        clean=not fresh['reference']['drift'] and (not tail or not reuse['charged']['drift'])
        signal=(clean and fresh['charged']['above'] and fresh['eyes']['above'] and
                min(fresh['call0']['delta'],fresh['call1']['delta'])>0)
        width,height=ref['size']
        sites=((width+1)//2)*((height+1)//2)
        if mode=='split':
            fresh['grid']['deltaNsPerSite']=fresh['grid']['delta']*1e6/(2*sites)
        summaries.append(dict(pose=pose,fresh=fresh,cached=reuse,controlsQuiet=clean,
                              sitesPerEye=sites,coldPSPerSite=[v/sites for v in ps],
                              pairedSignal=mode=='paired' and signal))
    return summaries


def run(lab,args):
    w.steady(lab)
    target=lab.lab/('pair-half-'+checked_id(args.record)+'.json')
    check(not target.exists(),'Use a new record ID')
    lab.storage(256*MIB)
    start=time.monotonic()
    result=dict(model='hardware-half-1',started=now(),mode=args.mode,identity=identity(),groups=[],
                control=w.B,candidate=w.S,status='incomplete')
    try:
        prior,plan,proof=prerequisite(lab,args.warp_record)
        result.update(warp=proof,suite=prior['suite'],system=host_info())
        with tempfile.TemporaryDirectory(prefix='pair-half-',dir=lab.lab/'tmp') as folder:
            exe,result['binary']=compile_gate(lab,directory(folder),prior['binaries'])
            for (key,src,kind,refs),old in zip(plan,prior['groups'],strict=True):
                group=dict(key=key,kind=kind,inputs=old['inputs'])
                result['groups'].append(group)
                def launch(mode):
                    return invoke(lab,exe,args.adapter,mode,src,kind,refs,result)
                group['phase']='hardware verification'
                group['check']=launch(prior['suite'])
                verify(group,old,refs)
                group['phase']='hardware timing'
                group['raw']=launch(args.mode)
                group['phase']='validation'
                group['summary']=inspect(group,refs,args.mode)
                group['phase']='complete'
                for x in group['summary']:
                    m=x['fresh']['charged']
                    print(key,x['pose'],args.mode,'B minus other ms',round(m['delta'],4),
                          'order medians',*[round(v,4) for v in m['orders']],
                          'limit',round(m['limit'],4),'quiet controls',x['controlsQuiet'])
        w.steady(lab)
        check(sha(plain(lab.lab/('warp-half-'+args.warp_record+'.json')))==proof and
              result['system']==host_info() and w.plan(lab,prior['suite'])==plan and
              identity()==result['identity'],'Conditions changed')
        all_pass=all(x['pairedSignal'] for g in result['groups'] for x in g['summary'])
        result['status']='offline paired signal' if all_pass else 'diagnostic only or hold'
    except BaseException as e:
        result['failureType']=type(e).__name__
        raise
    finally:
        result['seconds']=round(time.monotonic()-start,3)
        try:
            lab.storage(2*MIB,inspect=False)
            write_json(target,result)
        finally:
            lab.storage(0)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--lab',required=True,type=Path)
    p.add_argument('--record',required=True)
    p.add_argument('--warp-record',required=True)
    p.add_argument('--adapter',type=int,required=True)
    p.add_argument('--mode',choices=MODES,default='paired')
    args=p.parse_args()
    check(0<=args.adapter<=31,'Select an approved local adapter')
    lab=Lab(args.lab)
    lab.cache()
    with exclusive(lab.root):
        run(lab,args)
