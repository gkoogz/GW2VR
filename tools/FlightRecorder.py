"""Read-only Windows telemetry for a finite GW2 observation. No tuning or load.

Python x64 + psutil. Uses the installed display driver and selected HWiNFO VSB
counters, plus live shared sensor data when enabled in HWiNFO.
Missing and expired data stay missing.
Each JSON record takes its own 4 KiB page, flushed before the next write.
"""
import argparse
from collections import defaultdict
import ctypes as c
from ctypes import c_int as I, c_char as C, c_void_p as V, byref, c_uint32 as U
from datetime import datetime, timezone
import json
import math
import os
from pathlib import Path
import statistics
import time
import HwSensors
import zlib

PAGE = 4096
MiB = 1024 * 1024


def compact(o):
    return json.dumps(o, separators=(",", ":"), sort_keys=True, allow_nan=False).encode("ascii")


def encode(d):
    body = compact(d)
    b = b'{"crc32":"%08x","record":' % zlib.crc32(body) + body + b"}"
    if len(b) >= PAGE:
        raise ValueError("Record exceeds page")
    return b.ljust(PAGE - 1) + b"\n"


def read_log(path):
    """Report every bad or missing page. Later good pages are recoverable."""
    valid, errors = [], []
    with open(path, "rb", buffering=0) as stream:
        page = -1
        while True:
            b = stream.read(PAGE)
            if not b:
                break
            page += 1
            if len(b) != PAGE:
                errors.append((page, "partial"))
                continue
            try:
                item = json.loads(b)
                record = item["record"]
                if record["seq"] != page or encode(record) != b:
                    raise ValueError()
            except (ValueError, OverflowError, KeyError, TypeError, RecursionError):
                errors.append((page, "invalid"))
                continue
            valid.append(record)
    return valid, errors


def winfn(lib, fn, result, *args):
    f = getattr(lib, fn)
    f.argtypes, f.restype = args, result
    return f


class Journal:
    def __init__(self, filename):
        # A separate, newly created file per run. Never truncate prior evidence.
        self.seq = 0
        self.k = k = c.WinDLL("kernel32", use_last_error=True)
        create = winfn(k, "CreateFileW", V, c.c_wchar_p, U, U, V, U, U, V)
        self.write = winfn(k, "WriteFile", I, V, V, U, c.POINTER(U), V)
        self.flush = winfn(k, "FlushFileBuffers", I, V)
        self.release = winfn(k, "CloseHandle", I, V)
        # GENERIC_WRITE, shared read, CREATE_NEW, WRITE_THROUGH | NORMAL.
        self.h = create(str(filename), 0x40000000, 1, None, 1, 0x80000080, None)
        if self.h == V(-1).value:
            raise c.WinError(c.get_last_error())

    def record(self, kind, **data):
        stamp = time.time_ns()
        packed = encode(dict(data, kind=kind, seq=self.seq, epoch_ns=stamp,
                             utc=datetime.fromtimestamp(stamp / 1e9, timezone.utc).isoformat(),
                             monotonic_ns=time.monotonic_ns()))
        n = U()
        if not self.write(self.h, packed, len(packed), byref(n), None):
            raise c.WinError(c.get_last_error())
        if n.value != len(packed):
            raise IOError("short write")
        if not self.flush(self.h):
            raise c.WinError(c.get_last_error())
        self.seq += 1

    def close(self):
        if not self.release(self.h):
            raise c.WinError(c.get_last_error())


class Adapter(c.Structure):
    # Windows layout of AdapterInfo in AMD's public ADL SDK.
    _fields_ = [("size", I), ("index", I), ("udid", C*256), ("bus", I),
                ("device", I), ("func", I), ("vendor", I), ("name", C*256),
                ("display", C*256), ("present", I), ("exist", I),
                ("unused", C*768), ("display_index", I)]


class Metrics(c.Structure):
    _fields_ = [("size", I), ("data", (I*2)*256)]


class Radeon:
    # ADL_PMLOG_* in adl_defines.h. Never call any Overdrive setter.
    fields = {1: "gpu_core_mhz", 2: "gpu_mem_mhz", 8: "gpu_edge_c", 9: "gpu_memory_c",
              10: "gpu_vrvddc_c", 11: "gpu_vrmvdd_c", 14: "gpu_fan_rpm",
              19: "gpu_pct", 20: "gpu_mem_busy_pct", 21: "gpu_core_mv",
              24: "gpu_vrsoc_c", 27: "gpu_hotspot_c", 35: "gpu_throttle_mask",
              73: "gpu_board_w"}

    def __init__(self):
        if c.sizeof(V) != 8:
            raise OSError("Requires x64 Python")
        system32 = Path(os.environ["SystemRoot"]) / "System32"
        self.lib = lib = c.WinDLL(str(system32/"atiadlxx.dll"))
        self.crt = c.CDLL(str(system32/"msvcrt.dll"))
        create = winfn(lib, "ADL2_Main_Control_Create", I, V, I, c.POINTER(V))
        self.destroy = winfn(lib, "ADL2_Main_Control_Destroy", I, V)
        count = winfn(lib, "ADL2_Adapter_NumberOfAdapters_Get", I, V, c.POINTER(I))
        info = winfn(lib, "ADL2_Adapter_AdapterInfo_Get", I, V, c.POINTER(Adapter), I)
        self.query = winfn(lib, "ADL2_New_QueryPMLogData_Get", I, V, I, c.POINTER(Metrics))
        self.h = V()
        if create(c.cast(self.crt.malloc, V), 1, byref(self.h)) != 0 or not self.h:
            raise OSError("ADL setup")
        try:
            n = I()
            if count(self.h, byref(n)) or not (1 <= n.value <= 128):
                raise OSError("ADL count")
            rows = (Adapter * n.value)()
            for row in rows:
                row.size = c.sizeof(row)
            if info(self.h, rows, c.sizeof(rows)):
                raise OSError("ADL info")
            candidates = {}
            for row in rows:
                if row.present and row.vendor in (1002, 0x1002):
                    candidates.setdefault((row.bus, row.device, row.func), row)
            if len(candidates) != 1:
                raise OSError("Ambiguous Radeon device")
            dev = next(iter(candidates.values()))
            self.name = dev.name.decode("ascii", "replace")[:96]
            self.index = dev.index
        except BaseException:
            self.close()
            raise

    def read(self):
        v = Metrics()
        v.size = c.sizeof(v)
        rc = self.query(self.h, self.index, byref(v))
        if rc:
            return {"gpu_error": rc}
        result = {}
        for idx, label in self.fields.items():
            support, n = v.data[idx]
            if support != 1 or n < 0:
                continue
            if label.endswith("_c") and not 1 <= n <= 180:
                continue
            result[label] = n
        return result

    def close(self):
        if self.h:
            self.destroy(self.h)
            self.h = V()


def vsb():
    """Use the existing HWiNFO Gadget export only. No registry writes."""
    import winreg as reg
    d = {}
    fields = {"CPU Package Power": "cpu_package_w", "Total Board Power (TBP)": "hw_gpu_board_w",
              "GPU Memory Usage": "hw_gpu_memory_mb", "GPU Utilization": "hw_gpu_pct",
              "CPU (Tctl/Tdie)": "hw_cpu_tctl_c", "CPU Die (average)": "hw_cpu_die_c",
              "CPU Fan": "cpu_fan_rpm", "CPU FAN": "cpu_fan_rpm", "VRM MOS": "hw_vrm_c"}
    with reg.OpenKey(reg.HKEY_CURRENT_USER, r"Software\HWiNFO64\VSB", 0, reg.KEY_READ) as key:
        count, last = reg.QueryInfoKey(key)[1:]
        d["vsb_age_ms"] = max(0, int(time.time()*1000) - (last//10000 - 11644473600000))
        if d["vsb_age_ms"] > 6000:
            return d
        for i in range(min(count, 400)):
            name, value, _ = reg.EnumValue(key, i)
            if not name.startswith("Label") or not name[5:].isdecimal() or value not in fields:
                continue
            try:
                display = str(reg.QueryValueEx(key, "Value"+name[5:])[0])
                val = float(str(reg.QueryValueEx(key, "ValueRaw"+name[5:])[0]).replace(",", "."))
                label = fields[value]
                if label.endswith("_c"):
                    if display.endswith("F"):
                        val = (val-32)/1.8
                    elif not display.endswith("C"):
                        continue
                if math.isfinite(val):
                    d[label] = round(val, 3)
            except (OSError, ValueError):
                continue
    return d


class Performance(c.Structure):
    _fields_ = [("cb", U)] + [(s, c.c_size_t) for s in
        "commit limit peak total avail cache kernel paged nonpaged pagesize".split()] + [
            ("handles", U), ("processes", U), ("threads", U)]


class WorldSignal:
    """Read just liveness from the game's public link, with no identity or position."""
    def __init__(self):
        k = c.WinDLL("kernel32", use_last_error=True)
        self.open = winfn(k, "OpenFileMappingW", V, U, I, c.c_wchar_p)
        self.view = winfn(k, "MapViewOfFile", V, V, U, U, U, c.c_size_t)
        self.drop = winfn(k, "UnmapViewOfFile", I, V)
        self.close = winfn(k, "CloseHandle", I, V)
        self.last = None

    def read(self, pid):
        h = self.open(4, False, "MumbleLink")
        if not h:
            self.last = None
            return {}
        try:
            p = self.view(h, 4, 0, 0, 1192)
            if not p:
                return {}
            try:
                def u(i):
                    return U.from_address(p+i).value
                tick = u(4)
                # GW2 advertises the 48-byte positional context even when
                # its full MumbleLink extension is present. MapView checked
                # all offsets and we still require the exact process ID.
                valid = (u(0) == 2 and tick and u(1104) >= 48 and u(1136)
                         and u(1188) == pid and tick == u(4))
                if not valid:
                    self.last = None
                    return {"gw2_world_sample": 0}
                changed = self.last is not None and self.last[0] == pid and self.last[1] != tick
                self.last = (pid, tick)
                return {"gw2_world_sample": 1, "gw2_tick_advanced": int(changed),
                        "gw2_map_open": u(1156) & 1}
            finally:
                self.drop(p)
        finally:
            self.close(h)


class Host:
    def __init__(self):
        import psutil
        self.ps = psutil
        self.world = WorldSignal()
        self.ps.cpu_percent()
        self.perf = winfn(c.WinDLL("psapi"), "GetPerformanceInfo", I, c.POINTER(Performance), U)

    def read(self):
        r = {"cpu_busy_pct": self.ps.cpu_percent()}
        b = Performance()
        b.cb = c.sizeof(b)
        if self.perf(byref(b), b.cb) and b.pagesize:
            for a in ("commit", "limit", "peak", "avail", "total", "nonpaged"):
                r[a+"_mib"] = getattr(b, a)*b.pagesize//MiB
        for p in self.ps.process_iter(attrs=["name"]):
            name = (p.info["name"] or "").lower()
            if name not in ("gw2-64.exe", "vrcompositor.exe", "vrserver.exe"):
                continue
            stem = "gw2" if name.startswith("gw2") else name[:-4]
            try:
                m = p.memory_info()
                r[stem+"_rss_mib"] = m.rss//MiB
                r[stem+"_private_mib"] = m.private//MiB
                r[stem+"_handles"] = p.num_handles()
                if stem == "gw2":
                    r["gw2_age_s"] = round(max(0, time.time()-p.create_time()), 1)
                    r["gw2_read_mib"] = p.io_counters().read_bytes//MiB
                    r.update(self.world.read(p.pid))
            except (self.ps.Error, OSError, AttributeError):
                r[stem+"_unavailable"] = 1
        return r


class Limits:
    """Conservative early exits for a brief, attended low-rate measurement.

    These thresholds are experiment limits, not hardware safety specifications.
    They cannot protect against a transient power fault between samples.
    """
    def __init__(self):
        self.stopped = ""
        self.power = []
        self.count = 0

    def decide(self, r):
        if self.stopped:
            return self.stopped
        for k, lo, hi in (("hw_age_ms", -500, 4000), ("cpu_c", 1, 80),
                          ("cpu_fan_rpm", 400, 9000), ("gpu_hotspot_c", 1, 85),
                          ("gpu_memory_c", 1, 88), ("vrm_c", 1, 80),
                          ("gpu_board_w", 1, 230), ("cpu_htc", 0, 1),
                          ("cpu_prochot", 0, 1), ("cpu_external", 0, 1),
                          ("whea_errors", 0, 1), ("any_drive_warning", 0, 1)):
            if k not in r or not lo <= r[k] < hi:
                self.stopped = k if k in r else "missing_"+k
                return self.stopped
        self.power = (self.power+[r["gpu_board_w"]])[-4:]
        if len(self.power) == 4 and sum(self.power) >= 4*165:
            self.stopped = "sustained_board_w"
            return self.stopped
        self.count += 1
        return "ok" if self.count >= 4 else "warmup"


class StudyPulse:
    """One timestamp only. Never launch a game or control any system setting."""
    name = r"Local\GW2VR-Study-Pulse-1"

    def __init__(self):
        k = c.WinDLL("kernel32", use_last_error=True)
        create = winfn(k, "CreateFileMappingW", V, V, V, U, U, U, c.c_wchar_p)
        view = winfn(k, "MapViewOfFile", V, V, U, U, U, c.c_size_t)
        self.unmap = winfn(k, "UnmapViewOfFile", I, V)
        self.release = winfn(k, "CloseHandle", I, V)
        self.tick = winfn(k, "GetTickCount64", c.c_uint64)
        c.set_last_error(0)
        self.h = create(V(-1), None, 4, 0, 8, self.name)
        if not self.h:
            raise c.WinError(c.get_last_error())
        if c.get_last_error() == 183:
            self.release(self.h)
            raise FileExistsError("A study signal already exists")
        self.p = view(self.h, 2, 0, 0, 8)
        if not self.p:
            error = c.get_last_error()
            self.release(self.h)
            raise c.WinError(error)
        self.value = c.c_uint64.from_address(self.p)
        self.value.value = 0

    def publish(self, stamp):
        self.value.value = stamp

    def close(self):
        self.value.value = 0
        self.unmap(self.p)
        self.release(self.h)


def record(path, seconds, interval, study=False):
    if not 1 <= seconds <= 7200 or not .5 <= interval <= 5:
        raise ValueError("Allowed duration 1..7200s, interval 0.5..5s")
    if study and interval != .5:
        raise ValueError("The limited study requires --interval 0.5")
    path.parent.mkdir(parents=True, exist_ok=True)
    device = None
    try:
        device = Radeon()
    except (AttributeError, OSError):
        pass
    host = Host()
    j = Journal(path)
    sensors = HwSensors.Sensors()
    pulse = None
    try:
        if study:
            limits = Limits()
            pulse = StudyPulse()
        j.record("start", schema=1, gpu=device.name if device else "unavailable",
                 interval=interval, duration=seconds, cpu_source="HWiNFO SM2", limited_study=study)
        print("RECORDER OPEN", path, flush=True)
        start = tick = time.monotonic()
        previous_flush = 0
        while time.monotonic() < start + seconds:
            values = {}
            before = time.monotonic()
            stamp = pulse.tick() if pulse else 0
            for key, fn in (("adl", device.read if device else None),
                            ("hw", sensors.read), ("host", host.read)):
                if fn:
                    try:
                        values.update(fn())
                    except (OSError, ValueError, OverflowError):
                        values[key+"_error"] = 1
            if "cpu_c" not in values:
                try:
                    values.update(vsb())
                except OSError:
                    values["vsb_error"] = 1
            if "gpu_hotspot_c" in values and "gpu_edge_c" in values:
                values["gpu_delta_c"] = values["gpu_hotspot_c"] - values["gpu_edge_c"]
            if pulse:
                values["study"] = limits.decide(values)
                if values["study"] != "ok":
                    pulse.publish(0)
            t0 = time.monotonic()
            j.record("reading", ms=round((before-start)*1000),
                     read_ms=round((t0-before)*1000, 2),
                     prior_flush_ms=previous_flush, **values)
            if pulse and values["study"] == "ok":
                # Only publish after the page is durable. Slow or wedged I/O
                # cannot keep a stale sample alive by assigning a fresh time.
                pulse.publish(stamp)
            previous_flush = round(1000*(time.monotonic() - t0), 2)
            tick += interval
            remaining = min(tick, start+seconds) - time.monotonic()
            if remaining < 0:
                tick = time.monotonic()
            else:
                time.sleep(remaining)
        j.record("end", reason="elapsed")
    finally:
        if pulse:
            pulse.close()
        j.close()
        if device:
            device.close()


def summary(path):
    rows, errors = read_log(path)
    s = [r for r in rows if r["kind"] == "reading"]
    d = {"pages": len(rows), "readings": len(s), "bad_pages": errors,
         "closed": bool(rows and rows[-1]["kind"] == "end" and not errors)}
    if not s:
        return d
    gaps = [b["ms"]-a["ms"] for a, b in zip(s, s[1:])]
    d.update(first_utc=s[0]["utc"], last_utc=s[-1]["utc"], largest_gap_ms=max(gaps, default=None))
    nums = defaultdict(list)
    unique_cpu = set()
    for r in s:
        for key, value in r.items():
            if key in ("ms", "epoch_ns", "seq", "utc", "monotonic_ns", "cpu_sample_ms"):
                continue
            if isinstance(value, (int, float)):
                nums[key].append((value, r["utc"]))
        if "cpu_c" in r:
            stamp = r.get("hw_sample_s", r.get("cpu_sample_ms"))
            if stamp is not None:
                unique_cpu.add(stamp)
    d["unique_cpu_samples"] = len(unique_cpu)
    d["metrics"] = {}
    for k, pairs in sorted(nums.items()):
        vals = [v for v, t in pairs]
        peak = max(vals)
        d["metrics"][k] = dict(n=len(vals), min=min(vals), median=statistics.median(vals),
            max=peak, peak_utc=pairs[vals.index(peak)][1], last=vals[-1], last_utc=pairs[-1][1])
    return d


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="action", required=True)
    rec = sub.add_parser("record")
    rec.add_argument("path", type=Path)
    rec.add_argument("--seconds", type=int, default=120)
    rec.add_argument("--interval", type=float, default=1.)
    rec.add_argument("--limited-study", action="store_true",
                     help="Signal the separate one-use, low-rate developer test only while readings are fresh.")
    report = sub.add_parser("report")
    report.add_argument("path", type=Path)
    args = ap.parse_args()
    if args.action == "record":
        record(args.path, args.seconds, args.interval, args.limited_study)
    else:
        print(json.dumps(summary(args.path), indent=2))
