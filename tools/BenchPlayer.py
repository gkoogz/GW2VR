"""Compare committed player paths with the same offline-only headset and clock.

Use an isolated source tree on the recording drive. No requirement to
revert the working tree or backport new renderer code to the old branch.
The comparison uses the guarded trial swap and restores the pinned player.
"""
from hashlib import sha256
import io
from pathlib import Path, PurePosixPath
import re
import subprocess
import zipfile

from BenchLab import SOURCE, Lab, call, directory, load_json, plain, sha, write_json
from BenchPlan import MIB

HEADSET = ("AuditName.h", "TimingScale.h", "TimingRig.h", "TimingMap.h", "MotionPose.h",
           "CameraMotionPose.h", "FrameLens.h", "BenchPlayer.h", "BenchLaunch.inl",
           "CaptureStorage.h", "AuditPresent.h", "AuditRun.h", "FakeXR.h", "FakeXR.cpp")
BASE = "8c3c501d8484a1847e4822f6ef6eea7095da3ace"
CMAKE = """
# Private copy only. Link the emulator instead of the OpenXR loader.
get_target_property(libs GW2VRCore LINK_LIBRARIES)
list(REMOVE_ITEM libs OpenXR::openxr_loader distribution)
set_property(TARGET GW2VRCore PROPERTY LINK_LIBRARIES "${libs}")
get_target_property(defs GW2VRCore COMPILE_DEFINITIONS)
list(REMOVE_ITEM defs GW2VR_DISTRIBUTION)
set_property(TARGET GW2VRCore PROPERTY COMPILE_DEFINITIONS "${defs}")
gw2vr_capture_storage(GW2VRCore frame-audit)
target_compile_definitions(GW2VRCore PRIVATE GW2VR_BENCH_PLAYER)
target_sources(GW2VRCore PRIVATE tests/FakeXR.cpp)
target_include_directories(GW2VRCore PRIVATE "${openxr_SOURCE_DIR}/include")
set_target_properties(GW2VRCore PROPERTIES OUTPUT_NAME GW2VRBenchPlayer)
"""

RECORD = """            audit::motion::record(submitted,work,projected,staged,geometrySelected,threaded,shownScene,
                reader.frame.info.sequence,displayed?uint64_t(r.pair->requestMs*1.e3):0,displayed?submitted-r.pair->started:0.,
                displayed?r.freshPair:projected,headState.warpMs,headState.ease,headState.failed,
                r.projected[0].width,r.projected[0].height,displayed?r.pair->leadMs:0.f,
                displayed?work.prediction-r.pair->requestMs:0.,ownLoad);
"""


def once(src, old, new):
    if src.count(old)!=1:
        raise ValueError(f"Unrecognized release comparison anchor {old!r}")
    return src.replace(old,new)


def addon(src):
    # Activate only launch, no-save, reset and storage guards. Do not define
    # the motion lab macro in any game, worker, shader or render translation unit.
    old = "GW2VR_MOTION_AUDIT"
    new = "GW2VR_BENCH_PLAYER"
    src = src.replace("defined(GW2VR_EYE_AUDIT) || defined("+old+")",
                      "defined(GW2VR_EYE_AUDIT) || defined("+new+")")
    src = once(src,"!defined(GW2VR_EYE_AUDIT) && !defined("+old+")",
                   "!defined(GW2VR_EYE_AUDIT) && !defined("+new+")")
    first = src.index('#ifdef '+old+'\n#include "FakeXR.h"')
    last = src.index('#endif',first)
    src = (src[:first]+'#ifdef '+new+'\n#include "FakeXR.h"\n#include "TimingScale.h"\n'
           '#include "TimingMap.h"\n'+src[last:])
    first = src.index('#ifdef '+old+'\n    unsigned samples{};')
    last = src.index('    void capture() {',first)
    src = src[:first]+'#include "BenchLaunch.inl"\n'+src[last:]
    for token in ("        motionTrial();","    a.settings.autoStart=a.settings.panes=a.visible=false;"):
        src = once(src,"#ifdef "+old+"\n"+token, "#ifdef "+new+"\n"+token)
    for token in ("audit::storage::begin(", "audit::storage::release();", "fake::reset(adapter);",
                  "saveAfter=0;", 'GW2VR_AUDIT_DIR "run.once"'):
        if token not in src:
            raise ValueError(f"Missing safety hook {token}")
    return src


def session(src):
    anchor = '#ifdef GW2VR_MOTION_AUDIT\n#include "../tests/MotionSight.h"'
    src=once(src,anchor,'#include "BenchPlayer.h"\n'+anchor)
    anchor="sameSeat?&displayedDesk:nullptr);"
    src=once(src,anchor,anchor+"\n        audit::motion::observe(*pair,placed);")
    anchor="            const bool report=stereoPacing.pair(window,submitted,"
    return once(src,anchor,RECORD+anchor)


def version_id(value):
    if not re.fullmatch(r"[0-9a-f]{7,40}",value):
        raise ValueError("Expected a committed local revision by hex ID")
    cmd=["git","-C",str(SOURCE)]
    commit=subprocess.check_output([*cmd,"rev-parse","--verify",value+"^{commit}"]).decode().strip()
    for a,b in ((BASE,commit),(commit,"HEAD")):
        subprocess.run([*cmd,"merge-base","--is-ancestor",a,b],check=True)
    return commit


def signature():
    h=sha256()
    for p in [Path(__file__),*(SOURCE/"tests"/x for x in HEADSET)]:
        h.update(p.name.encode()+b"\0"+sha(plain(p)).encode())
    return h.hexdigest()


def tree(commit):
    data = subprocess.check_output(["git","-C",str(SOURCE),"archive","--format=zip",commit])
    files={}
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        if sum(item.file_size for item in z.infolist())>64*MIB:
            raise ValueError("Use a small source-only archive")
        for item in z.infolist():
            p=PurePosixPath(item.filename)
            if p.is_absolute() or ".." in p.parts or "\\" in item.filename or ":" in item.filename:
                raise ValueError("Invalid source member")
            if not item.is_dir():
                files[str(p)]=z.read(item)
    for key in HEADSET:
        files["tests/"+key]=plain(SOURCE/"tests"/key).read_bytes()
    def patch(key, fn):
        files[key]=fn(files[key].decode("utf-8").replace("\r\n","\n")).encode()
    patch("src/Addon.cpp",addon)
    patch("src/Session.cpp",session)
    patch("tests/AuditRun.h",lambda s:s.replace("#ifdef GW2VR_MOTION_AUDIT",
          "#if defined(GW2VR_MOTION_AUDIT) || defined(GW2VR_BENCH_PLAYER)"))
    patch("tests/FakeXR.cpp",lambda s:"#define GW2VR_MOTION_AUDIT\n"+
          once(s,'#include "MotionAuditRun.h"','#include "BenchPlayer.h"'))
    patch("CMakeLists.txt",lambda s:s+"\n"+CMAKE)
    return files


class PlayerLab(Lab):
    def __init__(self, lab, value):
        super().__init__(lab.lab)
        self.commit=version_id(value)
        self.home=self.lab/("player-"+self.commit[:12])
        self.source=self.home/"src"
        self.binary=self.home/"bin"
        self.dll=self.binary/"standalone"/"GW2VRBenchPlayer.dll"
        self.receipt=self.home/"host.json"

    def identity(self):
        directory(self.home)
        directory(self.binary)
        directory(self.dll.parent)
        return dict(revision=self.commit, worktreeHash=signature(), simSha256=sha(plain(self.dll)),
                    buildConfigSha256=sha(plain(self.binary/"CMakeCache.txt")), playerProbe=1)

    def checked_host(self):
        host=self.identity()
        if load_json(plain(self.receipt))!=host:
            raise ValueError("Rebuild this player comparison host before arming it")
        return host

    def check(self, *, host=True, jobs=3):
        if not host or jobs not in range(1,17) or any(self.audit.iterdir()):
            raise ValueError("Finish previous trials first and use 1–16 jobs")
        self.storage(700*MIB)
        env=self.dev_env()
        config=self.cache()
        original=signature()
        files=tree(self.commit)
        for folder in (self.home,self.source,self.binary):
            folder.mkdir(exist_ok=True)
            directory(folder)
        for name,data in files.items():
            dst=self.source/name
            dst.parent.mkdir(exist_ok=True,parents=True)
            directory(dst.parent)
            if not dst.exists() or plain(dst).read_bytes()!=data:
                dst.write_bytes(data)
        if self.receipt.exists():
            plain(self.receipt).unlink()
        call([config["CMAKE_COMMAND"],"-S",self.source,"-B",self.binary,"-G","Ninja",
              "-DCMAKE_MAKE_PROGRAM="+config["CMAKE_MAKE_PROGRAM"],
              "-DFETCHCONTENT_SOURCE_DIR_OPENXR="+str(directory(Path(config["FETCHCONTENT_SOURCE_DIR_OPENXR"]).resolve())),
              "-DFETCHCONTENT_FULLY_DISCONNECTED=ON","-DCMAKE_BUILD_TYPE=Release",
              "-DBUILD_TESTING=ON","-DGW2VR_CAPTURE_ROOT:PATH="+self.root.as_posix()],
             env,self.home/"configure.log",cwd=self.home)
        call([config["CMAKE_COMMAND"],"--build",self.binary,"--target","GW2VRCore","-j",str(jobs)],
             env,self.home/"build.log",cwd=self.home)
        if signature()!=original:
            raise ValueError("Measurement sources changed while building")
        for name,data in files.items():
            if plain(self.source/name).read_bytes()!=data:
                raise ValueError(f"Changed player source {name}")
        self.storage(0)
        write_json(self.receipt,self.identity())
        print(f"Prepared {self.commit[:12]} with comparison probe {original[:12]}.",flush=True)
