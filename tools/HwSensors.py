"""Bounded read-only consumer for HWiNFO shared sensors v2. No driver calls."""
import ctypes as c
from ctypes import c_void_p as V, c_uint32 as U, c_int as I
import math
import struct
import time

HEADER = struct.Struct("<4sIIq6I")
# Match sensor type AND original English name, never a mutable row number.
LABELS = {
    1: {"CPU (Tctl/Tdie)": "cpu_c", "CPU Die (average)": "cpu_die_c",
        "CPU CCD1 (Tdie)": "cpu_ccd_c", "CPU IOD Hotspot": "cpu_io_c",
        "VRM MOS": "vrm_c", "VSOC MOS": "vsoc_c", "System1": "board_c",
        "PCH": "chipset_c", "CPU": "socket_c",
        "Drive Temperature": "hottest_disk_c", "Drive Temperature 2": "hottest_disk2_c",
        "Drive Temperature 3": "hottest_disk3_c", "GPU Temperature": "hw_gpu_edge_c",
        "GPU Hot Spot Temperature": "hw_gpu_hotspot_c",
        "GPU Memory Junction Temperature": "hw_gpu_memory_c",
        "GPU VR VDDC Temperature": "gpu_vddc_c", "GPU VR SoC Temperature": "gpu_socvr_c",
        "GPU VR VDDIO Temperature": "gpu_vddio_c", "GPU VR VDDCI Temperature": "gpu_vddci_c"},
    2: {"+12V": "board_12_v", "+5V": "board_5_v", "+3.3V": "board_3v3_v",
        "Vcore": "board_vcore_v"},
    3: {"CPU": "cpu_fan_rpm", "CPU Fan": "cpu_fan_rpm", "System 1": "case1_rpm",
        "System 2": "case2_rpm", "GPU Fan": "hw_gpu_fan_rpm"},
    5: {"CPU Package Power": "cpu_package_w", "Total Board Power (TBP)": "hw_gpu_board_w",
        "CPU PPT": "cpu_ppt_w", "GPU PPT (Sustained)": "gpu_ppt_w"},
    7: {"Thermal Limit": "cpu_thermal_pct", "CPU PPT Limit": "cpu_ppt_pct",
        "CPU TDC Limit": "cpu_tdc_pct", "CPU EDC Limit": "cpu_edc_pct",
        "GPU Utilization": "hw_gpu_pct", "GPU D3D Usage": "gpu_d3d_pct",
        "GPU Video Encode 0 Usage": "encode_pct", "GPU PPT Limit (Sustained)": "gpu_ppt_pct",
        "GPU Hotspot Thermal Limit": "gpu_hot_limit_pct",
        "GPU Memory Thermal Limit": "gpu_mem_limit_pct",
        "GPU VR GFX Thermal Limit": "gpu_vr_gfx_limit_pct",
        "GPU VR MEM Thermal Limit": "gpu_vr_mem_limit_pct",
        "GPU VR SOC Thermal Limit": "gpu_vr_soc_limit_pct"},
    8: {"Thermal Throttling (HTC)": "cpu_htc", "Thermal Throttling (PROCHOT CPU)": "cpu_prochot",
        "Thermal Throttling (PROCHOT EXT)": "cpu_external", "Total Errors": "whea_errors",
        "Drive Warning": "any_drive_warning", "GPU D3D Memory Dedicated": "gpu_d3d_dedicated_mb",
        "GPU D3D Memory Dynamic": "gpu_d3d_dynamic_mb", "GPU Memory Usage": "hw_gpu_memory_mb",
        "GPU Fan PWM": "gpu_fan_pwm_pct"}
}


def size_of(header):
    sig, ver, _, _, at, size, count, off, width, n = HEADER.unpack_from(header)
    if (sig != b"HWiS" or ver != 2 or not 1 <= count <= 4096 or not 1 <= n <= 32768
            or not 264 <= size <= 4096 or not 316 <= width <= 4096
            or at < HEADER.size or at + size*count > off or off + width*n > 16*1024**2):
        raise ValueError("Unrecognized sensor layout")
    return off + width*n


def decode(data, now, field=0):
    if len(data) != size_of(data) or field not in (0, 1, 2):
        raise ValueError("Inconsistent sensor layout")
    _, _, _, tick, at, size, count, off, width, n = HEADER.unpack_from(data)
    age = now - tick
    result = {"hw_sample_s": tick, "hw_age_ms": round(age*1000)}
    if not -1 <= age < 6:
        result["hw_stale"] = 1
        return result
    for pos in range(off, off + width*n, width):
        kind, group = struct.unpack_from("<II", data, pos)
        if group >= count or kind not in LABELS:
            continue
        label = data[pos+12:pos+140].split(b"\0")[0].decode("ascii", "replace")
        key = LABELS[kind].get(label)
        if not key:
            continue
        if key == "whea_errors" and b"WHEA" not in data[at+group*size+8:at+group*size+136]:
            continue
        unit = data[pos+268:pos+284].split(b"\0")[0]
        val = struct.unpack_from("<d", data, pos+284 + 8*field)[0]
        if not math.isfinite(val) or abs(val) > 1.e9:
            continue
        if kind == 1:
            if unit.endswith(b"F"):
                val = (val-32.) / 1.8
            elif not unit.endswith(b"C"):
                continue
            if not -25 <= val <= 180:
                continue
        elif kind in (2, 3, 5, 7) and unit != {2:b"V",3:b"RPM",5:b"W",7:b"%"}[kind]:
            continue
        # Aggregate repeated sensors (e.g. drives) conservatively. The groups
        # and their serials, network names and process names are never logged.
        value = round(val, 3)
        combine = min if field == 1 else max
        result[key] = combine(result[key], value) if key in result else value
    return result


def api(k, name, ret, *args):
    f = getattr(k, name)
    f.argtypes, f.restype = args, ret
    return f


class Sensors:
    def __init__(self):
        k = c.WinDLL("kernel32", use_last_error=True)
        self.open = api(k, "OpenFileMappingW", V, U, I, c.c_wchar_p)
        self.map = api(k, "MapViewOfFile", V, V, U, U, U, c.c_size_t)
        self.unmap = api(k, "UnmapViewOfFile", I, V)
        self.close = api(k, "CloseHandle", I, V)

    def copy(self, handle, size):
        ptr = self.map(handle, 4, 0, 0, size)
        if not ptr:
            raise c.WinError(c.get_last_error())
        try:
            return c.string_at(ptr, size)
        finally:
            self.unmap(ptr)

    def raw(self):
        # A per-sample handle lets the producer close or revoke the view.
        handle = self.open(4, False, r"Global\HWiNFO_SENS_SM2")
        if not handle:
            raise c.WinError(c.get_last_error())
        try:
            for _ in range(3):
                header = self.copy(handle, HEADER.size)
                n = size_of(header)
                a = self.copy(handle, n)
                b = self.copy(handle, n)
                if a == b and b[:HEADER.size] == header:
                    return b
            raise ValueError("Sensor update in progress")
        finally:
            self.close(handle)

    def read(self):
        return decode(self.raw(), time.time())


if __name__ == "__main__":
    import json
    raw = Sensors().raw()
    now = time.time()
    print(json.dumps(dict(current=decode(raw, now), minimum=decode(raw, now, 1),
                          maximum=decode(raw, now, 2)), indent=2))
