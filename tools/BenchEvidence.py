"""Receipt and suffix validation shared by one-launch diagnostic readers.

This checks internal consistency of a local record. The binary identity
comes from the prelaunch verified host and isn't re-created from Git HEAD.
"""
from pathlib import Path
import hashlib
import re
from BenchLab import directory, load_json, plain
from BenchPlan import MIB, validate
from SessionEvidence import eye_sizes, launch_log


def require(value, reason):
    if not value:
        raise ValueError(reason)


def identities(meta, closed, restored, name):
    plan = meta["trial"]
    validate(plan)
    require(meta == closed and meta["id"] == name and not meta.get("playerProbe")
            and not plan.get("player") and meta["requestedMap"] == plan["requestedMap"]
            and meta["scalePercent"] == plan["scalePercent"] and meta["markers"] == plan["markers"],
            "Not the requested closed simulator trial")
    env, files = meta["environment"], meta["files"]
    keys = ("worktreeHash","simSha256","installedSha256","buildConfigSha256","previousLogSha256")
    hashes = [meta[key] for key in keys] + list(files.values()) + [
        env[key] for key in ("proxySha256","settingsSha256","graphicsSha256")]
    require(re.fullmatch("[0-9a-f]{40}", meta["revision"]) and
            all(isinstance(v, str) and re.fullmatch("[0-9a-f]{64}", v) for v in hashes),
            "Missing or malformed trial identity")
    require(meta["simSha256"] != meta["installedSha256"] == files["GW2VR.dll"] == restored["player"]
            and files["settings.ini"] == env["settingsSha256"] and restored["preferences"] == []
            and env["gameBuild"] > 0 and env["adapters"]
            and restored["desktopUnchanged"] is True and restored["graphicsUnchanged"] is True
            and env["adapters"] == restored["adaptersAfter"],
            "Host, restored player, settings, graphics or adapter discrepancy")


def diagnostic(folder):
    folder = directory(Path(folder))
    def receipt(name):
        path = plain(folder/name)
        require(0 < path.stat().st_size <= MIB, "Invalid receipt size")
        return load_json(path)
    meta = receipt("Run.json")
    identities(meta, receipt("closed.json"), receipt("restored.json"), folder.name)
    plan = meta["trial"]
    count = len(plan["takes"])
    payload = {f.name:plain(f).stat().st_size for f in folder.iterdir()}
    require(sum(payload.values()) <= plan["maxBytes"], "Saved data exceeds declared budget")
    require({n for n,size in payload.items() if not size} == set(plan["markers"]),
            "Unexpected, missing or written control")
    claims = [n for n in payload if n.endswith(".claimed")]
    require(len(claims) == count and all(re.fullmatch(r"run-[0-9]+\.claimed", n) and
            0 < payload[n] <= 32 and (folder/n).read_text("ascii").strip() == n[4:-8] for n in claims),
            "Missing or mismatched one-shot claim")
    require(0 < payload["target-map.txt"] <= 16 and
            (folder/"target-map.txt").read_text("ascii").strip() == str(meta["requestedMap"]),
            "Inconsistent target map")
    def log(name):
        require(0 < payload[name] <= 16*MIB, "Invalid game journal size")
        return (folder/name).read_bytes()
    raw = log("GW2VR.log")
    old = log("GW2VR.1.log") if "GW2VR.1.log" in payload else None
    data = launch_log(raw,meta,old)
    require(data == log("ThisSession.log") and b"[ERROR]" not in data,
            "Launch log mismatch or recorded error")
    require(eye_sizes(data,plan["scalePercent"]) == [t["extent"] for t in plan["takes"]],
            "OpenXR mode or rendered dimensions differ from the plan")
    return meta, data, dict(revision=meta["revision"],worktreeHash=meta["worktreeHash"],
                            host=meta["simSha256"],configuration=meta["buildConfigSha256"],
                            receipt=hashlib.sha256((folder/"Run.json").read_bytes()).hexdigest())
