// Render the measured reversed-Z arrays as a diagnostic plot. Requires Node 20+, FFmpeg with drawtext, ffprobe, Segoe UI.
'use strict';
const fs=require('node:fs'), path=require('node:path'), {spawnSync}=require('node:child_process');
const [src,dest]=process.argv.slice(2);
if(!dest) throw Error('Usage: node PlotRearDepth.cjs RUN_DIRECTORY OUTPUT_DIRECTORY');
const rows=Object.fromEntries(fs.readFileSync(path.join(src,'walk.csv'),'utf8').trim().split(/\r?\n/).slice(1).map(r=>[r.split(',')[0],r.split(',')]));
const w=1120,h=1000,n=w*h, panels=[];
const plot=(z,before)=>{
 const rgb=Buffer.alloc(n*3);
 let gained=0,have=0;
 for(let i=0;i<n;i++){
   if(!Number.isFinite(z[i]) || z[i]<0 || z[i]>1 || (before && before[i]>z[i]))throw Error('Invalid depth');
   const o=i*3;
   if(!z[i]){rgb[o]=10;rgb[o+1]=19;rgb[o+2]=31;continue;}
   have++;
   const extra=before && !before[i];
   if(extra)gained++;
   // A logarithmic ramp gives nearby ground and distant surfaces distinct tones.
   const v=Math.max(0,Math.min(1,Math.log2(.24/z[i])/6.3));
   const outline=(i%w && Math.abs(z[i-1]-z[i])>z[i]*.04) || (i>=w && Math.abs(z[i-w]-z[i])>z[i]*.04);
   const a=outline ? .45 : 1;
   const colors=extra?[57-32*v,244-55*v,211-37*v]:[226-146*v,235-138*v,240-122*v];
   for(let d=0;d<3;d++) rgb[o+d]=Math.round(a*colors[d]);
 }
 return {rgb,gained,have};
};
const font=(process.env.WINDIR||'C:/Windows').replaceAll('\\','/').replace(':','\\:')+'/Fonts/segoeuib.ttf';
const ops=['[0:v]format=rgb24,scale=784:700:flags=lanczos,setsar=1,split[a][b];'+
 "[a]select='not(mod(n,2))',setpts=N,pad=794:700:0:0:color=0x0B1723[l];[b]select='mod(n,2)',setpts=N[r];[l][r]hstack=inputs=2,settb=1/100,setpts=N*60,pad=1578:790:0:90:color=0x0B1723"];
function label(str,x,y,size,color,at){
 ops.push("drawtext=fontfile='"+font+"':text='"+str+"':fontsize="+size+":x="+x+":y="+y+":expansion=none:fontcolor="+color+(at==null?'':":enable='eq(n,"+at+")'"));
}
const light='0xF1F6F7',grey='0xB7CDDB',green='0x4DE7CD';
label('LION’S ARCH    /    REAR VIEW',24,16,17,grey);
label('Main pass depth',24,43,28,light);
label('TEAL    /    PREVIOUSLY EMPTY PIXELS',818,16,17,green);
label('With shadow geometry',818,43,28,light);
let t=0;
for(const [key,name] of [[28,'Start'],[106,'Moving'],[126,'Stopped']]){
 let total=0;
 const row=rows[key];
 if(Math.abs(Number(row[2])-180)>1) throw Error('Wrong yaw');
 for(const eye of ['L','R']){
   const file=fs.readFileSync(path.join(src,'eyes','depth'+key+'-'+eye+'.bin'));
   if(file.length!==8*n)throw Error('Bad depth length');
   const srcZ=new Float32Array(file.buffer,file.byteOffset,n);
   const dstZ=new Float32Array(file.buffer,file.byteOffset+n*4,n);
   const orig=plot(srcZ), aided=plot(dstZ,srcZ);
   total+=aided.gained;
   panels.push(orig.rgb,aided.rgb);
   for(const [offset,panel] of [[0,orig],[794,aided]]){
     label(name+'    /    '+Number(row[8]).toFixed(1)+' m    /    '+(eye==='L'?'Left':'Right')+' eye',offset+751+'-text_w',14,19,grey,t);
     label((100*panel.have/n).toFixed(1)+'% with depth',offset+751+'-text_w',43,26,offset?green:light,t);
   }
   ++t;
 }
 if(total!==Number(row[17]))throw Error('Depth count differs from CSV');
 console.log(key,total);
}
ops.push('split[c][d];[c]palettegen=reserve_transparent=0[pal];[d][pal]paletteuse=dither=bayer:bayer_scale=3[out]');
const out=path.join(dest,'Lions-Arch-Walk-Depth-LR.gif');
const result=spawnSync('ffmpeg.exe',['-loglevel','error','-y','-f','rawvideo','-pixel_format','rgb24','-video_size','1120x1000','-framerate','5/3','-i','pipe:0','-filter_complex',ops.join(','),'-map','[out]','-an','-frames:v','6','-enc_time_base','1/100','-fps_mode','passthrough','-gifflags','-offsetting-transdiff','-loop','0','-final_delay','60',out],{input:Buffer.concat(panels),windowsHide:true});
if(result.status!==0)throw Error(String(result.stderr));
const check=spawnSync('ffprobe.exe',['-v','error','-select_streams','v:0','-show_entries','frame=pts_time,duration_time,width,height','-of','json',out],{windowsHide:true});
const frames=JSON.parse(check.stdout).frames;
if(frames.length!==6 || frames.some((f,i)=>f.width!==1578 || f.height!==790 || Math.abs(+f.pts_time-i*.6)>.001 || +f.duration_time!==.6))throw Error('Invalid GIF');
console.log(out,frames.length);

