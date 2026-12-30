"""Untimed, hardware-only attribution for the Meadow 0 half-grid discrepancy."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

import PairHalfGate as pair
import WarpHalfCheck as w
from BenchLab import SOURCE, Lab, directory, exclusive, load_json, plain, sha, write_json
from BenchPlan import MIB
from BenchRun import checked_id, host_info, now
from WarpHalfCheck import check, once

MODEL='half-diff-1'


def identity():
    return dict(pair.identity(),diff=sha(plain(SOURCE/'tools/HalfGridDiff.py')),
                helper=sha(plain(SOURCE/'tools/HalfGridDiff.inl')))


def assemble():
    lit,cpp=pair.assemble()
    extra,report=plain(SOURCE/'tools/HalfGridDiff.inl').read_text('utf8').split('//@@\n')
    # No timing branch or timing entry point in this process.
    cpp=cpp[:cpp.index('        if(suite=="paired"')]+cpp[cpp.index('        const auto sourceZ=pull<float>'):]
    coverage=cpp[cpp.index('            size_t valid=0,matched=0'):cpp.index('            std::printf("{\\"pose\\":%u,\\"step\\"')]
    coverage=coverage.replace('a.','sample.')
    report=once(report,'                // COVERAGE',coverage.rstrip())
    cpp=cpp[:cpp.index('            same(a.light,b.light,"half RGBA16F");')]+report
    cpp=once(cpp,'    void run(unsigned id,const std::string& suite,bool tail) {',extra+'''
    void run(unsigned id,const std::string& pair,const std::string& kind,unsigned reverse,
             const std::vector<UINT>& selected) {
        unsigned source[2]{unsigned(pair[0]=='s'),unsigned(pair[1]=='s')};
        std::vector<uint64_t> previous[2][2];''')
    cpp=once(cpp,'        const auto sourceZ=pull<float>', '''        require(incident && natural && !id && w==1821 && h==1821,"Require original Meadow 0 incident");
        const auto* const worldIdentity=scene.world.Get();
        const auto sourceZ=pull<float>''')
    cpp=once(cpp,'const unsigned arm=order^(step&1);','const unsigned arm=order^(step&1)^reverse;')
    cpp=once(cpp,'light.gatePoison=(sparse && arm)?.75f:.25f;', '''light.gatePoison=.25f;
                const unsigned program=source[arm];
                light.gateSet(programs[program][0].Get(),programs[program][1].Get());
                light.expectedProgram=programs[program][opaque].Get();''')
    cpp=once(cpp,'g.built==make && g.guided==guide',
             'g.built==make && g.bound==make && g.rest && g.guided==guide')
    cpp=once(cpp,'        candidate.gateSet(programs[0][0].Get(),programs[0][1].Get());\n'+
             '        general->gateSet(programs[1][0].Get(),programs[1][1].Get());','')
    cpp=once(cpp,'ctx->ClearState();measure(*general);','''ctx->ClearState();measure(*general);
            require(scene.world.Get()==worldIdentity,"Shared observer input changed");''')
    lit=once(lit,'first{},rest{};', 'first{},rest{},bound{};')
    lit=once(lit,'float gatePoison{};', 'float gatePoison{};\n    ID3D11PixelShader* expectedProgram{};')
    lit=once(lit,'gate.built=true;', '''gate.built=true;
                ComPtr<ID3D11PixelShader> selectedHalf;
                ctx->PSGetShader(&selectedHalf,nullptr,nullptr);
                gate.bound=expectedProgram && selectedHalf.Get()==expectedProgram;''')
    check(cpp.count('D3D11CreateDevice(')==1 and 'D3D11_QUERY_TIMESTAMP' not in cpp and
          'D3D11_QUERY_PIPELINE_STATISTICS' not in cpp and 'D3D_DRIVER_TYPE_WARP' not in cpp,
          'Unexpected device or timing query')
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
    for name,source in (('WarpGateLit.h',lit),('HalfGridDiff.cpp',cpp)):
        with (tmp/name).open('xb') as out:
            out.write(source.encode('utf8'))
    flags='/nologo /std:c++17 /EHsc /O2 /MT /utf-8 /permissive- /bigobj /DNDEBUG ' \
          '/DGW2VR_FIXED_SHADERS /DNOMINMAX /DUNICODE /D_UNICODE /DWIN32 /D_WINDOWS /DWIN32_LEAN_AND_MEAN'
    inc=(tmp/'tests',hdr.parent,tmp/'tools',tmp/'src',tmp/'third_party'/'good_render')
    libs='d3d11 dxgi d3dcompiler user32 gdi32 dwmapi dwrite d2d1 windowscodecs ole32 shell32 advapi32 bcrypt'
    cmd=[compiler,*flags.split(),*('/I'+str(p) for p in inc),'HalfGridDiff.cpp','/FeHalfGridDiff.exe',
         video,*(n+'.lib' for n in libs.split())]
    result=subprocess.run(cmd,cwd=tmp,env=env,timeout=300,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    if result.returncode:
        print(result.stdout.decode('utf8',errors='replace')[-2000:])
        raise ValueError('Compilation failed')
    check(inputs==dict(fixed=sha(hdr),video=sha(video),compiler=sha(compiler)),'Support changed')
    exe=plain(tmp/'HalfGridDiff.exe')
    return exe,dict(inputs,exe=sha(exe),header=sha(tmp/'WarpGateLit.h'),source=sha(tmp/'HalfGridDiff.cpp'))


def locate(lab,prefix,name):
    path=plain(lab.lab/(prefix+checked_id(name)+'.json'))
    return load_json(path),sha(path)


def inputs(lab,args):
    warp,proof=locate(lab,'warp-half-',args.warp_record)
    check(warp['model']=='warp-half-exact-1' and warp['status']=='equal on exercised WARP paths' and
          warp['suite']=='matrix' and warp['build']==w.fingerprint() and
          warp['control']==w.B and warp['candidate']==w.S and warp['receipt']==w.VIEWS,
          'Require successful current WARP matrix proof')
    for key,src in zip(('header','source'),w.harness()):
        check(hashlib.sha256(src.encode('utf8')).hexdigest()==warp['binaries'][key],'WARP source changed')
    (key,folder,kind,rows),=w.plan(lab,'smoke')
    ref,=rows
    recorded=next(x for x in warp['groups'] if x['key']==key)
    expected=recorded['observations'][:5]
    check(ref['pose']==0 and kind=='incident' and recorded['exit']==0 and
          recorded['inputs'][0]==ref['inputSha256'] and [(r['pose'],r['step']) for r in expected]==
          [(0,i) for i in range(5)],'Wrong retained Meadow proof')
    return dict(warp=proof,input=ref['inputSha256'],B=w.B,S=w.S),folder,expected,warp['binaries']


def launch(lab,exe,folder,proof,out,binding,reverse,kind='observe',sites=()):
    w.steady(lab)
    check(sha(exe)==out['binary']['exe'] and out['identity']==identity(),'Program changed')
    env={k:v for k,v in lab.env.items() if not k.upper().startswith('GW2VR_')}
    env.update(GW2VR_SHADER_CACHE=lab.env['GW2VR_SHADER_CACHE'],GW2VR_COST_INCIDENT='1')
    entry=dict(binding=binding,reverse=reverse,kind=kind,selected=list(sites))
    out['traces'].append(entry)
    command=[exe,'--hardware',str(out['index']),binding,str(reverse),kind,','.join(map(str,sites)) or '-']
    proc=subprocess.run(command,cwd=folder,env=env,timeout=180,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    entry['exit']=proc.returncode
    rows=[json.loads(x) for x in proc.stdout.decode('ascii').splitlines()]
    if rows and 'adapter' in rows[0]:
        adapter=rows.pop(0)['adapter']
        check(adapter[0]==out['index'] and out.setdefault('adapter',adapter)==adapter,'Adapter changed')
    else:
        raise ValueError('No device identity')
    entry['rows']=rows
    if proc.returncode:
        print(proc.stderr.decode('utf8',errors='replace')[-600:])
        raise ValueError('Hardware observation failed')
    check(len(rows)==10 and [r['step'] for r in rows]==list(range(10)),'Missing observation')
    for i,r in enumerate(rows):
        p=proof[0 if r['before'] else 4]
        if i<5:
            check(all(r[k]==proof[i][k] for k in ('side','before','built','guide','read')),'Wrong route')
        check(r['bound']==r['built'] and r['translator']==p['translator'],'Unverified binding')
        for arm,ch in zip(r['arms'],binding,strict=True):
            check(arm['program']==(p[ch.upper()] if r['built'] else '-'),'Wrong bound source')
    check(w.input_key(folder,'incident',0)==out['provenance']['input'],'Input changed')
    return rows


def comparable(out,other):
    keys=('model','identity','index','system','provenance')
    check(all(out[k]==other[k] for k in keys) and
          all(other['binary'][k]==v for k,v in out['binary'].items() if k!='exe'),'Incompatible prior probe')
    check(out.setdefault('adapter',other['adapter'])==other['adapter'],'Reference adapter mismatch')


def signature(rows,arm):
    return [(r['step'],r['side'],r['before'],r['flags'],r['built'],r['guide'],r['read'],r['arms'][arm])
            for r in rows]


def run(lab,args):
    w.steady(lab)
    target=lab.lab/('half-diff-'+checked_id(args.record)+'.json')
    check(not target.exists(),'Use a fresh receipt ID')
    lab.storage(256*MIB)
    out=dict(model=MODEL,identity=identity(),mode=args.mode,started=now(),index=args.adapter,
             status='incomplete',traces=[],promotion=False)
    try:
        out['phase']='validate current WARP and retained input'
        provenance,folder,proof,support=inputs(lab,args)
        out.update(system=host_info(),provenance=provenance)
        with tempfile.TemporaryDirectory(prefix='half-diff-',dir=lab.lab/'tmp') as tmp:
            out['phase']='build local diagnostic'
            exe,out['binary']=compile_gate(lab,directory(tmp),support)
            def observe(*params):
                out['phase']=f'observe {params[0]} order {params[1]} '+(params[2] if len(params)>2 else 'original')
                result=launch(lab,exe,folder,proof,out,*params)
                out['phase']='validate repeated bindings and signatures'
                return result
            if args.mode=='controls':
                for source in ('b','s'):
                    a=observe(source*2,0)
                    check(not any(any(r['diff']) for r in a) and signature(a,0)==signature(a,1),'Unequal same-source control')
                    b=observe(source*2,1)
                    check(a==b,'Unstable control on reversed submission')
                status='stable controls'
            else:
                out['phase']='validate prior controls'
                controls,controlHash=locate(lab,'half-diff-',args.controls)
                comparable(out,controls)
                out['controlReceipt']=controlHash
                check(controls['status']=='stable controls','Require passing B/B and S/S controls')
                baseline={t['binding'][0]:signature(t['rows'],0) for t in controls['traces']}
                if args.mode=='trace':
                    answers={}
                    for binding in ('bs','sb'):
                        a=observe(binding,0)
                        for slot,ch in enumerate(binding):
                            check(signature(a,slot)==baseline[ch],'An arm diverged from its identical-source control')
                        b=observe(binding,1)
                        check(a==b,'Cross-source traces depend on submission order')
                        answers[binding]=a
                    check([r['diff'] for r in answers['bs']]==[r['diff'] for r in answers['sb']],
                          'Inconsistent cross-source counts')
                    out['changedSteps']=[r['step'] for r in answers['bs'] if any(r['diff'])]
                    status='difference reproduced' if out['changedSteps'] else 'not reproduced'
                else:
                    out['phase']='validate prior trace'
                    trace,traceHash=locate(lab,'half-diff-',args.trace)
                    comparable(out,trace)
                    check(trace['status']=='difference reproduced' and trace['controlReceipt']==controlHash,
                          'Require an attributable trace')
                    out['traceReceipt']=traceHash
                    row=next(t for t in trace['traces'] if t['binding']=='bs')['rows'][4]
                    check(len(row['sites'])==row['union'] and 0<row['union']<=32,'Need 1-32 changed sites at step 4')
                    for index,ch in enumerate(('b','s')):
                        sites=[j for j,mask,_,_ in row['sites'] if mask&(1<<index)]
                        if not sites:
                            continue
                        for kind in ('drop','mark'):
                            a=observe(ch*2,0,kind,sites)
                            check(signature(a,0)==baseline[ch] and signature(a,1)[:5]==baseline[ch][:5],
                                  'Influence test differs from its control')
                            check(a[5]['union']==len(sites) and sorted(s[0] for s in a[5]['sites'])==sorted(sites),
                                  'Perturbation was missing or reached other sites')
                            check(a[5]['leftOnly']==(len(sites) if kind=='drop' else 0) and
                                  a[5]['bothValid']==(len(sites) if kind=='mark' else 0),'Wrong perturbation')
                            check(a==observe(ch*2,1,kind,sites),'Influence changed with order')
                    check(out['traces'],'No selected site was valid')
                    status='interventions recorded, equivalence blocked'
        out['phase']='revalidate environment, source and retained input'
        w.steady(lab)
        check(identity()==out['identity'] and out['system']==host_info() and
              inputs(lab,args)[0]==out['provenance'],'Conditions changed during the test')
        out['phase']='complete'
        out['status']=status
        for t in out['traces']:
            if not t['reverse']:
                print(t['binding'],t['kind'],[(x['step'],x['diff']) for x in t['rows'] if any(x['diff'])])
        print(status,'No timing or promotion')
        return 2 if args.mode=='trace' else 0
    except BaseException as e:
        out['failureType']=type(e).__name__
        out['status']='unstable or unequal controls' if args.mode=='controls' and out.get('phase','').startswith('validate repeated') else 'incomplete'
        if type(e) is ValueError and ':' not in str(e):
            out['reason']=str(e)[:180]
        raise
    finally:
        try:
            lab.storage(4*MIB,inspect=False)
            write_json(target,out)
        finally:
            lab.storage(0)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--lab',required=True,type=Path)
    p.add_argument('--adapter',required=True,type=int)
    p.add_argument('--warp-record',required=True)
    p.add_argument('--record',required=True)
    p.add_argument('--mode',required=True,choices=('controls','trace','influence'))
    p.add_argument('--controls')
    p.add_argument('--trace')
    args=p.parse_args()
    check(0<=args.adapter<=31,'Select an approved local adapter')
    check(args.mode=='controls' or args.controls,'Pass --controls')
    check(args.mode!='influence' or args.trace,'Pass --trace')
    lab=Lab(args.lab)
    lab.cache()
    with exclusive(lab.root):
        raise SystemExit(run(lab,args))
