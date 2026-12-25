# check-shaders.py: is every baked program in each tree exactly as long as its own header says?
import re,struct,glob,os
for f in sorted(glob.glob('D:/GW2VR/Claude/swarm/out/*/fixed/Release/FixedStereoShaders.h')):
    s=open(f,encoding='latin-1').read(); n=bad=0
    for m in re.finditer(r'bytes\[\]=\{\n(.*?)\};',s,re.S):
        b=bytes(int(x) for x in m.group(1).replace('\n','').split(',') if x); n+=1; bad+= b[:4]!=b'DXBC' or struct.unpack('<I',b[24:28])[0]!=len(b)
    print(f'{f.replace(chr(92),"/").split("/")[5]:10s} {n} programs, {bad} damaged, baked', __import__("time").strftime('%d %H:%M',__import__("time").localtime(os.path.getmtime(f))))
