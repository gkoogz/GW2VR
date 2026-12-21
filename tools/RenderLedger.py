"""Read local world-v1 journals. Python 3.10+, standard library only.

    python tools/RenderLedger.py D:/.../world --out D:/.../report

Only complete windows enter the database. Repeated reads, even of copied or
overlapping journals, do not add duplicate windows. The database is optional.
A family is not a named skill, item, particle, or guarantee of visible pixels.
"""
from __future__ import annotations
import argparse
import collections
import csv
import json
from pathlib import Path
import sqlite3
import sys

WINDOW="first_ms last_ms frames stereo armed longest_gap desktop incomplete no_marker no_end dropped overflow inspected rejected commands pulsed".split()
FAMILY="vs ps state first_ms last_ms frames sampled_frames staged_frames calls peak armed_calls between_calls runs brief blind unstaged rescued spikes".split()
ROUTES="between late disabled state_reject primitive shader layout streams ceiling allocation learning mesh overlay surface position pulse".split()
MILESTONES="resolved material prepared left_eye right_eye both".split()
ASSOCIATIONS="tagged changed missing severe too_bright central_error".split()
FIELDS=FAMILY+ROUTES+MILESTONES+ASSOCIATIONS
ADMITTED=ROUTES[ROUTES.index("mesh"):]
KEYS="vs ps state".split()
CATALOG=KEYS+"frames calls peak runs brief spikes".split()
TRAIT_FIELDS="program pixel bytes flags inputs outputs constants samplers resources cubes samples loads position_mask scales".split()
TRAIT_FLAGS="disassembled reflected screen_position writes_depth discards vertex_id instance_id special_texture indirect side_effect control_flow unclassified_slot unavailable".split()
VIEWS=("surface","desktop","native_left","native_right","final_left","final_right","composite",
       "field_left","field_right","prior_left","prior_right","hidden_left","hidden_right")
COLUMNS={
    "surface":"grid changed strong prepared positional unplaced strong_prepared strong_positional strong_unplaced against_sky refracted",
    "composite":"grid expected predicted overlap lost added severe under over union_error bright lost_bright",
    "shared":"grid sky edges outside projected occluded gap empty matched center center_gap color_error above_19 above_51 center_above_51 center_dark",
    "field":"grid inside_5m inside_100m center center_5m center_100m empty center_empty outside_empty center_outside_empty visible outside_visible center_outside_visible matched nearer farther",
    "prior":"grid available outside_source in_eye corroborated occluded center matched gap empty center_gap center_empty",
    "hidden":"grid available inside_source source_hidden in_eye corroborated occluded matched gap empty center center_gap center_empty close_blocker close_gap",
}
def columns(label):
    return COLUMNS.get(label.split("_")[0],COLUMNS["shared"]).split()

def spatial(values):
    if len(values)!=23 or values[6]>=len(VIEWS) or values[7]!=128*72:
        raise ValueError("invalid measurement grid")
    label=VIEWS[values[6]]
    r=dict(zip("elapsed_ms packet age_ms yaw_deg pitch_deg distance_cm".split(),values[:6]))
    r["stage"]=label
    if label.startswith("hidden"):
        elevation=values[-1]
        if not 0<=elevation<=181:
            raise ValueError("invalid camera elevation")
        r["camera_elevation_deg"]=elevation-91 if elevation else None
        if values[12]!=sum(values[13:16]) or values[16]>values[15] or values[21]>values[20]:
            raise ValueError("inconsistent hidden counts")
    return {**r,**dict(zip(columns(label),values[7:]))}

def summarize(samples):
    def frac(a,b):
        return round(a/b,6) if b else None
    result={}
    for stage in VIEWS:
        frames=[s for s in samples if s["stage"]==stage]
        if not frames: continue
        counts={k:sum(s[k] for s in frames) for k in columns(stage)}
        extra={"samples":len(frames),"max_age_ms":max(s["age_ms"] for s in frames)}
        if stage=="surface":
            extra["unplaced_fraction"]=frac(counts["unplaced"],counts["changed"])
        elif stage.startswith("field"):
            extra.update(inside_5m_fraction=frac(counts["inside_5m"],counts["grid"]),
                         inside_100m_fraction=frac(counts["inside_100m"],counts["grid"]),
                         center_5m_fraction=frac(counts["center_5m"],counts["center"]),
                         center_100m_fraction=frac(counts["center_100m"],counts["center"]),
                         outside_geometry_fraction=frac(counts["outside_visible"],counts["visible"]))
        elif stage=="composite":
            extra.update(miss_fraction=frac(counts["lost"],counts["expected"]),
                missed_bright_fraction=frac(counts["lost_bright"],counts["bright"]),
                mean_error_0_255=frac(counts["union_error"],counts["expected"]+counts["added"]))
        else:
            extra.update(gap_fraction=frac(counts["gap"],counts["matched"]+counts["gap"]),
                         center_gap_fraction=frac(counts["center_gap"],counts["center"]))
            if stage.startswith("final"):
                extra.update(mean_error_0_255=frac(counts["color_error"],counts["matched"]),
                             error_above_51_fraction=frac(counts["above_51"],counts["matched"]))
            if stage.startswith("hidden"):
                extra.update(close_gap_fraction=frac(counts["close_gap"],counts["close_blocker"]))
                for name,lo,hi in (("up",16,90),("level",-15,15),("down",-90,-16)):
                    group=[s for s in frames if s["camera_elevation_deg"] is not None and
                           lo<=s["camera_elevation_deg"]<=hi]
                    gaps=sum(s["gap"] for s in group)
                    measured=gaps+sum(s["matched"] for s in group)
                    extra[name]=dict(samples=len(group),measured=measured,gaps=gaps,
                                     empty=sum(s["empty"] for s in group),gap_fraction=frac(gaps,measured))
        result[stage]={**extra,**counts}
    return result
def describe(s):
    return dict(
        method=("indexed" if s&1 else "direct")+(" instanced" if s&2 else ""),
        primitive_type={4:"list",5:"strip"}.get((s>>2)&63,str((s>>2)&63)),
        depth="write" if s&256 and s&512 else "test" if s&256 else "off",
        stencil=bool(s&1024),comparison=(s>>11)&15,
        blend=f'{(s>>16)&31}/{(s>>21)&31}/{(s>>26)&7}' if s&32768 else "off",
        period="after surface" if s&(1<<29) else "world",
        no_pixel_program=bool(s&(1<<30)),masked=bool(s&(1<<31)))
def numbers(values):
    result=[int(v) for v in values]
    if any(v<0 or v>2**64-1 for v in result):
        raise ValueError("counter out of range")
    return result

MODES=("unclassified","still","moving","hold","hold_moving","turn","turn_moving","manual",
       "focus_or_text","panel","world_wait","pose_wait","modifier","resuming")
ANGLE_BINS=(10,20,30,40,50,60,70,80,90,100,120,150,200,300,450,600,900,1800)
AGE_BINS=(16,25,33,50,67,83,100,133,166,200,250,333,500,1000,60000)
MAXIMA=("max_age","max_angle","longest")
PAIR_FIELDS=("pairs","new_source","age","angle","near","far","center","below95","below50",
             *MAXIMA,*(f"deg_{i}" for i in ANGLE_BINS),*(f"ms_{i}" for i in AGE_BINS))

def pair_row(values):
    if len(values)!=len(PAIR_FIELDS)+1 or values[0]>=len(MODES):
        raise ValueError("pair layout")
    d=dict(zip(PAIR_FIELDS,values[1:]))
    count=d["pairs"]
    if (not count or count>4096 or d["new_source"]>count or not d["below50"]<=d["below95"]<=count
            or d["max_age"]>60000 or d["max_angle"]>1800 or d["age"]>count*d["max_age"]
            or d["angle"]>count*d["max_angle"] or max(d[k] for k in ("near","far","center"))>count*1000
            or sum(d[f"deg_{v}"] for v in ANGLE_BINS)!=count
            or sum(d[f"ms_{v}"] for v in AGE_BINS)!=count):
        raise ValueError("unbalanced pair counters")
    return MODES[values[0]],d

def summarize_pairs(chunks):
    # Use histogram bounds. Adding already-computed quantiles across windows
    # would give the wrong answer when the frame rate changes.
    stats={}
    for block in chunks:
        for mode,row in block.items():
            for key in ("all",mode):
                totals=stats.setdefault(key,collections.Counter())
                for k,v in row.items():
                    totals[k]=max(v,totals[k]) if k in MAXIMA else totals[k]+v
    def bound(s,prefix,limits,p):
        running=0
        for v in limits:
            running+=s[f"{prefix}_{v}"]
            if running*100>=p*s["pairs"]: return v
        raise ValueError("incomplete histogram")
    result={}
    for key,s in stats.items():
        n=s["pairs"]
        result[key]=dict(pairs=n,new_source=s["new_source"],mean_age_ms=round(s["age"]/n,2),
            p95_age_upper_ms=bound(s,"ms",AGE_BINS,95),max_age_ms=s["max_age"],
            mean_angle_deg=round(s["angle"]/(10*n),3),p95_angle_upper_deg=bound(s,"deg",ANGLE_BINS,95)/10,
            max_angle_deg=s["max_angle"]/10,over_10deg=sum(s[f"deg_{i}"] for i in ANGLE_BINS if i>100),
            over_20deg=sum(s[f"deg_{i}"] for i in ANGLE_BINS if i>200),
            mean_inside_5m=round(s["near"]/(1000*n),5),mean_inside_100m=round(s["far"]/(1000*n),5),
            mean_center_20m=round(s["center"]/(1000*n),5),below_95pct=s["below95"],below_50pct=s["below50"],
            longest_below_95pct_ending_here_ms=s["longest"])
    return result

def windows(path,errors):
    block=None
    with path.open("rb") as stream:
        for line in stream:
            try:
                if len(line)>4096: raise ValueError("line length")
                row=line.decode("ascii").strip().split("\t")
                if not row[0]: continue
                if row[0]=="W":
                    if block: errors["incomplete"]+=1
                    if row[1]!="1" or len(row)!=4+len(WINDOW): raise ValueError("format")
                    session,part=numbers(row[2:4])
                    if session>=2**63 or part>2**31: raise ValueError("id")
                    block={"session":session,"part":part,
                           "window":dict(zip(WINDOW,numbers(row[4:]))),"rows":[],"samples":[],"lost":[]}
                    continue
                if not block: continue
                if row[0]=="D":
                    if len(row)==1+len(FIELDS)-len(ASSOCIATIONS):
                        row+=["0"]*len(ASSOCIATIONS)  # early journals did not attach source labels
                    if len(row)!=1+len(FIELDS) or len(block["rows"])>=4096: raise ValueError("draw")
                    vs,ps=(int(s,16) for s in row[1:3])
                    if min(vs,ps)<0 or max(vs,ps)>=2**64: raise ValueError("program")
                    r=dict(zip(FIELDS,[f"{vs:016x}",f"{ps:016x}",*numbers(row[3:])]))
                    if (sum(r[k] for k in ROUTES)!=r["calls"] or r["state"]>=2**32 or
                        r["calls"]!=r["armed_calls"]+r["between_calls"]):
                        raise ValueError("unbalanced ledger")
                    block["rows"].append(r)
                elif row[0]=="C":
                    if len(row)!=1+len(CATALOG) or len(block.get("catalog",[]))>=4096:
                        raise ValueError("desktop")
                    vs,ps=(int(s,16) for s in row[1:3])
                    if min(vs,ps)<0 or max(vs,ps)>=2**64: raise ValueError("program")
                    r=dict(zip(CATALOG,[f"{vs:016x}",f"{ps:016x}",*numbers(row[3:])]))
                    if (r["state"]>=2**32 or r["frames"]>block["window"]["desktop"]
                            or r["calls"]<max(r["frames"],r["peak"]) or r["runs"]<r["brief"]):
                        raise ValueError("desktop counts")
                    block.setdefault("catalog",[]).append(r)
                elif row[0]=="A":
                    if len(row)!=1+len(TRAIT_FIELDS) or len(block.get("traits",[]))>=8192:
                        raise ValueError("program interface")
                    h=int(row[1],16)
                    vals=numbers(row[2:])
                    r=dict(zip(TRAIT_FIELDS,[f"{h:016x}",*vals]))
                    if (not 0<h<2**64 or max(vals)>=2**32 or r["pixel"]>1 or not 0<r["bytes"]<=2**20
                            or r["flags"]>=1<<len(TRAIT_FLAGS) or r["position_mask"]>15 or r["scales"]>8
                            or r["cubes"] & ~r["resources"]):
                        raise ValueError("invalid interface")
                    block.setdefault("traits",[]).append(r)
                elif row[0]=="Q":
                    if "lost_programs" in block or len(row)!=2: raise ValueError("lost programs")
                    block["lost_programs"]=numbers(row[1:])[0]
                elif row[0]=="S":
                    if len(block["samples"])>=256: raise ValueError("too many measurement rows")
                    block["samples"].append(spatial(numbers(row[1:])))
                elif row[0]=="X":
                    if block["lost"] or len(row)!=2: raise ValueError("missing measurement count")
                    block["lost"]=numbers(row[1:])
                elif row[0]=="P":
                    mode,data=pair_row(numbers(row[1:]))
                    if mode in block.setdefault("pairs",{}): raise ValueError("duplicate activity")
                    block["pairs"][mode]=data
                elif row[0]=="Y":
                    if "lost_pairs" in block or len(row)!=2: raise ValueError("lost pairs")
                    block["lost_pairs"]=numbers(row[1:])[0]
                elif row[0]=="E":
                    size=(len(block["rows"])+len(block["samples"])+len(block["lost"])+
                          len(block.get("pairs",{}))+int("lost_pairs" in block)+len(block.get("catalog",[]))+
                          len(block.get("traits",[]))+int("lost_programs" in block))
                    if numbers(row[1:])!=[session,part,size]: raise ValueError("end")
                    yield block
                    block=None
                else: raise ValueError("unexpected")
            except (ValueError,UnicodeError,IndexError):
                errors["invalid"]+=1; block=None
    if block: errors["incomplete"]+=1

def rank(r):
    n=r["calls"]
    admitted=sum(r[k] for k in ADMITTED)
    r.update(describe(r["state"]))
    r["admitted"]=admitted
    r["missing_at_capture"]=max(0,r["armed_calls"]-admitted+r["pulse"])
    r["one_eye"]=max(0,r["left_eye"]+r["right_eye"]-2*r["both"])
    r["unknown"]=int(r["vs"],16)==0 or int(r["ps"],16)==0
    # Distinct counters can land in neighboring windows. Report counts, never
    # infer a pixel failure from a zero denominator or sparse observations.
    r["priority"]="inspect"
    if r["masked"] or r["no_pixel_program"]: r["priority"]="no color"
    elif r["period"]=="after surface": r["priority"]="late"
    elif r["depth"]=="off": r["priority"]="screen or untested"
    elif r["unstaged"]: r["priority"]="brief miss"
    elif r["one_eye"]: r["priority"]="eye mismatch"
    elif r["missing_at_capture"]: r["priority"]=max(ROUTES[2:ROUTES.index("mesh")],key=r.get)
    elif r["position"]: r["priority"]="source depth only"
    elif admitted>r["resolved"]: r["priority"]="readback"
    elif r["resolved"]>r["material"]: r["priority"]="material"
    elif r["material"]>r["prepared"]: r["priority"]="private build"
    elif r["prepared"]>r["both"]: r["priority"]="display"
    elif r["tagged"]>=16 and r["severe"]>=4 and r["severe"]*10>=r["tagged"]:
        r["priority"]="compare overlap"
    elif n and r["both"]: r["priority"]="verify pixels"
    r["severe_fraction"]=round(r["severe"]/r["tagged"],6) if r["tagged"] else None
    return r

def scan(paths,db):
    errors=collections.Counter()
    db.execute("CREATE TABLE IF NOT EXISTS blocks(session INTEGER, part INTEGER, counts TEXT NOT NULL, PRIMARY KEY(session,part)) WITHOUT ROWID")
    added=0
    for path in paths:
        if path.stat().st_size>(16<<20): raise ValueError(f"oversize journal {path}")
        with db:
            for b in windows(path,errors):
                text=json.dumps(b,separators=(",",":"))
                slot=b["session"],b["part"]
                inserted=db.execute("INSERT OR IGNORE INTO blocks VALUES(?,?,?)",(*slot,text)).rowcount
                added+=inserted
                if not inserted:
                    prior=db.execute("SELECT counts FROM blocks WHERE session=? AND part=?",slot).fetchone()[0]
                    if prior!=text: errors["conflicting_windows"]+=1
    totals=collections.Counter()
    families={}
    serials={}
    frames,samples=[],[]
    pair_counts=[]
    for session,part,raw in db.execute("SELECT * FROM blocks ORDER BY session,part"):
        b=json.loads(raw)
        w=b["window"]
        if part!=serials.get(session,0)+1: errors["missing_windows"]+=max(0,part-serials.get(session,0)-1)
        serials[session]=part
        frames.append({"session":session,"part":part,**w})
        samples.extend({"session":session,"part":part,**s} for s in b.get("samples",[]))
        if b.get("lost"): errors["lost_probes"]+=sum(b["lost"])
        if b.get("lost_pairs"): errors["lost_pairs"]+=b["lost_pairs"]
        if b.get("lost_programs"): errors["lost_programs"]+=b["lost_programs"]
        if b.get("pairs"):
            pair_counts.append(b["pairs"])
            frames[-1].update(summarize_pairs([b["pairs"]])["all"])
        for k,v in w.items():
            if k=="longest_gap": totals[k]=max(totals[k],v)
            elif k not in ("first_ms","last_ms"): totals[k]+=v
        for r in b["rows"]:
            key=tuple(r[k] for k in KEYS)
            s=families.setdefault(key,{k:r[k] if k in KEYS else 0 for k in FIELDS})
            for k in FIELDS[3:]:
                if k=="peak": s[k]=max(s[k],r[k])
                elif k not in ("first_ms","last_ms"): s[k]+=r.get(k,0)
    for s in families.values():
        del s["first_ms"],s["last_ms"]
    groups=sorted(map(rank,families.values()),key=lambda r:(
        r["priority"] in ("no color","screen or untested","late","verify pixels"),
        -r["central_error"],-r["severe"],-r["unstaged"],-r["missing_at_capture"],-r["position"],-r["calls"]))
    world=[r for r in groups if r["depth"]!="off" and r["period"]=="world" and not r["masked"] and not r["no_pixel_program"]]
    summary={"windows":len(frames),"sessions":len(serials),"new_windows":added,"journal_issues":dict(errors),
        "frames":dict(totals),"families":len(groups),"world_families":len(world),
        "depth_tested_world":{k:sum(r[k] for r in world) for k in ("calls","armed_calls","between_calls","brief","blind","unstaged","rescued","spikes",*ROUTES,*MILESTONES)}}
    summary["spatial"]=summarize(samples)
    summary["camera"]=summarize_pairs(pair_counts)
    summary["nearest_surface_candidates"]={k:sum(r[k] for r in groups) for k in ASSOCIATIONS}
    return frames,groups,samples,summary

def desktop_catalog(db,groups):
    """Union the flat reference, then join exact, known shader+state keys.

    Sessions may contain different maps, camera directions and players. An
    unmatched family is a coverage gap, never evidence that a pixel is missing.
    """
    found={}
    for session,raw in db.execute("SELECT session,counts FROM blocks ORDER BY session,part"):
        for item in json.loads(raw).get("catalog",[]):
            key=tuple(item[k] for k in KEYS)
            r=found.setdefault(key,{k:item[k] if k in KEYS else 0 for k in CATALOG})
            for k in CATALOG[3:]:
                r[k]=max(r[k],item[k]) if k=="peak" else r[k]+item[k]
            if r.get("last_session")!=session:
                r["last_session"]=session
                r["sessions"]=r.get("sessions",0)+1
    vr={tuple(r[k] for k in KEYS):r for r in groups if not r["unknown"]}
    for key,r in found.items():
        r.update(describe(r["state"]))
        known=all(int(r[k],16) for k in ("vs","ps"))
        row=vr.get(key)
        r.update(identity_known=known,stereo_observed=bool(row and row["calls"]),
                 vr_commands=row["calls"] if row else None,
                 vr_both=row["both"] if row else None,
                 vr_priority=row["priority"] if row else None)
    return sorted(found.values(),key=lambda r:(r["masked"],r["period"]!="world",
                  r["depth"]=="off",r["stereo_observed"],-r["brief"],-r["calls"]))


def program_catalog(db,groups,catalog):
    """Summarize interfaces even when no world frame has arrived.

    A slot number alone cannot establish which image was bound, or whether
    the shader needs that sample in one particular frame.
    """
    seen={}
    for session,raw in db.execute("SELECT session,counts FROM blocks ORDER BY session,part"):
        for row in json.loads(raw).get("traits",[]):
            key=(row["program"],row["pixel"])
            data=seen.setdefault(key,dict(**row,created=0,sessions=0,desktop_calls=0,vr_calls=0,both_eyes=0,
                                          conflicting=False))
            data["created"]+=1
            if data.get("last_session")!=session:
                data.update(last_session=session,sessions=data["sessions"]+1)
            if any(data[k]!=row[k] for k in TRAIT_FIELDS):
                data["conflicting"]=True
    for source,label in ((groups,"vr_calls"),(catalog,"desktop_calls")):
        for row in source:
            for pixel,stage in enumerate(("vs","ps")):
                data=seen.get((row[stage],pixel))
                if data and not data["conflicting"]:
                    data[label]+=row["calls"]
                    data["both_eyes"]+=row.get("both",0)
    for r in seen.values():
        r["stage"]="PS" if r["pixel"] else "VS"
        r["features"]=" ".join(k for i,k in enumerate(TRAIT_FLAGS) if r["flags"] & (1<<i))
        r["texture_reads"]=" ".join(f"t{i}" for i in range(32) if (r["samples"]|r["loads"]) & (1<<i))
        r["matched_draw"]=bool(r["vr_calls"] or r["desktop_calls"])
        r["screen_candidate"]=bool(r["pixel"] and r["flags"]&4 and (r["samples"] or r["loads"]))
    return sorted(seen.values(),key=lambda r:(not r["matched_draw"],-r["vr_calls"],-r["desktop_calls"],r["program"]))


def write_csv(path,rows):
    with path.open("w",encoding="utf-8",newline="") as f:
        if rows:
            writer=csv.DictWriter(f,fieldnames=list(dict.fromkeys(k for r in rows for k in r)))
            writer.writeheader();writer.writerows(rows)
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("folders",type=Path,nargs="+")
    ap.add_argument("--out",required=True,type=Path)
    ap.add_argument("--archive",type=Path,help="Optional SQLite working history. Without this option only the bounded journal is summarized.")
    args=ap.parse_args()
    files=[p for d in args.folders for p in sorted(d.glob("world-v1-[0-7].tsv"))]
    if not files: ap.error("no world-v1 journals in the requested folders")
    db=sqlite3.connect(args.archive or ":memory:")
    try:
        frames,groups,samples,summary=scan(files,db)
        catalog=desktop_catalog(db,groups)
        programs=program_catalog(db,groups,catalog)
        summary["programs"]={
            "unique":len(programs),"created":sum(r["created"] for r in programs),
            "vertex":sum(not r["pixel"] for r in programs),"pixel":sum(r["pixel"] for r in programs),
            "matched_draws":sum(r["matched_draw"] for r in programs),
            "unknown_interface":sum(not r["flags"]&1 for r in programs),
            "conflicting":sum(r["conflicting"] for r in programs),
            "screen_candidates":sum(r["screen_candidate"] for r in programs)}
        summary["desktop_catalog"]={
            "families":len(catalog),"commands":sum(r["calls"] for r in catalog),
            "brief":sum(r["brief"] for r in catalog),
            "with_programs":sum(r["identity_known"] for r in catalog),
            "seen_during_vr":sum(r["stereo_observed"] for r in catalog),
            "issued_both":sum(bool(r["vr_both"]) for r in catalog)}
    finally:
        db.close()
    args.out.mkdir(parents=True,exist_ok=True)
    write_csv(args.out/"families.csv",groups)
    write_csv(args.out/"desktop.csv",catalog)
    write_csv(args.out/"programs.csv",programs)
    write_csv(args.out/"spatial.csv",samples)
    overlaps=sorted((r for r in groups if r["tagged"]),key=lambda r:(-r["central_error"],-r["severe"],-r["missing"]))
    write_csv(args.out/"overlap.csv",overlaps)
    write_csv(args.out/"windows.csv",frames)
    write_csv(args.out/"camera.csv",[{"activity":k,**d} for k,d in summary["camera"].items()])
    text=json.dumps(summary,indent=2)
    (args.out/"summary.json").write_text(text+"\n",encoding="utf-8")
    print(text)
    return 0 if frames else 2
if __name__=="__main__":
    sys.exit(main())
