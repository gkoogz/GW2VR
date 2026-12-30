"""Check the source-view comparison or time an early neutral render.

This compares inputs on the exact same captured packet. No correspondences
are inferred between takes. End counters can stop with one check in flight.
"""
from argparse import ArgumentParser
from pathlib import Path
from MotionTiming import read


def analyze(rows):
    if not rows:
        raise ValueError("No samples")
    d=rows[-1]
    mode=d["refMode"]
    keys=[k for k in d if k.startswith("ref") and k[3:4].isupper() and k!="refMode"]
    if mode not in (1,2,3,4) or any(r["refMode"]!=mode or r["failed"] for r in rows):
        raise ValueError("Not one complete experiment")
    if any(b[k]<a[k] for a,b in zip(rows,rows[1:]) for k in keys):
        raise ValueError("Counter reset")
    w,h=d["w"],d["h"]
    if not w or not h or any(r["w"]!=w or r["h"]!=h for r in rows if r["refIssued"]):
        raise ValueError("Changed eye size")
    def get(k):
        v=d["ref"+k]
        if not (v>=0 and (type(v) is int or isinstance(v,float) and v.is_integer())):
            raise ValueError("Invalid count")
        return int(v)
    # A new event can come between recording neighboring fields. Only
    # analyze a closed file, and fail closed on an incoherent last row.
    order=[get(k) for k in ("Ready","Eligible","Started","Issued","Accepted")]
    if order!=sorted(order,reverse=True) or not order[-1]:
        raise ValueError("No consistent accepted reference")
    if get("Failed") or get("Errors"):
        raise ValueError("Reference or readback errors")
    out=dict(zip(("ready","eligible","started","issued","accepted"),order))
    out.update(ms=round(get("EarlyUs")/order[-2]/1000,3),
               leadMs=round(get("LeadUs")/order[-1]/1000,3))
    tested=get("Tested")
    if mode==2:
        if tested or not get("Reused") or get("Reused")>order[-1]:
            raise ValueError("Not a reuse experiment")
        out.update(reused=get("Reused"))
        return out
    if get("Reused") or tested!=order[-1]:
        raise ValueError("Incomplete proof")
    count=int(w*h)
    colors,depths,normals=(get(k) for k in ("Colors","Depths","Normals"))
    if (not depths or any(k%count for k in (depths,colors,normals)) or
        not ((tested-1)*count<=depths<=colors<=tested*count) or normals>depths):
        raise ValueError("Check dimensions or missing comparisons")
    errors=[get("Bad"+k) for k in ("Colors","Depths","Labels","Normals")]
    out.update(tested=tested,colors=colors,depths=depths,normals=normals,done=depths//count,
               badColors=errors[0],badDepths=errors[1],badLabels=errors[2],badNormals=errors[3])
    return out


if __name__=="__main__":
    parser=ArgumentParser(description=__doc__)
    parser.add_argument("takes",nargs="+",type=Path)
    failed=False
    for file in parser.parse_args().takes:
        result=analyze(read(file))
        print(file.stem,*(f"{k}={v}" for k,v in result.items()))
        failed |= any(k.startswith("bad") and v for k,v in result.items())
    if failed:
        raise SystemExit("Different input pixels")
