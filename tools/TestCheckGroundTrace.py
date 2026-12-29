"""Synthetic checks for the waypoint trace reader. No files are recorded."""
from contextlib import redirect_stdout
from io import BytesIO, StringIO
import struct
import unittest
from unittest.mock import Mock

from CheckGroundTrace import COLUMNS, market, scenes


def picture(*frames, dropped=0):
    trace = BytesIO()
    trace.write(struct.pack("<IIII", 0x31505647, 192, 192, dropped))
    for pair, stage, seq, visible in frames:
        trace.write(struct.pack("<III", pair, stage, seq))
        trace.write((b"\0\xff\xff\xff" if visible else bytes(4)) * (192 * 192))
    trace.seek(0)
    return Mock(open=Mock(return_value=trace))


def pair(index, seq, left=True, right=True, world=True):
    return [(index, 0, seq, world), (index, 7, seq, left), (index, 23, seq, right)]


class GroundTrace(unittest.TestCase):
    def read(self, rows, **kwargs):
        with redirect_stdout(StringIO()):
            return market(picture(*rows, **kwargs), {4: {"draws": 2}, 5: {"draws": 0}}, expected=2)

    def test_appearance(self):
        self.assertTrue(self.read(pair(8, 4) + pair(9, 4)))
        self.assertFalse(self.read(pair(8, 4) + pair(9, 4, right=False)))
        self.assertFalse(self.read(pair(8, 4) + pair(9, 5, False, False)))
        self.assertFalse(self.read(pair(8, 4) + pair(9, 5)))

    def test_unusable_evidence(self):
        for first in [pair(8, 4)[:-1], pair(7, 4), pair(8, 6),
                      pair(8, 4, world=False), pair(8, 4)*2, []]:
            with self.assertRaises(ValueError):
                self.read(first + pair(9, 4))
        with self.assertRaises(ValueError):
            self.read(pair(8, 4) + pair(9, 4), dropped=1)

    def test_scene_link(self):
        row = "8 4 2 1 1 30 30 30 29 0 1\n"

        def log(records):
            stream = StringIO(" ".join(COLUMNS)+"\n"+records)
            return scenes(Mock(open=Mock(return_value=stream)))

        self.assertEqual(log(row)[4]["lane"], 1)
        for rows in [row + row, row[:-2] + "2", row[:-4], "", "1 -1"]:
            with self.assertRaises(ValueError):
                log(rows)


if __name__ == "__main__":
    unittest.main()
