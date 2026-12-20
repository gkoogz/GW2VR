import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

import FlightRecorder as flight


class Tests(unittest.TestCase):
    def setUp(self):
        root = TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.path = Path(root.name) / "test.jsonl"
        self.pages = [flight.encode({"seq": i, "kind": "reading", "ms": i*1000,
                                     "utc": str(i), "cpu_c": 60+i*.5}) for i in range(3)]

    def test_torn_page(self):
        for offset in (0, 1, 32, 256, 511, 512, 1024, 2048, 3072, 4095):
            self.path.write_bytes(b"".join(self.pages[:2])+self.pages[2][:offset])
            s = flight.summary(self.path)
            self.assertEqual(s["readings"], 2)
            self.assertEqual(s["metrics"]["cpu_c"]["last"], 60.5)
            self.assertFalse(s["closed"])
            self.assertEqual(len(s["bad_pages"]), int(offset != 0))

    def test_corruption_and_reordering(self):
        for damaged in [self.pages[1].replace(b"60.5", b"10.5"), self.pages[0], bytes(4096)]:
            self.path.write_bytes(self.pages[0]+damaged+self.pages[2])
            s = flight.summary(self.path)
            self.assertEqual(s["bad_pages"], [(1, "invalid")])
            self.assertEqual(s["readings"], 2)
            self.assertEqual(s["largest_gap_ms"], 2000)
            self.assertEqual(s["metrics"]["cpu_c"]["last"], 61)

    def test_source_freshness(self):
        import struct
        import HwSensors as hw
        b = bytearray(48+392+460)
        hw.HEADER.pack_into(b, 0, b"HWiS", 2, 1, 1234, 48, 392, 1, 440, 460, 1)
        struct.pack_into("<III128s", b, 440, 1, 0, 999, b"CPU (Tctl/Tdie)")
        struct.pack_into("<16s4d", b, 440+268, b"\xb0F", 149., 50., 176., 110.)
        data = hw.decode(b, 1235.9)
        self.assertEqual(data["cpu_c"], 65.)
        self.assertEqual(data["hw_sample_s"], 1234)
        self.assertEqual(hw.decode(b, 1236., 2)["cpu_c"], 80.)
        self.assertNotIn("cpu_c", hw.decode(b, 1241.))
        self.assertNotIn("cpu_c", hw.decode(b, 1210.))
        b[440+269] = ord("K")
        self.assertNotIn("cpu_c", hw.decode(b, 1235.))
        with self.assertRaises(ValueError):
            hw.decode(b[:-1], 1235.)
        b[:4] = b"DEAD"
        with self.assertRaises(ValueError):
            hw.decode(b, 1235.)

    def test_study_cutoffs_latch(self):
        r = dict(hw_age_ms=1250, cpu_c=60, cpu_fan_rpm=2050, gpu_hotspot_c=65,
                 gpu_memory_c=60, vrm_c=55, gpu_board_w=100, cpu_htc=0,
                 cpu_prochot=0, cpu_external=0, whea_errors=0, any_drive_warning=0)
        for k in r:
            s = flight.Limits()
            self.assertEqual([s.decide(r) for _ in range(4)], ["warmup"]*3+["ok"])
            self.assertEqual(s.decide({a:b for a,b in r.items() if a!=k}), "missing_"+k)
            self.assertEqual(s.decide(r), "missing_"+k)
        for k,v in dict(hw_age_ms=5000,cpu_c=80,gpu_hotspot_c=85,gpu_memory_c=88,
                        cpu_prochot=1,cpu_fan_rpm=0,whea_errors=1,gpu_board_w=230).items():
            limits = flight.Limits()
            self.assertEqual(limits.decide({**r,k:v}), k)
            self.assertEqual(limits.decide(r), k)
        p = flight.Limits()
        self.assertEqual([p.decide({**r,"gpu_board_w":165}) for _ in range(4)][-1],
                         "sustained_board_w")

    def test_short_mumble_context(self):
        world = flight.WorldSignal.__new__(flight.WorldSignal)
        data = (flight.U*298)()
        world.open = lambda *args: 1
        world.view = lambda *args: flight.c.addressof(data)
        world.drop = world.close = lambda *args: None
        world.last = None
        data[0], data[1], data[276], data[284], data[297] = 2, 110, 48, 350, 974
        self.assertFalse(world.read(975)["gw2_world_sample"])
        self.assertTrue(world.read(974)["gw2_world_sample"])
        data[1] += 1
        self.assertTrue(world.read(974)["gw2_tick_advanced"])
        self.assertFalse(world.read(974)["gw2_tick_advanced"])
        data[276] = 0
        self.assertFalse(world.read(974)["gw2_world_sample"])

    def test_single_study(self):
        if not hasattr(flight.c, "WinDLL"):
            self.skipTest("needs Windows")
        class Signal(flight.StudyPulse):
            name = flight.StudyPulse.name+"-test-"+str(flight.os.getpid())
        p = Signal()
        try:
            self.assertEqual(p.value.value, 0)
            p.publish(p.tick())
            self.assertGreater(p.value.value, 0)
            with self.assertRaises(FileExistsError):
                Signal()
            self.assertGreater(p.value.value, 0)
        finally:
            p.close()
        again = Signal()
        self.assertEqual(again.value.value, 0)
        again.close()

    def test_windows_write_through(self):
        if not hasattr(flight.c, "WinDLL"):
            self.skipTest("needs Windows")
        j = flight.Journal(self.path)
        try:
            j.record("start", test=True)
            j.record("reading", cpu_c=67., ms=0)
            with self.assertRaises(FileExistsError):
                flight.Journal(self.path)
            self.assertFalse(flight.summary(self.path)["closed"])
            j.record("end")
        finally:
            j.close()
        self.assertTrue(flight.summary(self.path)["closed"])
        self.assertEqual(len(self.path.read_bytes()), 3*flight.PAGE)
        self.assertEqual(len(self.path.read_text().splitlines()), 3)
        for line in self.path.read_text().splitlines():
            self.assertIn("crc32", json.loads(line))


if __name__ == "__main__":
    unittest.main()
