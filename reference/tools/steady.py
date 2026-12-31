"""Recheck D092's intervention interior and the missing camera status messages.

Usage: python -B reference/tools/steady.py LAB_DIRECTORY
Revalidates private bytes against the historical receipt. Never loads game code,
infers a click time or reads user inputs. The printed summary contains counts.
"""
from __future__ import annotations
import argparse
from datetime import datetime
from pathlib import Path
import re
from statistics import median

from corpus import HERE, jstr, jsonfile, lines, sha
from economy import reserve, regular
from history import digest, require
from pinned import original

STAMP = re.compile(r"^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3})\s+\[GW2 VR\]\s+\[INFO\]\s+(.*)$")
EVENTS = ("Starting world orbit.","Game camera captured.","Game camera responding to headset.")


def audit(log, rows):
    records, offsets = [], []
    origin = datetime(2000, 1, 1)
    for line in log.splitlines():
        m = STAMP.fullmatch(line)
        if not m:
            continue
        text = m[2].strip()
        knot = re.match(r"(?:XR|World) totals at (\d+) ms\.", text)
        if not knot and text not in EVENTS:
            continue
        # Local differences only. No local date or absolute timestamp is exported.
        delta = datetime.fromisoformat(m[1]) - origin
        tick = (delta.days*86400+delta.seconds)*1000+delta.microseconds//1000
        if knot:
            offsets.append(int(knot[1])-tick)
        else:
            records.append((tick,EVENTS.index(text)))
    require(len(offsets)>=2 and max(offsets)-min(offsets)<=64, "Inconsistent status clock")
    require(all(a[0]<=b[0] for a,b in zip(records,records[1:])), "Reversed status clock")
    # Join only unequivocal interior pairs. 100 ms clearance covers the coarse
    # time base and the asynchronous logging. These are *status* intervals.
    earlier, later = rows[0]["submit"],rows[-1]["submit"]
    pairs = [u-t for (t,x),(u,y) in zip(records,records[1:]) if x==1 and y==2 and
             earlier+100<=t+min(offsets) and u+max(offsets)<later-100]
    return dict(statusCounts=dict(zip(("start","captured","responding"),
                                      (sum(x==i for _,x in records) for i in range(3)))),
                offsetSpreadMs=max(offsets)-min(offsets), adjacent=len(pairs),
                statusOnlyMedianMs=median(pairs) if pairs else None,
                statusOnlyMaxMs=max(pairs,default=None))


def compute(lab):
    from json import loads
    d, = (x for line in lines(HERE/"events"/"baseline-timing.jsonl") if (x:=loads(line))["id"]=="D092")
    require(d["requestedHz"]==90 and d["variant"]=="desktop30" and d["strict"] and
            d["motion"]=="glance" and d["mode"]=="Fixed" and d["restored"],"Unexpected D092 scope")
    p=regular(lab/"delta92")
    def checked(name,checksum):
        f=p/name
        require(f.resolve(strict=True)==f and f.is_file() and f.stat().st_size<=32*(1<<20) and
                digest(f)==checksum,"Local evidence differs "+name)
        return f
    for name,h in d["receipts"].items():
        checked(name,h)
    sections=re.split(r" Timing worker\. Take [1-4],", (p/"ThisSession.log").read_text("utf8","replace"))[1:]
    require(len(sections)==len(d["observations"])==4,"Incomplete launch")
    load_rows=original().MotionTiming.read
    results=[]
    for i,(rec,section) in enumerate(zip(d["observations"],sections),1):
        limit=30 if i in (2,3) else 0
        require(rec["arm"]=="ABBA"[i-1] and rec["metrics"]["desktopLimit"]==limit,"Wrong intervention")
        path=checked(f"pace-{i:02}.tsv",rec["pace"])
        cp=checked(f"copytime-{i:02}.tsv",rec["jobs"])
        data=load_rows(path)
        rows=[r for r in data if 8<=r["s"]<26]
        require(rows and rows[0]["s"]<8.1 and rows[-1]["s"]>=25.9 and
                all(r["projected"] and r["thread"] and r["geometry"] and not r["failed"] and
                    r["scene"]==r["sdScene"]>0 for r in rows),"Bad steady row")
        a,b=rows[0]["submit"],rows[-1]["submit"]
        # Require that the CPU jobs actually show the chosen period inside the window.
        header,*body=lines(cp)
        h=header.split()
        idx=[h.index(x) for x in ("eye","issued","limit")]
        limits={int(v[idx[2]]) for t in body if len(v:=t.split())==len(h) and
                int(v[idx[0]])==0 and a<float(v[idx[1]])<b}
        require(limits=={limit},"Period not observed")
        changes=[y for x,y in zip(rows,rows[1:]) if x["scene"]!=y["scene"]]
        require(changes and all(x["submit"]<y["submit"] and x["scene"]<=y["scene"]
                                for x,y in zip(rows,rows[1:])),"Unordered scenes")
        times=[a]+[e["submit"] for e in changes]+[b]
        gaps=[right-left for left,right in zip(times,times[1:])]
        stats=audit(section,rows)
        results.append(dict(arm=rec["arm"],limit=limit,elapsedMs=round(b-a,4),
                            submissionsHz=round((len(rows)-1)*1000/(b-a),3),
                            scenesHz=round(len(changes)*1000/(b-a),3),
                            first50Ms=round(median(c["submit"]-c["sdBegan"] for c in changes),3),
                            holdsOver83=sum(g>83 for g in gaps),lastPartialOver83=gaps[-1]>83,
                            maxObservedHoldMs=round(max(gaps),3),**stats))
    return dict(id="D092I",title="Interior of D092 and incomplete camera event coverage",
                parent="D092",source="Closed D092 rows, original table reader at B, same jobs and session suffix",
                scope="Simulated OpenXR, 90 Hz strict, 3036 square per eye, Fixed. [8,26) s chosen retrospectively.",
                limits="Scene gaps are clipped at both edges. Threshold >83 ms. Start/capture/response are emitted statuses over each whole take. Adjacent interior pairs exclude both edges by 100 ms. No handoff timestamps or causal latency.",
                results=results)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("lab",type=Path)
    parser.add_argument("--init",action="store_true")
    args=parser.parse_args()
    obj=compute(args.lab)
    name="events/steady.jsonl"
    data=jstr(obj)+"\n"
    if args.init:
        with reserve(source=len(data.encode())) as writer:
            require(not (HERE/name).exists(),"Use the default check for a historic observation")
            writer.write("source",name,data)
    require(jsonfile(HERE/name)==obj,"Recomputed event differs")
    print("D092I verified",sha(data.encode()),len(obj["results"]),"intervals")
