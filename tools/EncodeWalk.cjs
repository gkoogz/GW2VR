'use strict';
const path = require('node:path');
const fs = require('node:fs');
const { spawnSync } = require('node:child_process');
const { parseArgs } = require('node:util');
const { values } = parseArgs({options:{
    input:{ type:'string', default:path.join('run','eyes') },
    out:{ type:'string', default:'outputs' },
    tour:{ type:'boolean' }, extras:{ type:'boolean' }, raw:{ type:'boolean' },
    stationary:{type:'boolean'}
}});
const root = path.resolve(values.out);
const scratch = path.join(__dirname,'extras');
const font = path.join(process.env.WINDIR || 'C:/Windows','Fonts','segoeuib.ttf');
fs.accessSync(font,fs.constants.R_OK);
const face = font.replaceAll('\\','/').replace(':','\\:');
const W=784, H=700, gap=10, bar=76;
const ink='0x0B1723', white='0xEFF6FA', soft='0xB4C4D1', aqua='0x7BE3D1', gold='0xFFCD87';
const left=p=>[p,'L'], both=p=>[left(p),[p,'R']];
const comparison=(a,b)=>[left(a),left(b),[a,'R'],[b,'R']];
const degree=n=>String(n).padStart(3,'0')+'°';
const raw=fs.readFileSync(path.join(values.input,'..','walk.csv'),'utf8').trim().split(/\r?\n/);
const rows=Object.fromEntries(raw.slice(1).map(r=>{const a=r.split(',');return [a[0],{heading:Number(a[2]),travel:Number(a[8])}]}));
if(values.stationary) {
    const log=fs.readFileSync(path.join(values.input,'..','trace.txt'),'utf8');
    const test=log.match(/Stationary turn \| Complete \| samples (\d+) \| head ([\d.]+) \| game ([\d.]+)/);
    if(!test || +test[1]<100 || +test[2]<710 || +test[3]<690 ||
        !Array.from({length:13},(_,i)=>rows[120+i]).every(r=>r && r.travel<.25))
        throw Error('No verified two-turn stationary trial');
}
const jobs=values.stationary?[
 {out:'Tyria-095-Rear-LR',split:true,eyes:comparison(28,126)},
 {out:'Tyria-095-Turn-LR',label:'Turning in place',turn:true,eyes:Array.from({length:13},(_,i)=>both(120+i)).flat()}
]:[
 {out:'Lions-Arch-Walk-360-LR',label:'Walking',turn:true,eyes:Array.from({length:13},(_,i)=>both(100+i)).flat()},
 {out:'Lions-Arch-Walk-Rear-LR',label:'Rear while walking', eyes:both(106)},
 {out:'Lions-Arch-Walk-Gate-Compare',split:true,eyes:comparison(52,60)},
 {out:'Lions-Arch-Walk-Side-LR',label:'Side while walking',eyes:both(103)},
 {out:'Lions-Arch-Walk-Other-Side-LR',label:'Side while walking',eyes:both(109)},
 {out:'Lions-Arch-Walk-Front-LR',label:'End of turn',eyes:both(112)},
 {out:'Lions-Arch-Walk-Before-LR',label:'Before walking',eyes:both(28)},
 {out:'Lions-Arch-Walk-After-LR',label:'After walking',eyes:both(126)}
];
// Preserve every pixel in the source field of view. Reject a missing,
// truncated or wrong-size eye before producing any new deliverables.
const frames = new Map();
const frameKey=([pose,eye])=>'pose'+pose+'-'+eye+'.ppm';
for(const job of jobs) for(const pair of job.eyes) {
    const file=frameKey(pair);
    if(frames.has(file)) continue;
    const bytes=fs.readFileSync(path.join(values.input,file));
    const header=bytes.subarray(0,64).toString('latin1').match(/^P6\s+1120\s+1000\s+255(?:\r\n|\n)/);
    if(!header || bytes.length!==header[0].length+1120*1000*3) throw Error('Invalid or incomplete PPM '+file);
    frames.set(file,bytes);
}
function run(exe,args,input) {
    const result=spawnSync(exe,args,{input,windowsHide:true,maxBuffer:4*1024*1024});
    if(result.error) throw result.error;
    if(result.status!==0) throw Error(exe+' failed\n'+result.stderr.toString());
    return result.stdout.toString();
}
function text(str,x,y,size,color,frame=-1) {
    return 'drawtext=fontfile=\''+face+'\':text=\''+str+'\':expansion=none:fontsize='+size+
        ':fontcolor='+color+':x='+x+':y='+y+(frame<0?'':":enable='eq(n,"+frame+")'");
}
function box(x,y,w,h,color) {
    return 'drawbox=x='+x+':y='+y+':w='+w+':h='+h+':color='+color+':t=fill';
}
function graph(job) {
    const {split,turn}=job;
    const target=split ? 2*W+gap : W;
    const fields=['[0:v]format=rgb24,scale='+W+':'+H+':flags=lanczos,setsar=1'];
    if(split) fields.push('split[before][after];'+
        "[before]select='not(mod(n,2))',setpts=N,pad="+(W+gap)+':'+H+':0:0:color='+ink+'[a];'+
        "[after]select='mod(n,2)',setpts=N[b];[a][b]hstack=inputs=2");
    fields.push('settb=1/100','setpts=N*40','pad='+target+':'+(H+bar)+':0:'+bar+':color='+ink);
    for(let col=0;col<(split?2:1);++col) {
        const x=col*(W+gap), accent=split && !col?gold:aqua;
        const label=split?(values.stationary?(col?'Camera follows turn':'Camera held forward'):
            (col?'Shadow geometry enabled':'Primary view only')):job.label;
        const context=job.raw?'NATIVE GEOMETRY':'LION’S ARCH';
        fields.push(box(x+21,16,4,44,accent),text(context,x+40,16,15,accent),
            text(label,x+39,36,26,white),box(x+W-187,18,2,40,'0x345061'));
        for(let i=0;i<(turn?job.eyes.length:2);++i) {
            const row=rows[job.eyes[split?2*i+col:i][0]];
            if(!row || !Number.isFinite(row.heading) || !Number.isFinite(row.travel)) throw Error('Missing verified pose');
            const head=Math.round(row.heading);
            fields.push(text(degree(head),x+W-221+'-text_w',26,26,soft,i),
                text(i%2?'RIGHT EYE':'LEFT EYE',x+W-94+'-text_w/2',28,22,i%2?gold:aqua,i));
            if(!split) fields.push(text(row.travel.toFixed(1)+' m',x+W-354+'-text_w',28,21,soft,i));
        }
    }
    // One global palette for both eyes and both columns. Ordered dithering
    // prevents moving diffusion noise on unchanged areas during alternation.
    fields.push('split[c][d];[c]palettegen=max_colors=256:reserve_transparent=0:stats_mode=full[pal];'+
        '[d][pal]paletteuse=dither=bayer:bayer_scale=3:new=0[out]');
    return fields.join(',');
}
for(const job of jobs) {
    const folder=job.extra?scratch:root;
    fs.mkdirSync(folder,{recursive:true});
    const out=path.join(folder,job.out+'.gif');
    const temp=path.join(folder,'.'+job.out+'.'+process.pid+'.gif');
    const count=job.turn?job.eyes.length:2;
    const input=Buffer.concat(job.eyes.map(pair=>frames.get(frameKey(pair))));
    try {
        run('ffmpeg.exe',['-hide_banner','-loglevel','error','-nostdin','-y','-f','image2pipe',
            '-framerate','5/2','-c:v','ppm','-i','pipe:0','-filter_complex',graph(job),'-map','[out]',
            '-an','-frames:v',String(count),'-enc_time_base','1/100','-fps_mode','passthrough',
            '-gifflags','-offsetting-transdiff','-loop','0','-final_delay','40',temp],input);
        const check=JSON.parse(run('ffprobe.exe',['-v','error','-select_streams','v:0',
            '-show_entries','frame=pts_time,duration_time,width,height','-of','json',temp])).frames;
        const width=job.split?2*W+gap:W;
        if(check.length!==count || check.some((f,i)=>f.width!==width || f.height!==H+bar ||
            Math.abs(Number(f.pts_time)-i*.4)>.001 || Number(f.duration_time)!==.4))
            throw Error('Frame validation failed for '+out+' '+JSON.stringify(check));
        fs.renameSync(temp,out);
        console.log(path.relative(process.cwd(),out)+'   '+count+' frames, 400 ms each, '+
            width+' × '+(H+bar)+'   '+(fs.statSync(out).size/1048576).toFixed(2)+' MiB');
    } finally {
        if(fs.existsSync(temp)) fs.unlinkSync(temp);
    }
}


