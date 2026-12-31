"""Pipe small adversarial records through the compiled, CPU-only study reader."""
from pathlib import Path
import subprocess
import sys

from BenchWindows import summarize


def draw(*, stride=56, scissor=0, target=1, size=2560, cb=208, ink=512, t=(0, 0, 2560, 1440), box=None, turned=False):
    vs = [0]*30
    vs[0],vs[5],vs[15],vs[16],vs[21] = 1/1280,1/720,1,20,20
    if box is not None:
        l,top,r,b = box
        vs[3],vs[7],vs[16],vs[21] = l/1280-1, 1-b/720, r-l, b-top
    if turned:
        vs[17],vs[20],vs[16],vs[21]=vs[16],vs[21],0,0
    wi,hi = ink if isinstance(ink,tuple) else (ink,ink)
    vals = (3,6,stride,5,cb,64,4,wi,hi,77,6,target,size,1440,scissor,0,
            0,0,2560,1440,*vs,*t,0,0)
    return b"D "+b" ".join(str(v).encode() for v in vals)+b"\n"


def edges(l,t,r,b):
    return [draw(ink=(512,16),box=a,turned=i>=2) for i,a in enumerate((
        (l,t-8,r,t+8),(l,b-8,r,b+8),(l-8,t,l+8,b),(r-8,t,r+8,b)))]


def confirmation():
    x,y=(970,978,1582,1590),(628,636,804,812)
    return [draw(stride=32,ink=4),draw(stride=80,ink=1024,box=(942,599,1651,872)),
            *(draw(box=(x[i],y[j],x[i+1],y[j+1])) for j in range(3) for i in range(3)),
            draw(stride=80,ink=(512,256),box=(1221,768,1469,788)),*edges(1221,768,1339,788)]


def sample(seq, tick, rows, *, end=1, lost=0, closed=1):
    fields=(seq,tick,len(rows),lost,closed,end)
    return (b"F %d %d %d %d %d\nM 1 2560 1440 87 %d 2560 1440 87\n"%fields)+b"".join(rows)


def stream(*samples, version=3, pending=0):
    return (b"window-shapes-v%d\n"%version)+b"".join(samples)+(b"end %d %d\n"%(len(samples)+pending,pending))


def check(exe):
    exe = Path(exe).resolve(strict=True)
    if exe.name.lower() != "hudwindowtests.exe":
        raise ValueError("Supply the compiled HudWindowTests.exe")
    count = 0
    def run(data, *expect):
        nonlocal count
        proc = subprocess.run([str(exe),"--shapes"],input=data,capture_output=True,timeout=10)
        if expect:
            if proc.returncode:
                raise AssertionError(proc.stderr.decode("ascii","replace"))
            verdict = summarize(proc.stdout.decode("ascii"),details=True)
            for mark in expect:
                if mark not in verdict:
                    raise AssertionError(f"Missing {mark} in {verdict}")
        elif proc.returncode != 1 or proc.stdout or b"Window check failed" not in proc.stderr:
            raise AssertionError("Corrupt input printed a result or failed unexpectedly")
        count += 1

    one = sample(1,100,[draw()])
    good = stream(one)
    run(good,"1 100 ok 1 1 0 1 0","ok=1")
    run(stream(one,version=2,pending=1).replace(b"\n",b"\r\n"),"pending=1 version=2 ok=1")
    for row,state in [([], "empty"), ([draw(size=100)],"empty"), ([draw(scissor=2)],"empty"),
                      ([draw(t=(0,0,0,0))],"empty"), ([draw(target=2)],"refused"),
                      ([draw(target=2049)],"invalid"), ([draw()]*128,"ok"),
                      ([draw()]*129,"limit"), ([draw()]*128+[draw(cb=0)],"limit")]:
        run(stream(sample(1,100,row)), "1 100 "+state+" ")
    run(stream(sample(1,100,[draw(ink=4,stride=32)])),"1 100 unresolved 1 0 0 1 1")
    run(stream(sample(1,100,[draw(target=2)],end=2)),"1 100 ok 1 1 0 1 0")
    tip=[draw(stride=80,ink=1024,box=(370,265,725,478)),*edges(400,288,660,414),draw(stride=32)]
    run(stream(sample(1,100,tip)), "T400,288,660,414")
    menu=[draw(ink=4,box=(420,737,564,788)),*edges(420,737,564,788),
          draw(stride=80,ink=(256,32),box=(420,737,564,760)),draw(stride=32)]
    run(stream(sample(1,100,menu)), "R420,737,564,788")
    run(stream(sample(1,100,[draw(ink=16,box=(420,737,564,788)),*menu[1:5],
                             draw(stride=32,t=(420,737,144,51))])), "L420,737,564,788")
    panel=confirmation()
    run(stream(sample(1,100,tip+panel)), "D946,604,1614,836")
    run(stream(sample(1,100,panel[1:])), "D?946,604,1614,836")
    panel[6]=draw(ink=256,box=(978,636,1582,804))
    run(stream(sample(1,100,panel)), "unresolved=1")
    run(stream(sample(1,100,tip+panel)), "unresolved=1")
    run(stream(sample(1,100,[draw(size=1080),draw(t=(1,0,2559,1440))])),"other-target-draws=1","1 100 ok 1 0 1 2")
    run(stream(sample(1,100,[draw()]*768,lost=1)), "invalid=1")
    run(stream(sample(1,100,[draw()],closed=0)),"invalid=1")
    run(stream(sample(1,100,[draw()],end=2)), "refused=1")
    run(stream(sample(1,2**32-100,[draw()]),sample(2,160,[draw()])),"max-step-ms=260")
    run(stream(one,sample(2,3137,[draw()])), "1..2 (2)", "max-step-ms=3037")
    for tick in (99,100,359):
        run(stream(one,sample(2,tick,[draw()])))
    for data in (b"",good[:-1],good[:-8],good+b"\x1aextra",good+b"\x00",
                 good.replace(b"v3",b"v3\x00extra"),good.replace(b"F 1",b"F 2"),
                 good.replace(b" 1440 0 0\n",b" 1440 0 0\x00\n"),
                 good.replace(b"v3",b"v4"),good.replace(b"F ",b"F "+b"9"*1200),
                 good.replace(b" 2560 1440 0 0\n",b" nan 1440 0 0\n"),
                 stream(sample(1,100,[draw(scissor=2)]),version=2),
                 stream(sample(1,100,[draw(scissor=3)])),
                 stream(sample(1,100,[draw()]*769)),stream(one,pending=2)):
        run(data)
    print(f"{count} compiled window-reader checks passed. Binary input, limits, eligibility and timing.")


if __name__ == "__main__":
    check(sys.argv[1])
