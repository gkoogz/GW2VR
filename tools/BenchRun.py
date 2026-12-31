"""Transaction for one manually launched GW2 timing session. No game or desktop input."""
import csv
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time

from BenchLab import directory, load_json, plain, sha, staged, write_json
from BenchPlan import STAGE_TESTS, validate
from SessionEvidence import launch_log, starts

PLAYER = "GW2VR.dll"
KEEP = (PLAYER,"settings.ini","settings.ini.bak","settings.txt","windows.ini","observe-world.txt")
ACTIVE = "bench-active.json"
NOTICE = "GW2VR-TEST-IN-PROGRESS.txt"


def now():
    return datetime.now(timezone.utc).isoformat()


def stopped():
    # Never assume the absence of a locked DLL means the game has exited.
    text = subprocess.check_output(["tasklist.exe","/fi","imagename eq Gw2-64.exe","/fo","csv","/nh"])
    return not any(row and row[0].lower() == "gw2-64.exe"
                   for row in csv.reader(text.decode("mbcs",errors="replace").splitlines()))


def require_closed():
    if not stopped():
        raise ValueError("Exit Guild Wars 2 before switching the add-on")


def checked_id(name):
    if (not re.fullmatch(r"[a-z][a-z0-9-]{2,40}", name) or
            re.fullmatch(r"con|aux|nul|prn|com\d|lpt\d|frame-audit|build|tmp|shader-cache",name)):
        raise ValueError("Choose a new short lowercase run ID")
    return name


def install(source, target, current, desired):
    """Prepare beside the destination so interruption cannot leave a partial DLL."""
    def version():
        return sha(plain(target)) if target.exists() else None
    if sha(plain(source)) != desired or version() != current or target.is_symlink():
        raise ValueError("Refusing to overwrite an unrecognized file")
    if current == desired:
        return
    with staged(target) as tmp:
        with source.open("rb") as inp, plain(tmp).open("wb") as out:
            shutil.copyfileobj(inp,out)
            out.flush()
            os.fsync(out.fileno())
        require_closed()
        if sha(plain(tmp)) != desired or version() != current:
            raise ValueError("Unrecognized file during swap")
        if current is None:
            tmp.rename(target)
        else:
            os.replace(tmp, target)
    if sha(plain(target)) != desired:
        raise ValueError("Failed to verify add-on replacement")


def journal(raw, older, stamp):
    # A preexisting .1 file is irrelevant until the main prefix changes.
    try:
        return launch_log(raw,stamp), False
    except ValueError:
        if older is None:
            raise
        return launch_log(raw,stamp,older.read_bytes()), True


def request(folder):
    if any((folder/k).exists() for k in ("run.once","stop")):
        raise ValueError("Timing request pending or session stopped")
    stamp = int(time.time())
    if (folder/f"run-{stamp}.claimed").exists():
        raise ValueError("Duplicate timing request")
    stage = folder/"run.staging"
    with stage.open("x",encoding="ascii") as stream:
        stream.write(str(stamp))
    stage.rename(folder/"run.once")


def progress(folder, stamp, suffix):
    count = len(stamp["trial"]["takes"])
    receipts = len(list(folder.glob("*.claimed")))
    records = starts(suffix,stamp["requestedMap"])
    finished = re.findall(rb"VR capture stopped\.[^\n]*?errors (\d+), captures (\d+), failed (\d+)\.",suffix)
    if any(int(errors)+int(failures) or not int(n) for errors,n,failures in finished):
        raise ValueError("Failed capture. No further requests")
    if (b"[ERROR]" in suffix or b"Timing stopped." in suffix or
            b"recorder inactive" in suffix or (folder/"stop").exists()):
        raise ValueError("Test host reported a stop or error")
    n = len(finished)
    if not (0 <= n <= len(records) <= receipts <= count and receipts-n <= 1):
        raise ValueError("Out of sequence measurements")
    if (folder/"run.once").exists():
        return "waiting", receipts+1
    if receipts>n:
        return ("measuring" if len(records)>n else "waiting for world"), receipts
    if not n:
        raise ValueError("The initial request is missing")
    files=("pace",) if stamp.get("playerProbe")==1 and stamp["trial"].get("player") else ("pace","copytime")
    observed=stamp["trial"].get("variant")=="desktop22"
    if observed:
        files+=("orbitclock",)
    stage = stamp["trial"].get("variant") in STAGE_TESTS
    if stamp["trial"].get("variant")=="windowstudy":
        # The earlier capture-stopped message precedes teardown. A nonempty
        # shape or timing file can still be open and owned at this point.
        owners=[int(x) for x in re.findall(
            rb"Window study retired\. Take (\d+)\. XR joined, game bindings released\.",suffix)]
        if owners!=list(range(1,len(owners)+1)) or len(owners)>n:
            raise ValueError("Window study owner retirement out of order")
        if len(owners)!=n:
            return "finishing",n
        files+=("shapes",)
    if stage:
        files+=("stagetime",)
    if any(not (folder/f"{prefix}-{n:02}.tsv").exists() or
           (folder/f"{prefix}-{n:02}.tsv").stat().st_size==0 for prefix in files):
        return "finishing", n
    if stage:
        from BenchStages import read_stage
        read_stage(folder/f"stagetime-{n:02}.tsv",n,stamp["trial"]["takes"][n-1]["arm"])
    if observed:
        from BenchOrbit import read_clock
        read_clock(folder/f"orbitclock-{n:02}.tsv",n)
    return ("finished" if n==count else "next"), n


def host_info():
    # Include the active desktop mode. Avoid device serials and user paths.
    line = ("$ErrorActionPreference='Stop';"
            "Get-CimInstance Win32_VideoController | Sort-Object Name | "
            "Select-Object Name,DriverVersion,CurrentRefreshRate,CurrentHorizontalResolution,"
            "CurrentVerticalResolution | ConvertTo-Json -Compress")
    out = subprocess.check_output(["powershell.exe","-NoProfile","-NonInteractive","-Command",line])
    rows = json.loads(out.decode("mbcs"))
    if not rows:
        raise ValueError("No graphics hardware reported")
    return rows


class Trial:
    def __init__(self, lab):
        self.lab = lab
        config = load_json(plain(lab.lab/"bench.local.json"))
        self.addon = directory(config["addon"])
        if self.addon.name.lower() != "gw2vr" or self.addon.parent.name.lower() != "addons":
            raise ValueError("Expected standalone addons/GW2VR")
        self.game = self.addon.parent.parent
        self.player = config["playerSha256"].lower()
        if not re.fullmatch(r"[0-9a-f]{64}", self.player):
            raise ValueError("Pin the installed player SHA-256 before testing")
        self.rollback = directory(config["rollback"])
        self.graphics = Path(config["graphics"])
        self.receipt = self.lab.lab/ACTIVE
        self.notice = self.addon/NOTICE
        self.log = self.addon/"GW2VR.log"
        self.older = self.addon/"GW2VR.1.log"

    def read(self):
        stamp = load_json(plain(self.receipt))
        name = checked_id(stamp["id"])
        if stamp["installedSha256"] != self.player:
            raise ValueError("The local rollback pin changed")
        return stamp, self.rollback/name, self.lab.lab/name

    def warning(self, stamp):
        command = Path(__file__).resolve().with_name("Bench.py")
        return (f"GW2VR temporary test {stamp['id']}. Close GW2 before recovering the player.\r\n"
                f'python -B "{command}" finish --lab "{self.lab.lab}" --partial\r\n').encode("utf-8")

    def arm(self, name, trial):
        checked_id(name)
        require_closed()
        validate(trial)
        folder = self.lab.audit
        backup, target = self.rollback/name, self.lab.lab/name
        if (self.receipt.exists() or self.notice.exists() or backup.exists() or target.exists()
                or any(folder.iterdir())):
            raise ValueError("Use a fresh ID and finish any previous session first")
        plain(self.game/"Gw2-64.exe")
        plain(self.game/"dxgi.dll")
        if sha(plain(self.addon/PLAYER)) != self.player:
            raise ValueError("Installed DLL differs from the pinned player")
        host = self.lab.checked_host()
        before = self.lab.storage(trial["maxBytes"])
        files = {f:sha(plain(self.addon/f)) for f in KEEP if (self.addon/f).exists()}
        if "settings.ini" not in files:
            raise ValueError("Initialize the normal player settings first")
        graphics = sha(plain(self.graphics))
        env = dict(adapters=host_info(), graphicsSha256=graphics, settingsSha256=files["settings.ini"],
                   proxySha256=sha(self.game/"dxgi.dll"), gameBuild=(self.game/"Gw2-64.exe").stat().st_mtime_ns)
        log = plain(self.log).read_bytes()
        stamp = dict(id=name, trial=trial, startedUTC=now(), installedSha256=self.player,
                     **host, files=files, requestedMap=trial["requestedMap"], before=before,
                     markers=trial["markers"],scalePercent=trial["scalePercent"],environment=env,
                     previousLogBytes=len(log),previousLogSha256=hashlib.sha256(log).hexdigest())
        backup.mkdir()
        for f,digest in files.items():
            shutil.copyfile(self.addon/f, backup/f)
            if sha(plain(backup/f)) != digest:
                raise ValueError("Backup verification failed")
        require_closed()
        # Publish recovery instructions before the first change to the live files.
        write_json(self.receipt, stamp)
        try:
            with staged(self.notice) as tmp:
                tmp.write_bytes(self.warning(stamp))
                tmp.rename(self.notice)
            with (folder/"target-map.txt").open("x",encoding="ascii") as stream:
                stream.write(str(trial["requestedMap"]))
            for tag in trial["markers"]:
                (folder/tag).touch(exist_ok=False)
            install(self.lab.dll,self.addon/PLAYER,self.player,host["simSha256"])
            request(folder)
        except BaseException:
            if stopped():
                self.finish(partial=True)
            raise
        print(f"{name} armed. Launch GW2 normally within 180 seconds. No automatic game input.",flush=True)

    def drive(self, timeout=450, *, inspect_only=False):
        """Stay in this one foreground command. Authorize each next measurement
        only after the preceding worker joined and closed its local traces.
        """
        if timeout < 1 or timeout > 900:
            raise ValueError("Use a timeout of 1 to 900 seconds")
        stamp,_,_ = self.read()
        plan = stamp["trial"]
        validate(plan)
        if sha(plain(self.addon/PLAYER)) != stamp["simSha256"]:
            raise ValueError("The installed add-on is not the measured build")
        folder = self.lab.audit
        until = time.monotonic()+timeout
        last = None
        while True:
            raw = self.log.read_bytes()
            suffix,_ = journal(raw, self.older if self.older.is_file() else None,stamp)
            state,n = progress(folder,stamp,suffix)
            if last != (state,n):
                print(f"{stamp['id']} {n}/{len(plan['takes'])} {state}", flush=True)
                last = state,n
            if inspect_only:
                return
            if state == "finished":
                print("All takes have stopped. Close GW2 normally before restoring the player.",flush=True)
                return
            # Keep process discovery out of every measured interval.
            if (state in ("finishing","next") or (n>1 and state=="waiting")) and stopped():
                raise ValueError("GW2 exited during the test. Run finish --partial")
            if time.monotonic() >= until:
                raise ValueError("Time limit reached. No more takes requested. Exit GW2 and run finish")
            if state == "next":
                request(folder)
            elif state == "waiting":
                once = folder/"run.once"
                if once.exists() and time.time()-once.stat().st_mtime > 180:
                    raise ValueError("Expired one-use request. Run finish with GW2 closed")
            time.sleep(.75)

    def await_exit(self, seconds):
        until = time.monotonic() + seconds
        print(f"Waiting up to {seconds} s to restore the player after a normal exit.",flush=True)
        while not stopped():
            if time.monotonic() >= until:
                raise ValueError("Still running. Close GW2 normally and use finish.")
            time.sleep(1.)

    def finish(self, *, partial=False):
        """Recover the player first, including after a crash or truncated run.
        Reentrant if log collection or validation was interrupted.
        """
        require_closed()
        stamp, backup, target = self.read()
        directory(backup)
        dll = plain(self.addon/PLAYER)
        if sha(dll) != self.player:
            install(backup/PLAYER,dll,stamp["simSha256"],self.player)
        if sha(dll)!=self.player:
            raise ValueError("Player not restored")
        restored = []
        for name,digest in stamp["files"].items():
            if name not in KEEP or sha(plain(backup/name)) != digest:
                raise ValueError("Invalid backup manifest")
            dest = self.addon/name
            current = sha(plain(dest)) if dest.exists() else None
            if current != digest:
                # Keep both copies locally. The player always starts the next
                # session with the preferences that preceded this experiment.
                post = backup/("post-"+name)
                if current is not None:
                    if not post.exists():
                        with staged(post) as tmp:
                            shutil.copyfile(dest,tmp)
                            if sha(tmp) != current:
                                raise ValueError("Settings changed while backing up")
                            tmp.rename(post)
                    if sha(plain(post)) != current:
                        raise ValueError("Conflicting post-test settings")
                install(backup/name,dest,current,digest)
                restored.append(name)
        print("Verified original player and preferences. Restored changes:",restored,flush=True)
        if self.notice.exists() and plain(self.notice).read_bytes() == self.warning(stamp):
            self.notice.unlink()
        folder = self.lab.audit
        require_closed()
        if not target.exists():
            directory(folder)
            if target.parent != self.lab.lab or folder.parent != self.lab.root:
                raise ValueError("Invalid archive location")
            folder.rename(target)
        directory(target)
        folder.mkdir(exist_ok=True)
        if any(folder.iterdir()):
            raise ValueError("Another recording is active")
        if (target/"Run.json").exists() and load_json(target/"Run.json") != stamp:
            raise ValueError("Run identity differs from the active receipt")
        if not (target/"Run.json").exists():
            write_json(target/"Run.json",stamp)
        # Move only the one-use state file after preserving the receipt.
        # Even an untrusted or incomplete recording cannot block rollback.
        self.receipt.rename(target/"closed.json")
        after = self.lab.storage(0)
        same = sha(plain(self.graphics)) == stamp["environment"]["graphicsSha256"]
        try:
            display=host_info()
        except (OSError,ValueError,subprocess.SubprocessError):
            display=None
        stable=display is not None and display==stamp["environment"]["adapters"]
        write_json(target/"restored.json",dict(player=sha(dll),ended=now(),after=after,
                                             graphicsUnchanged=same,adaptersAfter=display,
                                             desktopUnchanged=stable,preferences=restored))
        if partial:
            print(f"Partial run saved under {target.name}. No verdict.")
            return
        raw = self.log.read_bytes()
        with (target/"GW2VR.log").open("xb") as out:
            out.write(raw)
        tail, rolled = journal(raw, self.older if self.older.is_file() else None, stamp)
        if rolled:
            shutil.copyfile(plain(self.older),target/self.older.name)
        with (target/"ThisSession.log").open("xb") as out:
            out.write(tail)
        if not same:
            print("Graphics file changed. Keeping data for diagnosis only. No comparison verdict.")
        return target
