"""One isolated WARP equivalence check. No game, installer, hardware D3D device or media output."""
import argparse
import hashlib
import io
import re
import json
from pathlib import Path
import subprocess
import tempfile
import time

from BenchLab import Lab, SOURCE, directory, exclusive, load_json, plain, sha, write_json
from BenchPlan import MIB
from BenchReplay import fixtures, input_key
from BenchRun import ACTIVE, checked_id, now, require_closed

B = '1f54beb65b37309e134f6fb4b8daa6fb43e720fc'
S = 'd0679eaf203f108b16f39689d0ea3df2f5de569c'
OLD = '8ef5bae0513c0490379bec5dd5d118050036ff43'
NEW = 'ceeb9587c8ef7b1697efab9f717debd3d18631fc'
LOADER = 'ec2a536f8215b086354e7bc24dd11bcd79a192c4'
VIEWS = '93e8d4c067159f8f5c20bdf04a7e25dbba2833bcbc357d397bfcda001ca53be8'
FIXED = 'b4d3cf9ec32a4cf162c42533257b6688bdc6455e7462d5e45af247f31312eed7'
VIDEO = {'production':'563c231a1c45a5e0fa1cbeca57334fcb4daef86c2030e158f896f65d34738518',
         'build':'a27ecca4b84774cbb6b3c2647250d09eb97182aab2f02fed67d685acebf0a038'}
TIMES = {'smoke':600, 'matrix':900, 'endpoints8':1800, 'endpoints24':2700}
# B and the reviewed same-frame HUD proof planner. Neither plans a lighting
# run. Both supply the identical storage unit. Record the actual planner
# bytes in each receipt and never compare across different driver inputs.
PLANNERS = {
    'b049ca3858983bf04f42fa916a52204533faa0dc183a0ef8748dde3ff9d1790a',
    'b1c8313c0f5f739a84ead4a69d29ac0dec7ff178d7bfbbf93bc12bdb00fb45ec',
}


def check(condition, msg):
    if not condition:
        raise ValueError(msg)


def git(*args):
    return subprocess.check_output(['git', '-C', str(SOURCE), *args])


def pin(revision, path, want):
    key = revision+':'+path
    check(git('rev-parse', key).decode().strip()==want, 'Unexpected pinned blob')
    return git('show', key).decode('utf8')


def once(s, target, value):
    check(s.count(target)==1, 'Unrecognized private harness source anchor')
    return s.replace(target, value)


def harness():
    old = pin(B, 'tests/LitStereo.h', OLD)
    new = pin(S, 'tests/LitStereo.h', NEW)
    code = pin(B, 'tools/LightingCost.cpp', LOADER)
    def expression(body):
        start = body.index('static constexpr char code_[]=')
        start = body.index('\n#endif\n', start)+len('\n#endif\n')
        end = body.index('#undef GW2VR_LIGHT_SECTION', start)
        check(body[start:].startswith('R"hlsl(') and body[start:end].strip().endswith(';'),
              'Unexpected shader assembly')
        return body[:start], body[start:end], body[end:]
    a,b,c = expression(old)
    x,y,z = expression(new)
    check((a,c)==(x,z) and b!=y, 'Only the embedded source may differ')
    # Both sources expand against one checked set of ordinary includes.
    lit = a+b+'    static constexpr char warpS_[]=\n'+y+c
    lit = once(lit, '    } halves_;', r'''    } halves_;
public:
    struct Gate {
        UINT flags{};
        bool active{},before{},built{},guided{},read{},first{};
    } gate;
    ID3D11Texture2D* gateFirst{};
    float gatePoison{};
    static const char* gateSource(bool changed) {return changed?warpS_:ordinarySource();}
    void gateSet(ID3D11PixelShader* general,ID3D11PixelShader* opaque) {
        halves_.general=general;halves_.opaque=opaque;
    }
    ID3D11View* gateLight(UINT i) const {return halves_.side[i].light.Get();}
    ID3D11View* gateDepth(UINT i) const {return halves_.side[i].depth.Get();}
    ID3D11View* gateOwners() const {return candidateView_.Get();}
    ID3D11View* gateDone() const {return restDepth_.Get();}
private:''')
    def after(anchor, extra):
        nonlocal lit
        lit=once(lit, anchor, anchor+'\n'+extra)
    after('const bool halves=!memory && carryLight && planes && eyeIndex<2 && prepareHalves(w,h);',
          '        gate={data.flags,halves,before};')
    after('if(recall(f,old,halves_.across(),halves_.down(),kept)) {', '                        gate.guided=true;')
    after('if(recall(f,side,halves_.across(),halves_.down(),kept)) {', '                gate.read=true;')
    after('ctx->PSSetShader(before?halves_.opaque.Get():halves_.general.Get(),nullptr,0);', r'''                gate.built=true;
                const float sentinel[4]{gatePoison,0,0,0};
                ctx->ClearRenderTargetView(to[1],sentinel);''')
    anchor='ctx->OMSetDepthStencilState(restOnly_.Get(),0);'
    lit=once(lit,anchor,r'''if(gateFirst) {
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                ctx->CopyResource(gateFirst,targetResource.Get());
                ctx->OMSetRenderTargets(litCount,lit,rest);
                gate.first=true;
            }
            '''+anchor)
    lines=code.splitlines(keepends=True)
    def block(lo, hi):
        return ''.join(lines[lo-1:hi])
    # Reuse the exact metadata, texture, incident and reference loaders.
    # Exclude all motion/resampling, hardware CLI and disk-image output.
    top=block(1,225)
    top=once(top, 'explicit Cost(bool hardware) {', 'Cost() {\n        constexpr bool hardware=false;')
    top=once(top,'hardware?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP','D3D_DRIVER_TYPE_WARP')
    top=once(top,'std::chrono::seconds(20)','std::chrono::seconds(60)')
    top=once(top, '#include "LitStereo.h"', '#include "WarpGateLit.h"\n#include "ShaderCache.h"')
    loader=block(227,289)+block(348,352)+block(476,543)
    loader=once(loader,'general->useGeneralLighting=!skyCheck;', 'general->useGeneralLighting=false;')
    template=plain(SOURCE/'tools/WarpHalfCheck.inl').read_text('utf8')
    cpp=top+once(template,'        // PINNED_INPUTS',loader)
    check('D3D_DRIVER_TYPE_HARDWARE' not in cpp and cpp.count('D3D11CreateDevice(')==1, 'Device selection drift')
    return lit,cpp


def steady(lab):
    require_closed()
    check(not (lab.lab/ACTIVE).exists() and not any(lab.audit.iterdir()), 'Close and restore the prior run')
    check(not git('diff','--name-only', B, '--', 'tools/BenchLab.py',
                  'tools/BenchRun.py','tools/BenchReplay.py','tools/MotionTiming.py',
                  'tools/IntakeTiming.py','tools/SessionEvidence.py'), 'Use the B lab helpers')
    source = plain(SOURCE/'tools/BenchPlan.py').read_bytes().replace(b'\r\n',b'\n')
    check(MIB == 1 << 20 and hashlib.sha256(source).hexdigest() in PLANNERS,
          'Use the reviewed planning module')


def fingerprint():
    return {f:sha(plain(SOURCE/'tools'/f)) for f in ('WarpHalfCheck.py','WarpHalfCheck.inl',
            'BenchLab.py','BenchPlan.py','BenchRun.py','BenchReplay.py',
            'MotionTiming.py','IntakeTiming.py','SessionEvidence.py')}


def headers(tmp):
    # Extract only immutable B headers, irrespective of parallel worktree edits.
    listing=git('ls-tree','-r','-z',B,'--','src','tests','tools','third_party/good_render')
    selected=[]
    for item in listing.split(b'\0'):
        if not item:
            continue
        meta,name=item.split(b'\t',1)
        p=Path(name.decode('utf8'))
        if p.suffix.lower() not in ('.h','.hpp','.hlsli','.inl'):
            continue
        mode,kind,oid=meta.split()
        check(not p.anchor and '..' not in p.parts and ':' not in str(p) and
              mode==b'100644' and kind==b'blob','Unexpected include entry')
        selected.append((p,oid))
    check(len(selected)==513,'Unexpected B headers')
    raw=subprocess.check_output(['git','-C',str(SOURCE),'cat-file','--batch'],
                                input=b''.join(oid+b'\n' for _,oid in selected))
    check(len(raw)<8*MIB,'Header set too large')
    f=io.BytesIO(raw)
    for p,oid in selected:
        actual,kind,count=f.readline().split()
        content=f.read(int(count))
        check(actual==oid and kind==b'blob' and len(content)==int(count) and f.read(1)==b'\n','Bad header')
        target=tmp/p
        target.parent.mkdir(parents=True,exist_ok=True)
        with target.open('xb') as out:
            out.write(content)
    check(not f.read(1),'Unexpected git data')


def dependencies(lab):
    for name,expected in VIDEO.items():
        if not (lab.lab/name/'video.lib').is_file():
            continue
        base=directory(lab.lab/name)
        header=plain(directory(base/'fixed'/'Release')/'FixedStereoShaders.h')
        video=plain(base/'video.lib')
        if sha(header)==FIXED and sha(video)==expected:
            return header,video
    raise ValueError('No retained fixed table and video.lib match the expected identities')


def plan(lab,suite):
    path=plain(lab.lab/'eye-lit-old-a.json')
    check(sha(path)==VIEWS, 'Require the archived eight-sample input identity receipt')
    ref=load_json(path)['results']
    groups=['meadow'] if suite=='smoke' else ['gate'] if suite=='endpoints24' else ['meadow','gate']
    corpus=load_json(plain(lab.lab/'bench.local.json'))['corpus']
    cases=fixtures(lab.root,corpus,groups,None)
    check(len(cases)==len(groups), 'Incomplete retained corpus')
    prepared=[]
    for key,folder,kind,poses in cases:
        required=[r for r in ref if r['key']==key]
        check([r['pose'] for r in required]==poses and all(r['kind']==kind for r in required),
              'Recorded pose order changed')
        if suite=='smoke':
            required=required[:1]
        for r in required:
            check(input_key(folder,kind,r['pose'])==r['inputSha256'], 'Fixture or optional attachments changed')
        prepared.append((key,folder,kind,required))
    return prepared


def build(lab,tmp):
    cfg=lab.cache()
    env=lab.dev_env()
    for k in list(env):
        if k.upper().startswith('GW2VR_') or k.upper() in ('CL','_CL_','LINK','_LINK_'):
            del env[k]
    env['GW2VR_SHADER_CACHE']=lab.env['GW2VR_SHADER_CACHE']
    lab.storage(256*MIB)
    hdr,video=dependencies(lab)
    fixed=hdr.parent
    headers(tmp)
    lit,cpp=harness()
    for name,s in [('WarpGateLit.h',lit),('WarpGate.cpp',cpp)]:
        with (tmp/name).open('xb') as f:
            f.write(s.encode('utf8'))
    exe=tmp/'WarpGate.exe'
    flags=['/nologo','/std:c++17','/EHsc','/O2','/MT','/utf-8','/permissive-','/bigobj','/DNDEBUG',
           '/DGW2VR_FIXED_SHADERS','/DNOMINMAX','/DUNICODE','/D_UNICODE','/DWIN32','/D_WINDOWS',
           '/DWIN32_LEAN_AND_MEAN']
    inc=['/I'+str(p) for p in (tmp/'tests',fixed,tmp/'tools',tmp/'src',tmp/'third_party'/'good_render')]
    libs='d3d11 dxgi d3dcompiler user32 gdi32 dwmapi dwrite d2d1 windowscodecs ole32 shell32 advapi32 bcrypt'
    cmd=[cfg['CMAKE_CXX_COMPILER'],*flags,*inc,'WarpGate.cpp','/FeWarpGate.exe',str(video),
         *(x+'.lib' for x in libs.split())]
    proc=subprocess.run(cmd,cwd=tmp,env=env,timeout=300,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    if proc.returncode:
        print(proc.stdout.decode('utf8',errors='replace')[-3000:])
        raise ValueError('WARP probe compile failed')
    check(sha(hdr)==FIXED and sha(video)==VIDEO[video.parent.name], 'Build support changed')
    return plain(exe),dict(exe=sha(exe),video=sha(video),fixed=sha(hdr),header=sha(tmp/'WarpGateLit.h'),
                           source=sha(tmp/'WarpGate.cpp'),compiler=sha(Path(cfg['CMAKE_CXX_COMPILER'])))


def run(lab,args):
    steady(lab)
    out=lab.lab/('warp-half-'+checked_id(args.record)+'.json')
    check(not out.exists(),'Use a fresh receipt ID')
    start=time.monotonic()
    record=dict(model='warp-half-exact-1',observer='WARP only',suite=args.suite,started=now(),
                control=B,candidate=S,receipt=VIEWS,build=fingerprint(),groups=[],status='incomplete')
    lab.storage(256*MIB)
    try:
        groups=plan(lab,args.suite)
        with tempfile.TemporaryDirectory(prefix='warp-half-',dir=lab.lab/'tmp') as work:
            exe,meta=build(lab,directory(work))
            record.update(binaries=meta,buildSeconds=round(time.monotonic()-start,2))
            for key,folder,kind,refs in groups:
                steady(lab)
                check(record['build']==fingerprint() and sha(exe)==meta['exe'], 'Source or probe changed')
                env={k:v for k,v in lab.env.items() if not k.upper().startswith('GW2VR_')}
                env['GW2VR_SHADER_CACHE']=lab.env['GW2VR_SHADER_CACHE']
                if kind=='incident':
                    env['GW2VR_COST_INCIDENT']='1'
                group=dict(key=key,kind=kind,inputs=[r['inputSha256'] for r in refs])
                record['groups'].append(group)
                before=time.monotonic()
                proc=subprocess.run([exe,args.suite,*(str(r['pose']) for r in refs)],cwd=folder,env=env,
                                    timeout=TIMES[args.suite],stdout=subprocess.PIPE,stderr=subprocess.PIPE)
                group['seconds']=round(time.monotonic()-before,2)
                rows=[json.loads(line) for line in proc.stdout.decode('ascii').splitlines()]
                group['observations']=rows
                group['exit']=proc.returncode
                if proc.returncode:
                    err=proc.stderr.decode('utf8',errors='replace')
                    seen=re.findall(r'^pose (\d+) step (\d+) side (\d+)$',err.replace('\r',''),re.M)
                    if seen:
                        group['lastAttempt']=list(map(int,seen[-1]))
                    diff=re.search(r'^(half RGBA16F|valid half depth|D16|recovery owner|first RGBA|final RGBA|final D32)'
                                   r' changed (\d+) of (\d+) samples',err,re.M)
                    if diff:
                        group['mismatch']=dict(attachment=diff[1],different=int(diff[2]),count=int(diff[3]))
                    print(err[-600:])
                    raise ValueError('Probe failed. No equivalence established')
                expected=20 if args.suite=='endpoints8' else 52 if args.suite=='endpoints24' else 7
                check([(r['pose'],r['step']) for r in rows]==[(v['pose'],i) for v in refs for i in range(expected)],
                      'Missing comparison')
                for r in refs:
                    check(input_key(folder,kind,r['pose'])==r['inputSha256'],'Fixture changed during observation')
                    check(all(row['width']==r['size'][0] and row['height']==r['size'][1]
                              for row in rows if row['pose']==r['pose']), 'Native size changed')
                check(sha(exe)==meta['exe'] and record['build']==fingerprint(), 'Source or binary changed')
                print(key,len(rows),'comparisons,',group['seconds'],'wall seconds',flush=True)
            steady(lab)
            check(plan(lab,args.suite)==groups,'Corpus changed')
            if args.suite=='matrix':
                rows=[r for g in record['groups'] for r in g['observations'] if r['built'] and r['step']<4]
                check(sum(r['recovered'] for r in rows) and sum(r['clear'] for r in rows),
                      'Missing owner or clear-ray coverage in the matrix')
            if args.repeat_of:
                old=load_json(plain(lab.lab/('warp-half-'+checked_id(args.repeat_of)+'.json')))
                def trace(v):
                    return [(g['key'],g['kind'],g['inputs'],g['observations']) for g in v['groups']]
                check(old.get('status')=='equal on exercised WARP paths' and
                      all(old[k]==record[k] for k in ('model','suite','control','candidate','receipt','build')) and
                      all(old['binaries'][k]==meta[k] for k in ('video','fixed','header','source','compiler')) and
                      trace(old)==trace(record), 'Repeat changed')
                record['repeatOf']=args.repeat_of
            record['status']='equal on exercised WARP paths'
    except BaseException as e:
        record['failureType']=type(e).__name__
        raise
    finally:
        record['totalSeconds']=round(time.monotonic()-start,2)
        try:
            lab.storage(2*MIB,inspect=False)
            write_json(out,record)
        finally:
            lab.storage(0)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--lab',required=True,type=Path)
    p.add_argument('--record',required=True)
    p.add_argument('--repeat-of')
    p.add_argument('--suite',choices=TIMES,default='smoke')
    a=p.parse_args()
    lab=Lab(a.lab)
    lab.cache()  # Verifies the configured shared root, checkout and Release tree.
    with exclusive(lab.root):
        run(lab,a)
