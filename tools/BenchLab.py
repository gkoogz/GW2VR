"""Shared safeguards for a developer-owned Windows lab. No UI or launcher code."""
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import time

from BenchPlan import MIB

SOURCE = Path(__file__).resolve().parents[1]
MAX_DATA = 100_000_000_000
MIN_FREE = 100*(1 << 30)


def sha(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for buf in iter(lambda: f.read(1024*1024), b""):
            h.update(buf)
    return h.hexdigest()


@contextmanager
def staged(path):
    """An interrupted copy can never block recovery or supply bytes to a future swap."""
    with tempfile.NamedTemporaryFile(dir=path.parent, prefix=path.name+".bench-", suffix=".tmp",
                                     delete=False) as stream:
        tmp = Path(stream.name)
    try:
        yield tmp
    finally:
        # No wildcard cleanup. Only remove the file this call just created.
        if tmp.exists():
            plain(tmp).unlink()


def write_json(path, value):
    with staged(path) as tmp:
        with plain(tmp).open("w", encoding="utf-8") as stream:
            json.dump(value, stream, indent=2, allow_nan=False)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(tmp, path)


@contextmanager
def exclusive(root):
    """One writer per lab drive. The OS drops the lock even after an abrupt exit."""
    lock = root/"bench.lock"
    if lock.exists():
        plain(lock)
    with lock.open("a+b") as stream:
        plain(lock)
        stream.seek(0)
        try:
            if os.name == "nt":
                import msvcrt
                msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(stream, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise ValueError("Another build, replay or live session owns this lab") from error
        yield


def load_json(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def plain(path, *, folder=False):
    attr = path.lstat()
    if (attr.st_mode and (stat.S_ISDIR if folder else stat.S_ISREG)(attr.st_mode)
            and not getattr(attr,"st_file_attributes",0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
            and (folder or attr.st_nlink == 1)):
        return path
    raise ValueError(f"Expected a plain {'directory' if folder else 'file'} at {path}")


def directory(path):
    path = Path(path).absolute()
    if path.resolve(strict=True) != path:
        raise ValueError(f"Refusing a redirected directory {path}")
    return plain(path, folder=True)


def fingerprint():
    def git(*args):
        return subprocess.check_output(["git", "-C", str(SOURCE), *args])
    revision = git("rev-parse","HEAD").decode("ascii").strip()
    # A timing host often includes an uncommitted experimental header.
    # Hash content as well as the Git identity. The local receipt contains
    # no diff text, absolute source paths, machine identifiers or user names.
    h = hashlib.sha256()
    h.update(git("diff","--no-ext-diff","--no-textconv","--binary","HEAD","--",
                 "CMakeLists.txt","src","tests","tools","third_party"))
    for name in sorted(git("ls-files","--others","--exclude-standard","-z","--",
                           "src","tests","tools","third_party").split(b"\0")):
        if name:
            h.update(name+b"\0")
            h.update(sha(SOURCE/name.decode("utf-8")).encode())
    return dict(revision=revision, worktreeHash=h.hexdigest())


def inventory(root):
    total = count = 0
    stack = [root]
    while stack:
        with os.scandir(stack.pop()) as items:
            for f in items:
                st = f.stat(follow_symlinks=False)
                if (getattr(st, "st_file_attributes",0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
                        or stat.S_ISLNK(st.st_mode)):
                    raise ValueError("Cannot count redirected recording storage")
                if stat.S_ISDIR(st.st_mode):
                    stack.append(f.path)
                elif stat.S_ISREG(st.st_mode):
                    total += st.st_size
                    count += f.name.endswith(".claimed")
    return total, count


def capacity(total, free, demand):
    if (demand < 0 or total + demand >= MAX_DATA or free-demand < MIN_FREE):
        raise ValueError("Recording would exceed the shared data or free-space limit")


def call(args, env, log, *, cwd=SOURCE):
    start = time.monotonic()
    with log.open("wb") as stream:
        proc = subprocess.run(args, cwd=cwd, env=env, stdout=stream, stderr=subprocess.STDOUT)
    elapsed = time.monotonic()-start
    if proc.returncode:
        lines = log.read_text(encoding="utf-8",errors="replace").splitlines()
        errors = [x for x in lines if "error " in x.lower() or "FAILED" in x]
        print("\n".join(errors[:5]+lines[-10:]), file=sys.stderr)
        raise ValueError(f"Failed in {elapsed:.1f} s, see {log}")
    print(f"{log.stem} passed in {elapsed:.1f} s", flush=True)


class Lab:
    """One shared storage root and a Ninja Release tree directly below one lab."""
    def __init__(self, path):
        if os.name != "nt":
            raise ValueError("Only inspection and scoring are portable")
        self.lab = directory(path)
        self.root = directory(self.lab.parent)
        if self.root.name.lower() != "gw2vr" or self.root.parent != Path(self.root.anchor):
            raise ValueError("Use a lab directly below the shared GW2VR data root")
        if self.root.drive.upper() == os.environ["SystemDrive"].upper():
            raise ValueError("Use a data drive separate from Windows")
        self.audit = self.root/"frame-audit"
        if self.lab == self.audit:
            raise ValueError("The lab cannot be the recording directory")
        for p in (self.lab/"tmp", self.lab/"shader-cache", self.audit):
            p.mkdir(exist_ok=True)
            directory(p)
        self.build = self.lab/"build"
        self.dll = self.build/"GW2VRMotionHost.dll"
        self.env = dict(os.environ, TMP=str(self.lab/"tmp"), TEMP=str(self.lab/"tmp"),
                        TMPDIR=str(self.lab/"tmp"), PYTHONDONTWRITEBYTECODE="1",
                        GW2VR_SHADER_CACHE=str(self.lab/"shader-cache"))
        tempfile.tempdir = self.env["TEMP"]

    def storage(self, demand, *, inspect=True):
        free = {letter: shutil.disk_usage(letter+"\\").free
                for letter in sorted({os.environ["SystemDrive"].upper(), self.root.drive.upper(), "F:"})}
        total, count = inventory(self.root)
        print(f"Shared {total:,} bytes, {count} receipts, planned maximum {demand:,} bytes. "
              f"Free GiB " + " ".join(f"{k}{v/2**30:.2f}" for k,v in free.items()), flush=True)
        capacity(total, free[self.root.drive.upper()], demand)
        if inspect:
            exe = plain(self.build/"CaptureStorageTests.exe")
            subprocess.run([exe,"--inspect",self.root,self.audit], env=self.env, check=True)
        return dict(bytes=total,retained=count,free=free,reserve=demand)

    def cache(self):
        directory(self.build)
        values = {}
        for line in plain(self.build/"CMakeCache.txt").read_text(encoding="utf-8").splitlines():
            m = re.fullmatch(r"(\w+):\w+=(.*)",line)
            if m:
                values[m[1]]=m[2]
        if (values["CMAKE_GENERATOR"] != "Ninja" or values["CMAKE_BUILD_TYPE"] != "Release"
                or values["BUILD_TESTING"] != "ON"
                or Path(values["GW2VR_CAPTURE_ROOT"]) != self.root
                or Path(values["CMAKE_HOME_DIRECTORY"]) != SOURCE
                or Path(values["GW2VR_BINARY_DIR"]) != self.build):
            raise ValueError("Require a Ninja Release test tree for this source and recording root")
        return values

    def dev_env(self):
        compiler = Path(self.cache()["CMAKE_CXX_COMPILER"])
        vcvars = next((p/"Auxiliary"/"Build"/"vcvars64.bat" for p in compiler.parents
                       if p.name.lower()=="vc"), None)
        if not vcvars or not vcvars.is_file():
            raise ValueError("Expected an MSVC x64 build tree")
        # Only import MSVC's environment. All paths, targets and test
        # expressions are passed directly as arguments to their programs.
        result = subprocess.run([os.environ["ComSpec"],"/d","/u","/c","call vcvars64.bat >nul && set"],
                                cwd=vcvars.parent, env=self.env, stdout=subprocess.PIPE, check=True)
        env = {k.upper():v for k,_,v in (line.partition("=") for line in
               result.stdout.decode("utf-16-le").splitlines()) if k}
        for k in ("TEMP","TMP","TMPDIR","GW2VR_SHADER_CACHE"):
            env[k] = self.env[k]
        return env

    def identity(self):
        return dict(**fingerprint(), simSha256=sha(plain(self.dll)),
                    buildConfigSha256=sha(plain(self.build/"CMakeCache.txt")))

    def check(self, *, host=False, jobs=3):
        if jobs not in range(1,17):
            raise ValueError("Use 1 to 16 compilation jobs")
        if any(self.audit.iterdir()):
            raise ValueError("Finish the current measurement before rebuilding")
        self.storage(512*MIB, inspect=False)
        cfg, env = self.cache(), self.dev_env()
        tests = ("AuditRun","CaptureStorage","Pacing","HeadPace","WorldSplit","PairLead")
        targets = [name+"Tests" for name in tests]
        if host:
            targets.append("GW2VRMotionHost")
        before = fingerprint()
        call([cfg["CMAKE_COMMAND"],"--build",self.build,"-j",str(jobs),"--target",*targets],
             env,self.lab/"bench-build.log")
        call([cfg["CMAKE_CTEST_COMMAND"],"--test-dir",self.build,"--no-tests=error","--output-on-failure",
              "--output-junit",self.lab/"bench-quick.xml","-R","^("+"|".join(tests)+")$"],
             env,self.lab/"bench-native.log")
        import xml.etree.ElementTree as ET
        cases = ET.parse(self.lab/"bench-quick.xml").findall(".//testcase")
        if ({t.get("name") for t in cases} != set(tests) or
                any(t.get("status") != "run" or list(t.iter("skipped")) for t in cases)):
            raise ValueError("Incomplete CTest lane")
        # Only timing and storage in this lane. The image-motion suite
        # additionally needs OpenCV and belongs with the offline GPU run.
        pytests = ["TestBench","TestBenchStages","TestStageObserver","TestBenchReplay","TestSessionEvidence","TestSceneHolds","TestSceneTiming",
                   "TestSceneDelivery","TestCopyTiming","TestQueueTiming","TestQueueBalance",
                   "TestSourceRateReplay","TestPlaytestTiming"]
        call([sys.executable,"-B","-m","unittest",*pytests],env,self.lab/"bench-python.log",
             cwd=SOURCE/"tools")
        if fingerprint() != before:
            raise ValueError("Source changed during build. Run the checks again")
        if host:
            write_json(self.lab/"bench-build.json", self.identity())

    def checked_host(self):
        identity = self.identity()
        if identity != load_json(self.lab/"bench-build.json"):
            raise ValueError("Source, build tree or host changed since the last check --host")
        return identity
