"""Summarize a 0.6 through 0.9 live simulator report. Only standard Python 3 is required."""
import re
import sys
from pathlib import Path


def value(line, key):
    field = re.search(r"(?:^|\| )" + re.escape(key) + r" ([0-9.eE+-]+)(?: |$)", line)
    if not field:
        raise ValueError("Missing field " + key)
    return float(field.group(1))


def measure(path):
    lines = Path(path).read_text(encoding="utf-8-sig").splitlines()
    if not lines[0].startswith("Completed") or not any("XR validation OK" in l for l in lines):
        raise ValueError("Incomplete run")
    request = next(l for l in lines if l.startswith("Refresh requests |"))
    limit = int(value(request, "80 ms minimum"))
    fast = int(value(request, "pipelined"))
    control = int(value(request, "alternating")) if "alternating" in request else 0
    cpu = int(value(request, "sustained CPU")) if "sustained CPU" in request else 0
    gpu = int(value(request, "sustained GPU")) if "sustained GPU" in request else 0
    retained = int(next((l.split()[2] for l in lines if l.startswith("Retained requests ")), 0))
    walk = next((l for l in lines if l.startswith("Walk result |")), None)
    if walk:
        retained = int(value(walk, "requests"))
        samples = [l for l in lines if l.startswith("Travel ")]
        print(walk)
        for k in ("retained views", "retained draws", "retained bytes", "color views"):
            a = [int(value(l,k)) for l in samples]
            if a:
                print(f"{k}    peak {max(a)}    last {a[-1]}")
    geom = {int(l.split()[2]): l for l in lines if l.startswith("Geometry read ")}
    batches = {int(l.split()[1]): l for l in lines if l.startswith("Batch ") and "eye commands" in l}
    first_end = 2 + limit + fast + control + cpu + gpu
    extra = sorted(i for i in batches if i >= first_end)
    skipped = sorted(int(l.split()[2]) for l in lines if l.startswith("Front skipped "))
    requested = sorted(extra + skipped)
    if len(requested) != retained or (requested and requested != list(range(requested[0], requested[0]+retained))) or set(batches) - set(extra) != set(range(2, first_end)):
        raise ValueError("Requested and delivered sequence numbers disagree")
    stop = 2 + limit + fast
    windows = [("80 ms", range(2, 2 + limit)), ("No timer", range(2 + limit, stop))]
    if control and "transfer control 1" in request:
        windows += [("Staging control", range(stop, stop + control, 2)),
                    ("GPU transfer control", range(stop + 1, stop + control, 2))]
    elif control:
        for name, sync in [("Control on game thread", True), ("Control on worker", False)]:
            window = [i for i in range(stop, stop + control) if ("copy on producer" in geom[i]) == sync]
            windows.append((name, window))
    start = stop + control
    if cpu or gpu:
        windows += [("Sustained CPU", range(start, start + cpu)),
                    ("Sustained GPU", range(start + cpu, start + cpu + gpu))]
    if walk:
        windows.append(("Walk trigger and test", extra))
    elif retained:
        updates = [l for l in lines if l.startswith("Front update ")]
        both = sum(value(l, "geometry retained") == 1 and value(l, "lighting retained") == 1 for l in updates)
        print(f"Front requests {retained}, accepted {len(extra)}, skipped {len(skipped)}, both side channels retained {both}")
        windows.append(("Live front", extra))
    for label, window in windows:
        count = len(window)
        if not count:
            print(label, "no delivered pairs")
            continue
        hz = f"    {count / 4.7:.2f} Hz" if window[0] < stop or (window[0] >= start and not walk) else ""
        draws = sorted(int(value(batches[i], "native draws")) for i in window)
        print(f"{label}    {count} fresh pairs{hz}    {draws[count // 2]} median draws")
        rows = []
        for i in window:
            g, b = geom[i], batches[i]
            rows.append({
                "Game staging": value(b, "stage"),
                "Game read and unmap": value(b, "read") + value(g, "game unmap ms"),
                "Copy work on either thread": value(g, "texture copy ms") + value(g, "geometry copy ms"),
                "Worker index unpack": value(g, "unpack ms"),
                "Private preparation": value(b, "prepare"),
                "Capture to eye commands": value(b, "eye commands"),
            })
        print(f"{'Milliseconds':28} {'Median':>8} {'P95':>8} {'Max':>8}")
        for k in rows[0]:
            a = sorted(row[k] for row in rows)
            print(f"{k:28} {a[count // 2]:8.2f} {a[int(.95 * count)]:8.2f} {a[-1]:8.2f}")


if __name__ == "__main__":
    measure(sys.argv[1])
