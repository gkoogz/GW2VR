"""Compare GW2 returns, outbound Steam dashboard requests and OpenXR focus.

Read the local PC logs only. Output is one row of counts per session with
returns. In particular a return of game focus need not be a click in VR.
"""
from argparse import ArgumentParser
from bisect import bisect_left
from datetime import datetime, timedelta
from pathlib import Path
import re


MONTHS = "Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec".split()
STEAM = re.compile(r"^\w+ (\w+) +(\d+) (\d{4}) (\d\d):(\d\d):(\d\d)\.(\d{3}) ")
STATE = re.compile(r"Transitioning XrSession from XR_SESSION_STATE_(\w+) to XR_SESSION_STATE_(\w+)")
TARGET = re.compile(r'"overlay_key"\s*:\s*"valve\.steam\.gamepadui\.appoverlay\.1284210[."]')
SPAN = timedelta(milliseconds=600)


def steam(lines, token):
    stamp = None
    for line in lines:
        if line.startswith("|"):
            if stamp and token in line:
                yield stamp, line
            continue
        stamp = None
        match = STEAM.match(line)
        if not match or match[1] not in MONTHS:
            continue
        try:
            stamp = datetime(int(match[3]), MONTHS.index(match[1])+1, int(match[2]),
                             int(match[4]), int(match[5]), int(match[6]), int(match[7])*1000)
        except ValueError:
            continue
        if token in line:
            yield stamp, line


def game_times(lines):
    for line in lines:
        if "Focus returned after " in line:
            try:
                yield datetime.fromisoformat(line[:23])
            except ValueError:
                continue


def summarize(game, xr, dashboard):
    returns = sorted(set(game_times(game)))
    shows = sorted(set(t for t, line in steam(dashboard, "[DashboardRequest] Send S->C")
                       if "ShowGame/ShowOverlay" in line and TARGET.search(line)))
    events = [(t, m[1], m[2]) for t, line in steam(xr, "Transitioning XrSession")
              if (m := STATE.search(line))]
    session = 0
    rows = {}
    for i, (t, _, state) in enumerate(events):
        if state == "READY":
            session += 1
        if state != "FOCUSED":
            continue
        end, prev, after = events[i+1] if i+1 < len(events) else (datetime.max, "", "")
        # An orderly shutdown also passes through VISIBLE. A dashboard
        # interruption returns to FOCUSED without a session teardown.
        loss = (prev == "FOCUSED" and after == "VISIBLE" and i+2 < len(events)
                and events[i+2][2] == "FOCUSED")
        for j in range(bisect_left(returns, t), bisect_left(returns, end)):
            start = returns[j]
            following = returns[j+1] if j+1 < len(returns) else datetime.max
            k = bisect_left(shows, start)
            sent = k < len(shows) and shows[k] <= start+SPAN and shows[k] < min(end, following)
            lost = loss and end <= start+SPAN and end <= following
            row = rows.setdefault(session, [0, 0, 0, 0])
            for col, count in enumerate((1, sent, lost, sent and lost)):
                row[col] += int(count)
    return list(rows.values())


def lines(paths):
    for path in paths:
        with path.open(encoding="utf-8-sig", errors="replace") as source:
            yield from source


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("steam_logs", type=Path, help="Steam logs directory")
    parser.add_argument("game_logs", nargs="+", type=Path, help="GW2VR logs including rotations")
    args = parser.parse_args()
    rows = summarize(lines(args.game_logs), lines([args.steam_logs / "xrclient_Gw2-64.txt"]),
                     lines([args.steam_logs / "vrwebhelper_systemui.txt"]))
    print("Session  Returns  GW2 dashboard sent  XR loss and resumption  Both within 600 ms")
    for number, (count, shown, lost, both) in enumerate(rows, 1):
        print(f"{number:7}  {count:7}  {shown:18}  {lost:22}  {both:18}")
    if not rows:
        print("No returns with matching OpenXR focus records.")
