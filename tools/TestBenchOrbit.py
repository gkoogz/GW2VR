"""Offline evidence tests for the optional simulator clock. No real input."""
from copy import deepcopy
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from BenchOrbit import bracket, cadence, gates, parse, observations, review, steady, Attempt
from BenchLab import sha
from BenchPlan import design, validate, MIB
from BenchRun import progress


def trial(**kwargs):
    args = dict(views=["frame:90:100"], strict=True, repeat=True, glance=True)
    return design(1043, "desktop22", **dict(args, **kwargs))


def table(body, n=1):
    return f"orbit-clock-v1 1 1000000000\n{body}\nend {n} 0\n".encode("ascii")


def picture(t):
    return dict(s=t/1000,submit=float(t),scene=t//30+1,sdBegan=t-31)


def interval():
    return [picture(t) for t in range(7000,27000,10)]


class Orbit(unittest.TestCase):
    def test_pair(self):
        for reverse,order in ((False,"ABBA"), (True,"BAAB")):
            plan=trial(reverse=reverse)
            validate(plan)
            self.assertEqual("".join(t["arm"] for t in plan["takes"]),order)
            self.assertEqual(plan["maxBytes"],164*MIB)
            for i,arm in enumerate(order,1):
                self.assertIn(f"orbitclock-{i:02}",plan["markers"])
                self.assertEqual(f"pace22-{i:02}" in plan["markers"],arm=="B")
            for marker in ("orbitclock-01",f"pace22-{order.index('B')+1:02}"):
                broken=deepcopy(plan)
                broken["markers"].remove(marker)
                with self.assertRaises(ValueError):
                    validate(broken)
        for bad in (dict(views=["frame:90:60"]),dict(views=["compact:90:100"]),dict(views=["frame:80:100"]),
                    dict(orbit=True),dict(strict=False),dict(repeat=False),dict(glance=False),dict(player=True)):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                trial(**bad)

    def test_parser(self):
        raw = table("1 10 11 20 21 22 30 1 0 1")
        self.assertEqual(parse(raw, 1)[0].retries,1)
        with self.assertRaises(ValueError):
            parse(raw,2)
        for bad in (b"", raw[:-1], raw+b"\x00",raw.replace(b"end 1 0",b"end 1 1"),raw.replace(b"1000000000",b"0"),
                    raw+b"\n",raw+b"x"*65536,raw.replace(b"22",b"nan"),
                    table("1 10 11 20 21 22 30 1 0 1\n2 25 31 32 33 34 35 0 0 1",2)):
            with self.assertRaises(ValueError):
                parse(bad,1)
        for i,bad in ((0,2),(1,0),(2,9),(3,23),(4,19),(5,0),(6,19),(7,3),(8,32),(9,0),(9,2),(9,11),(9,12)):
            values=[1,10,11,20,21,22,30,1,0,1];values[i]=bad
            with self.subTest(i=i,bad=bad),self.assertRaises(ValueError):
                parse(table(" ".join(map(str,values))),1)

    def test_joins(self):
        with TemporaryDirectory() as root:
            p=Path(root)
            pace=p/"pace-01.tsv"
            timing=p/"orbitclock-01.tsv"
            pace.write_text("s submit projected stage geometry thread scene source pair pairAge sceneAge fresh failed w h sdBegan\n"+
                            "".join(f"{r['s']} {r['submit']} 1 1 1 1 {r['scene']} 1 1 2 20 1 0 16 16 {r['sdBegan']}\n"
                                    for r in map(picture,range(0,30000,10))),"ascii")
            timing.write_bytes(table("1 9010000000 9011000000 9020000000 9021000000 9022000000 9043000000 0 0 1"))
            cp=p/"copytime-01.tsv"
            cp.write_text("eye issued limit start end twice seen\n"+
                          "".join(f"0 {t} 0 {t} {t+1} 0 {t+2}\n" for t in range(0,30000,10))+
                          "# dropped 0\n","ascii")
            meta=dict(sha256=sha(pace),timing=dict(jobsSha256=sha(cp),desktopLimit=0))
            result=review(p,1,meta)
            self.assertEqual(result["signals"][0]["offerToSignal"],[21,22])
            self.assertEqual(result["steady"]["holdsOver83"],0)
            with self.assertRaises(ValueError):
                review(p,1,dict(sha256="a"*64))
            timing.write_bytes(table("1 82000000000 82000000001 82000000002 82000000003 82000000004 82000000005 1 0 1"))
            with self.assertRaises(ValueError):
                review(p,1,meta)

    def test_pressure_and_missing(self):
        def issue(ms,setting):
            job=[dict(issued=t,eye=0,limit=setting) for t in range(7000,27000,ms)]
            return cadence(interval(),job,setting)["observed"]
        self.assertTrue(issue(22,22) and issue(10,0))
        self.assertFalse(issue(10,22) or issue(22,0) or issue(55,22))
        self.assertEqual(bracket(16,[(66,66)]*14),"LATE")
        self.assertEqual(bracket(16,[(22,22)]*14),"ON TIME")
        self.assertEqual(bracket(24,[(22,22)]*12),"UNRESOLVED")
        self.assertEqual(bracket(24,[(66,66)]*12),"UNRESOLVED")
        self.assertEqual(bracket(16,[(22,24)]*16),"UNRESOLVED")

    def test_partial(self):
        data=interval()
        for r in data:
            if r["s"]>25.86:
                r["scene"]=25860//30+1
        s=steady(data)
        self.assertEqual((s["holdsOver83"],s["lastPartialOver83"]),(1,True))
        with self.assertRaises(ValueError):
            steady(data[:-201])
        rows=parse(table("1 7990000000 7991000000 0 0 0 8000000000 0 0 3\n"
                         "2 9000000000 9001000000 0 0 0 9001000000 0 0 2\n"
                         "3 25950000000 25951000000 25960000000 25962000000 25963000000 26010000000 0 0 1",3),1)
        result=observations(rows,data)
        self.assertEqual((result["inWindow"],result["crossedLeft"],result["crossedRight"]),(2,1,1))
        self.assertEqual(result["signals"],[])
        self.assertEqual(result["outcomes"],{"refused":1,"signal":1})

    def test_bounds(self):
        def sample(ms, flags=0, n=6, period=22):
            data=interval()
            values=[]
            for i in range(n):
                t=(9000+500*i)*1000000
                values.append(Attempt(i+1,t,t,t,t,t,t+ms*1000000,0,flags,1))
            return dict(observations(values,data),steady=steady(data),cadence=dict(period=period,observed=True))
        group=[dict(arm=a,orbitTiming=sample(22,period=0 if a=="A" else 22)) for a in "ABBA"]
        self.assertEqual(gates(group)["timing"]["B"]["observation"],"ON TIME")
        group[1]["orbitTiming"]["cadence"]["observed"]=False
        self.assertEqual(gates(group)["holdGate"],"UNRESOLVED")
        group[1]["orbitTiming"]=sample(22,flags=16)
        self.assertEqual(gates(group)["timing"]["B"]["observation"],"INSUFFICIENT")
        for ms,flags,n,status in [(44,0,6,"UNRESOLVED"), (44,0,7,"LATE"), (22,1,6,"INSUFFICIENT"),(22,8,6,"INSUFFICIENT"),(22,0,5,"INSUFFICIENT")]:
            group[1]["orbitTiming"]=sample(ms,flags,n)
            self.assertEqual(gates(group)["timing"]["B"]["observation"],status)
        group[1]["orbitTiming"]=sample(22)
        group[1]["orbitTiming"]["inWindow"]+=12
        self.assertEqual(gates(group)["timing"]["B"]["observation"],"UNRESOLVED")
        group[1]["orbitTiming"]["steady"]["holdsOver83"]=4
        self.assertEqual(gates(group)["holdGate"],"REJECT")
        group[0]["orbitTiming"]["steady"]["holdsOver83"]=4
        self.assertEqual(gates(group)["holdGate"],"UNRESOLVED")
        with self.assertRaises(ValueError):
            gates(group[1:])

    def test_next_needs_closed_sidecar(self):
        setup=trial()
        suffix=b"VR capture stopped. Shaders 1, markers 1, eligible 1, errors 0, captures 23, failed 0."
        with TemporaryDirectory() as root,patch("BenchRun.starts",return_value=[1]):
            place=Path(root)
            args=place,dict(trial=setup,requestedMap=1043),suffix
            for name in ("run-7.claimed","pace-01.tsv","copytime-01.tsv"):
                (place/name).write_text("1","ascii")
            self.assertEqual(progress(*args),("finishing",1))
            clock=place/"orbitclock-01.tsv"
            clock.write_bytes(b"broken")
            with self.assertRaises(ValueError):
                progress(*args)
            clock.write_bytes(table("1 10 11 20 21 22 30 1 0 1"))
            self.assertEqual(progress(*args),("next",1))


if __name__ == "__main__":
    unittest.main()
