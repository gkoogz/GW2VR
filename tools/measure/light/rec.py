# rec.py name pairs x y w h -- control lines...   waits until the files are there
import sys,time,os,re
from take import RIG, Take
a=sys.argv[1:7]; extra=sys.argv[7:]
if len(a)!=6 or not re.fullmatch('[a-zA-Z0-9_-]+',a[0]):
    sys.exit('rec.py name pairs x y width height [control lines...]')
a[0]=a[0].lower()
count,x,y,width,height=map(int,a[1:])
if (not 1<=count<=2400 or min(x,y)<0 or max(x,y)>=16384 or min(width,height)<16 or
    max(width,height)>16384 or count*width*height*8>12_000_000_000):
    sys.exit('Invalid crop or capture size')
status=RIG/'status.txt'
if not status.is_file() or time.time()-status.stat().st_mtime>10:
    sys.exit('No recent status from the simulator')
base=RIG/'takes'/a[0]
f=base.with_suffix('.txt')
if any(base.with_suffix(ext).exists() for ext in ('.txt','.part','.bin')):
    sys.exit('Recording name already used. Choose a new name')
def send(commands):
    (RIG/'rec.tmp').write_text('\n'.join(commands)+f'\n# {time.time()}\n',encoding='ascii')
    os.replace(RIG/'rec.tmp',RIG/'control.txt')
home=['center']+([f"head yaw {os.environ['BASE']} x 0"] if 'BASE' in os.environ else [])
lines=home+extra+['record '+' '.join(a)]
send(home); time.sleep(1.5)
d=float(os.environ.get('DELAY','0'))
if d:
    send(lines[:-1]); time.sleep(d); lines=lines[-1:]
send(lines)
for _ in range(110):
    time.sleep(.5)
    if f.exists():
        saved=Take(a[0],base.parent).n
        if saved!=count:
            sys.exit(f'{a[0]} stopped early. Saved {saved} of {count} pairs')
        print(a[0],'done',saved,'pairs')
        break
else:
    print([l for l in status.read_text(errors='ignore').splitlines() if 'control' in l or 'saved' in l])
    sys.exit('No complete take appeared before the deadline')
