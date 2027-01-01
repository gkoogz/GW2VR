"""PW-01. Interactive, local-only video check. Run explicitly on a free desktop."""
import argparse
from datetime import datetime, timezone
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

from BenchLab import Lab, MIB, call, exclusive, plain, sha

PAGE = """<!doctype html><meta charset="utf-8"><title>GW2VR local video test</title>
<style>html,body,video{width:100%;height:100%;margin:0;display:block;background:#242424;object-fit:cover}</style>
<video muted playsinline autoplay loop src="silent.webm"></video>
<script>document.onvisibilitychange=()=>document.title="fixture-"+document.visibilityState;document.onvisibilitychange()</script>"""
# Smooth colour changes throughout the viewport, including the center.
FILTER = ("geq=lum='100+62*sin(PI*T+X/W*5+Y/H*3)':cb='128+42*sin(PI*T+X/W*3)':"
          "cr='128+25*cos(PI*T+Y/H*3)'")

def idle(env):
    tasks = subprocess.check_output(["tasklist","/FI","IMAGENAME eq Gw2-64.exe","/NH"],env=env)
    if b"gw2-64.exe" in tasks.lower():
        raise ValueError("Close GW2 before the video check")


def check(lab, browser):
    if any(lab.audit.iterdir()) or (lab.lab/"bench-active.json").exists():
        raise ValueError("Close out any game measurement first")
    encoder = shutil.which("ffmpeg")
    if not encoder:
        raise ValueError("A local ffmpeg with libvpx-vp9 is required")
    cfg, env = lab.cache(), lab.dev_env()
    idle(env)
    env["GW2VR_TEST_CHROMIUM"] = str(plain(browser.absolute()))
    run = "video-" + datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S")
    result = lab.lab / run
    result.mkdir()
    call([cfg["CMAKE_COMMAND"],"--build",lab.build,"--target","PaneCaptureTests","--parallel","2"],
         env,result/"build.txt")
    test = plain(lab.build/"PaneCaptureTests.exe")
    with tempfile.TemporaryDirectory(dir=result) as folder:
        here=Path(folder).resolve()
        if here.parent != result.resolve():
            raise ValueError("Video scratch outside the test directory")
        env["TEMP"]=env["TMP"]=str(here)
        (here/"screen.html").write_text(PAGE,encoding="utf-8")
        call([encoder,"-nostdin","-loglevel","error","-f","lavfi","-i","nullsrc=s=384x240:r=30:d=6",
              "-vf",FILTER,"-threads","2","-an","-c:v","libvpx-vp9","-deadline","realtime",
              "-cpu-used","8","-pix_fmt","yuv420p","silent.webm"],env,result/"clip.txt",cwd=here)
        idle(env)
        print("Manual check. A test browser and grey cover will take focus for about 40 seconds.")
        print("Test executable",sha(test),"   Clip",sha(here/"silent.webm"),flush=True)
        log = result/"playback.txt"
        try:
            call([test,"--video"],env,log,cwd=here)
        finally:
            if log.exists():
                print(log.read_text(encoding="utf-8",errors="replace"))
            time.sleep(.75)  # Let the browser job release its disposable profile.


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lab",type=Path,required=True)
    parser.add_argument("--browser",type=Path,required=True,help="Local Chromium executable")
    parser.add_argument("--interactive",required=True,action="store_true",help="Allow the test pair to take focus")
    args=parser.parse_args()
    lab=Lab(args.lab)
    with exclusive(lab.lab):
        lab.storage(512*MIB)
        try:
            check(lab,args.browser)
        finally:
            lab.storage(0)
