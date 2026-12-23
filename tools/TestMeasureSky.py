import tempfile
import unittest
from pathlib import Path

from MeasureSky import compare


class StereoCoverage(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        for tag, data in [("base", bytes([0, 1, 2, 130, 255])), ("next", bytes([0, 255, 2, 130, 255]))]:
            message = ""
            for side in (0, 1):
                self.image(tag, side).write_bytes(b"P5\n32 32\n255\n" + data.ljust(1024, b"\0"))
                message += f"Sky 01-0-{side} 4 clear, {data.count(1)} unresolved, 1 partial, finite ab{side}.\n"
            (self.root/(tag+".log")).write_text(message, encoding="utf-16" if tag == "base" else "utf-8")

    def image(self, tag, side):
        return self.root / f"01-0-recheck-{tag}-{side}.pgm"

    def run_pair(self, reverse=False):
        old, new = ("next", "base") if reverse else ("base", "next")
        return list(compare(self.root, old, new))

    def test_both_eyes(self):
        left, right = self.run_pair()
        self.assertEqual((left["eye"], right["eye"]), ("L", "R"))
        self.assertEqual((left["finite"], left["other_after"], right["changed"]), (1020, 1, 1))
        self.assertEqual((right["lost_full"], right["open_after"], right["partial_before"]), (0, 0, 1))
        self.assertEqual(self.run_pair(True)[1]["lost_full"], 1)

    def test_missing_eye_and_mismatch(self):
        file = self.root / "next.log"
        log = file.read_text()
        for bad in [log + log, log.splitlines()[0], log.replace("ab1", "f00"),
                    log.replace("4 clear", "6 clear"), log.replace("01-", "02-")]:
            file.write_text(bad)
            with self.assertRaises(ValueError):
                self.run_pair()

    def test_wrong_mask(self):
        file = self.image("next", 1)
        data = file.read_bytes()
        for bad in [data[:-1], data+b"1", data.replace(b"P5", b"P6"),
                    data.replace(b"32 32", b"16 64"), data[:13]+data[14:15]+data[13:14]+data[15:]]:
            file.write_bytes(bad)
            with self.assertRaises(ValueError):
                self.run_pair()
