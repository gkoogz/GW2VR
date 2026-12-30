"""Exercise the 20-draw QueueOpenings receipts entirely in memory."""
import hashlib
import json
import math
import unittest

import QueueOpenings as queue


# Keep the fixture independent of the scorer's fields and policy constants.
COLUMNS = ("sweep index offset policy waits peak waitMs slipMs issueMs handMs gpuMs finishMs "
           "retiredMs pairMs elapsedMs holesMs reached open gapMs errorMs issued seen shiftW "
           "shiftH blocked released drain").split()
COLUMNS += [f"{ab}{i}" for i in range(12) for ab in "ab"] + [f"sent{i}" for i in range(12)]
EXTRA = ("thirdDraws thirdDue thirdIssued thirdHanded thirdSeen shiftT thirdError "
         "tA0 tB0 tA1 tB1").split()


def schedule(mixed):
    """Emit each offset once per policy, sweep and load in the producer's order."""
    for sweep in range(4):
        offsets = [(11*j+7*sweep) % 24 for j in range(24)]
        if not mixed:
            for mode in ("BSFWU" if sweep % 2 else "UWFSB"):
                for i in offsets:
                    yield sweep, i, mode, 0
            continue
        for i in offsets:
            first = (i+sweep//2) % 3
            modes = "FSBFSB"[first:first+3]
            for mode in (modes[::-1] if sweep % 2 else modes):
                for draws in ((8, 4) if (i+sweep) % 2 else (4, 8)):
                    yield sweep, i, mode, draws


def picture(sweep, i, mode, draws, case):
    """Twelve 1 ms groups surround a 0.25 ms opening. B normally opens a group earlier."""
    bound = mode == "B"
    earlier = (bound and case not in ("same", "slow-flush")) or (mode == "S" and case == "both")
    if bound and ((case == "one-load" and draws == 8) or (case == "few-wins" and i % 3 != 2)):
        earlier = False
    due = .45+i/3
    issued = due+.03
    issue = .06 + int(bound and case == "slow-flush")
    handed = issued+issue
    slot = math.ceil(issued+1.15)
    # In long-draw the GPU interval starts earlier but includes an extra
    # group of work. In slow-flush only the reported handoff moves.
    start = slot+.05-int(earlier)
    gap_at = slot-int(earlier and case != "long-draw")
    gpu = .25+int(bound and case == "long-draw")
    if bound and case == "late" and sweep == i == 0:
        gpu += 7.5
    end = start+gpu
    seen = end+.12
    world = []
    for g in range(12):
        t = .05+g+(.25 if g >= gap_at else 0)
        world.extend((t, t+1))
    if bound and case == "cost":
        world[-1] += .60
    ends = world[1::2]
    completed = lambda at: sum(t <= at for t in ends)
    values = [sweep, i, due, mode, 10 if bound else 0, 2 if bound else 0 if mode in "UF" else 12,
              ends[9]-.2 if bound else 0, issued-due, issue, start-handed, gpu, end-issued,
              seen-issued, world[-1]-world[0], world[-1], .25, completed(handed), completed(start),
              min(abs(start-t) for t in ends), 0, issued, seen, 2., 2.]
    values += [.05, ends[0], 0] if bound else [0, 0, 0]
    values += world
    values += ([.02, .04]+[t+.01 for t in ends[:10]] if bound else [.02+.002*k for k in range(12)])
    return values


def competitor(i, mode, draws, case):
    due = .45+i/3-.35
    issued = due+(.37 if mode == "B" and case == "third-slip" else .01)
    handed = issued+(.52 if mode == "B" and case == "late-handoff" else .02)
    start = issued+.06
    if mode == "B":
        if case == "starved":
            start += 13
        if case == "mean-loss":
            start += .26
        if case == "tail-loss" and i >= 22:
            start += .5
    mid = start+draws/4
    end = start+draws/2
    return [draws, due, issued, handed, end+.12, 2., 0, start, mid, mid, end]


def ledger(case="win", mixed=False):
    lines = ["priorities world 0x00000000 2 urgent 0x00000000 0x00000000 7",
             "calibration groups 12 draws 4 loops 4 pictureDraws 20 worldMs 12.000000"]
    if mixed:
        lines.append("mixed groups 2 draws 4 8 loops 4 leadMs 0.350000 priority "
                     "0x00000000 0x00000000 0 isolatedMs 2.000000 4.000000")
    lines.append(" ".join(COLUMNS+EXTRA if mixed else COLUMNS))
    for sweep, i, mode, draws in schedule(mixed):
        values = picture(sweep, i, mode, draws, case)
        if mixed:
            values += competitor(i, mode, draws, case)
        lines.append(" ".join(f"{x:.5f}" if isinstance(x, float) else str(x) for x in values))
    lines.append("complete 576 4608" if mixed else "complete 480 3456")
    return ("\n".join(lines)+"\n").encode("ascii")


def corrupt(data, mode, **changes):
    """Change a single chosen row without rebuilding the receipt."""
    lines = data.splitlines()
    start = 4 if lines[2].startswith(b"mixed ") else 3
    fields = lines[start-1].decode("ascii").split()
    for pos in range(start, len(lines)-1):
        row = lines[pos].split()
        if row[3] == mode.encode("ascii"):
            for k, v in changes.items():
                row[fields.index(k)] = str(v).encode("ascii")
            lines[pos] = b" ".join(row)
            return b"\n".join(lines)+b"\n"
    raise AssertionError("Missing fixture row")


class QueueReceiptTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.raw = ledger()
        cls.mixed = ledger(mixed=True)

    def test_exact_protocol_and_identity(self):
        for data, read, schema in ((self.raw, queue.analyze, "openings-1"),
                                   (self.mixed, queue.analyze_mixed, "openings-mixed-1")):
            with self.subTest(schema=schema):
                report = read(data)
                self.assertEqual(report["sha256"], hashlib.sha256(data).hexdigest())
                self.assertEqual(report["schema"], schema)
                self.assertAlmostEqual(report["deadlineMs"], 1000/90-3)
                json.dumps(report, allow_nan=False)
                for bad in (data[:-30], data+b"unexpected\n", data.replace(b"pictureDraws 20", b"pictureDraws 2"),
                            data.replace(b"world 0x00000000 2", b"world 0x00000000 0"),
                            data.replace(b"worldMs 12.", b"worldMs 32."),
                            data.replace(b"open gapMs", b"gapMs open")):
                    with self.assertRaises(ValueError):
                        read(bad)
        with self.assertRaises(ValueError):
            queue.analyze(self.mixed)
        with self.assertRaises(ValueError):
            queue.analyze_mixed(self.raw)
        self.assertEqual(queue.q(range(1, 25)), 23)
        self.assertEqual(queue.q(range(1, 97)), 92)

    def test_reject_inconsistent_worker_stamps(self):
        for bad in (dict(index=1), dict(policy="S"), dict(offset=.6), dict(handMs="inf"), dict(gpuMs=0),
                    dict(blocked=.01), dict(released=11), dict(waitMs=.01), dict(waits=11), dict(peak=3),
                    dict(sent0=.3), dict(b0=50), dict(pairMs=50), dict(holesMs=.1), dict(elapsedMs=12),
                    dict(open=12), dict(reached=12), dict(gapMs=9), dict(errorMs=.1), dict(shiftH=2.5),
                    dict(issued=3), dict(finishMs=3), dict(seen=3), dict(drain=-1), dict(drain=2)):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                queue.analyze(corrupt(self.raw, "B", **bad))

    def test_drain_requires_a_signal(self):
        for mode in "UF":
            with self.subTest(mode=mode), self.assertRaises(ValueError):
                queue.analyze(corrupt(self.raw, mode, drain=1))
        result = queue.analyze(corrupt(self.raw, "B", drain=1))
        self.assertEqual(result["details"]["B"]["drained"], 1)
        self.assertEqual(result["depth"]["decision"], "screen for mixed load")

    def test_reject_unmatched_competitor(self):
        for old, new in ((b"0 isolatedMs", b"1 isolatedMs"), (b"4.000000", b"2.000000"),
                         (b"leadMs 0.350000", b"leadMs 0.300000"), (b"4608\n", b"4596\n"),
                         (b"loops 4 lead", b"loops 5 lead"), (b"00000000 7\n", b"00000000 16\n")):
            with self.subTest(new=new), self.assertRaises(ValueError):
                queue.analyze_mixed(self.mixed.replace(old, new))
        for bad in (dict(shiftT=2.31), dict(thirdDraws=8), dict(thirdDue=.2), dict(thirdIssued=.03),
                    dict(thirdSeen=.3), dict(thirdError=.2), dict(tA1=.7), dict(thirdHanded=3),
                    dict(peak=.5), dict(policy="B"), dict(drain=1)):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                queue.analyze_mixed(corrupt(self.mixed, "F", **bad))

    def test_reject_nonphysical_two_device_input(self):
        # The native CLI caps the loop count even outside mixed mode.
        with self.subTest(loops=301), self.assertRaises(ValueError):
            queue.decode(self.raw.replace(b"loops 4 ", b"loops 301 "))
        for bad in (dict(waits=.25), dict(peak=1.5), dict(peak=1), dict(waitMs=11),
                    dict(sent2=.1), dict(released=.1)):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                queue.decode(corrupt(self.raw, "B", **bad))
        for bad in (dict(waits=.25), dict(peak=1.5), dict(waitMs=11), dict(sent2=.1)):
            with self.subTest(mixed=bad), self.assertRaises(ValueError):
                queue.decode(corrupt(self.mixed, "B", **bad), mixed=True)

    def test_redundant_sums_alone_do_not_validate_the_picture_clock(self):
        # The first U picture is due at .45 and normally issues at .48,
        # hands off at .54, starts at 2.05, ends at 2.30 and retires at 2.42.
        for bad in (dict(issued=.44, slipMs=-.01, issueMs=.10, finishMs=1.86, retiredMs=1.98),
                    dict(issueMs=-.01, handMs=1.58),
                    dict(issueMs=2.1, handMs=-.53, reached=2),
                    dict(seen=151, retiredMs=150.52)):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                queue.decode(corrupt(self.raw, "U", **bad))
        # GPU start can precede the CPU's return from Flush. Keep a
        # consistent negative handMs when issued <= handed <= seen.
        raw = corrupt(self.raw, "U", issueMs=1.60, handMs=-.03, reached=2)
        self.assertAlmostEqual(queue.decode(raw)[3][0]["handMs"], -.03)


class QueueDecisionTests(unittest.TestCase):
    def test_only_a_real_finish_gain_advances(self):
        for case, gain in (("same", 0), ("slow-flush", 0), ("long-draw", 0), ("win", 1)):
            with self.subTest(case=case):
                result = queue.analyze(ledger(case))
                trial = result["depth"]
                self.assertEqual(result["details"]["B"]["count"], 96)
                self.assertEqual(result["details"]["B"]["early"], 96)
                for hand, due in zip(trial["p95HandGainMs"], trial["p95DueGainMs"], strict=True):
                    self.assertAlmostEqual(hand, int(case != "same"))
                    self.assertAlmostEqual(due, gain)
                self.assertEqual(trial["matchedEarlyWins"], 96*gain)
                self.assertEqual(trial["decision"], "screen for mixed load" if gain else "hold")

    def test_cost_late_and_breadth_vetoes(self):
        for case in ("cost", "late", "few-wins"):
            with self.subTest(case=case):
                result = queue.analyze(ledger(case))
                trial = result["depth"]
                self.assertEqual(trial["decision"], "hold")
                self.assertEqual(result["details"]["B"]["late"], int(case == "late"))
                self.assertEqual(trial["adverse"], case != "few-wins")
                self.assertEqual(trial["signal"], case != "few-wins")
                self.assertEqual(trial["matchedEarlyWins"], 32 if case == "few-wins" else 95 if case == "late" else 96)
                self.assertGreater(min(trial["p95DueGainMs"]), trial["repeatFloorMs"])

    def test_exposure_and_wins_at_cutoffs(self):
        # Isolate the scorer's cutoffs *after* the protocol check.
        rows = queue.decode(ledger())[3]
        for field, value, n, key, failure in (
                ("during", False, 16, "covered", "unexposed"),
                ("boundBefore", False, 24, "engaged", "unexposed"),
                ("slipMs", .36, 4, "lowSlip", "unexposed"),
                ("early", False, 48, "signal", "hold")):
            for count in (n, n+1):
                with self.subTest(field=field, count=count):
                    data = [r.copy() for r in rows]
                    for row in [r for r in data if r["policy"] == "B"][:count]:
                        row[field] = value
                    trial = queue.score(data, "UWFSB")[1]("S", "B")
                    self.assertEqual(trial[key], count == n)
                    self.assertEqual(trial["decision"], "screen for mixed load" if count == n else failure)

    def test_no_rescue_by_pooling_a_losing_sweep(self):
        rows = queue.decode(ledger())[3]
        for r in rows:
            if r["policy"] == "B" and r["sweep"] == 3:
                r["fromDueMs"] += 1.10
        trial = queue.score(rows, "UWFSB")[1]("S", "B")
        self.assertEqual(trial["matchedEarlyWins"], 72)
        self.assertLess(trial["p95DueGainMs"][3], 0)
        self.assertAlmostEqual(trial["repeatFloorMs"], 1.10)
        self.assertEqual(trial["decision"], "hold")

    def test_mixed_requires_both_loads_and_independent_depth_evidence(self):
        follow = "screen for shaped load"
        for case, bounded, signal, depth in (("win", follow, "hold", True), ("same", "hold", "hold", False),
                                             ("one-load", "hold", "hold", False), ("both", follow, follow, False)):
            with self.subTest(case=case):
                result = queue.analyze_mixed(ledger(case, True))
                self.assertEqual(result["decision"], dict(addSignal=signal, bounded=bounded))
                self.assertEqual(result["depthReplicated"], depth)
                if case == "one-load":
                    self.assertEqual(result["loads"]["2x4"]["bounded"]["decision"], "pass")
                    self.assertEqual(result["loads"]["2x8"]["bounded"]["decision"], "hold")

    def test_competitor_must_be_exposed_and_protected(self):
        for case, field in (("third-slip", "thirdLowSlip"), ("late-handoff", "thirdQueued"),
                            ("starved", "thirdProgressObserved"), ("mean-loss", "thirdOrTotalAdverse"),
                            ("tail-loss", "thirdOrTotalAdverse")):
            with self.subTest(case=case):
                result = queue.analyze_mixed(ledger(case, True))
                adverse = case.endswith("-loss")
                self.assertEqual(result["decision"]["bounded"], "hold" if adverse else "unexposed")
                for load in result["loads"].values():
                    trial = load["bounded"]
                    self.assertEqual(trial[field], adverse)
                    self.assertTrue(trial["signal"])
                    if adverse:
                        self.assertAlmostEqual(trial["maxMeanLossMs"], .25)
                        self.assertEqual(trial["thirdDueLossMs"] > .25, case == "mean-loss")
                        self.assertEqual(trial["thirdDueTailLossMs"] > .30, case == "tail-loss")


if __name__ == "__main__":
    unittest.main()
