"""Deterministic tests for the simulator's same-pose visibility comparison."""
import tempfile
import unittest
from pathlib import Path

import numpy as np

from CompareCanopy import compare, submissions


class TestCanopy(unittest.TestCase):
    def setUp(self):
        self.e = np.zeros(21)
        self.e[3:8] = (32, 32, 100, 1, 1)
        self.e[13] = 1
        self.e[17:] = (-1, 1, -1, 1)
        self.source = np.full((32, 32), .10)
        self.native = np.full((32, 32), .008)

    def test_generated_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/"input-coverage.tsv"
            rows = ["5 0 0 0 55 4 7 0 3 5 4", "5 1 0 0 55 4 7 0 3 5 4", "5 0 1 1 50 3 2 5 3 0 0"]
            path.write_text("\n".join(rows))
            meta = submissions(path, 5)
            self.assertFalse(meta["native_is_control"])
            self.assertEqual(meta["generated_fields"], 5)
            self.assertEqual(meta["shared_fields"], 4)
            self.assertEqual(meta["omitted"], 5)
            for last in ("5 0 1 1 50 3 1 5 3 0 0", "5 0 1 1 50 3 2 5 3 0 1",
                         "5 0 1 1 50 3 2 5 3 1 1", "5 0 1 1 50 0 0 5 0"):
                path.write_text("\n".join(rows[:2]+[last]))
                with self.assertRaises(ValueError):
                    submissions(path, 5)

    def test_disocclusion(self):
        # Moving the eye 5 m right shifts the projected x coordinate by
        # exactly eight source pixels at 10 m. Sixteen columns of the
        # source are in front, the right half of which is in this eye.
        self.e[14] = 5
        self.source[:, :16] = .02
        result = compare(self.e, self.source, self.native, np.zeros((32, 32)))
        self.assertEqual(result["new_over_empty"], 1024)
        self.assertEqual(result["outside"], 256)
        self.assertEqual(result["behind_desktop"], 224)
        self.assertEqual(result["boundary"], 32)  # straddles both depths
        self.assertEqual(result["desktop_match"], 512)
        self.assertEqual(result["unconfirmed"], 0)

    def test_depth_order_and_precision(self):
        old = self.native.copy()
        old[0] = .016
        old[1] = .004
        old[2] *= .9999
        old[3] = 0
        self.native[4] = 0
        self.source[:] = 1.
        result = compare(self.e, self.source, self.native, old)
        self.assertEqual(result["lost"], 32)
        self.assertEqual(result["receded"], 32)
        self.assertEqual(result["nearer"], 32)
        self.assertEqual(result["new_over_empty"], 32)
        self.assertEqual(result["evaluated"], 64)
        self.assertEqual(result["unconfirmed"], 64)
        # A retained view without an alternate depth is never used to
        # infer how many previously missing fragments have been added.
        result = compare(self.e, self.source, self.native)
        self.assertNotIn("lost", result)
        self.assertEqual(result["evaluated"], 32*31)

    def test_invalid_inputs(self):
        bad = self.native.copy()
        bad[0, 0] = np.nan
        for other in (bad, bad[:-1]):
            with self.assertRaises(ValueError):
                compare(self.e, self.source, self.native, other)
        self.e[13] = .7
        with self.assertRaises(ValueError):
            compare(self.e, self.source, self.native)

    def test_control(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)/"counts.tsv"
            rows = ["5 0 1 0 55 4 3 0", "5 0 0 1 49 0 0 6", "5 1 0 1 49 0 0 6"]
            path.write_text("\n".join(rows))
            result = submissions(path, 5)
            self.assertTrue(result["native_is_control"])
            self.assertEqual(result["omitted"], 6)
            # A draw can depend on both additional inputs.
            self.assertEqual(result["full_draws"], 55)
            self.assertEqual(result["split_vertices"], 0)
            path.write_text("\n".join(["5 0 1 0 57 4 3 0 3", "5 0 0 1 49 0 0 8 0", "5 1 0 1 49 0 0 8 0"]))
            self.assertEqual(submissions(path, 5)["split_vertices"], 3)
            # A texture can coincide with either stream. The two slot-1
            # classifications, however, are always mutually exclusive.
            path.write_text("\n".join(["5 0 1 0 55 4 3 0 3", *rows[1:]]))
            with self.assertRaises(ValueError):
                submissions(path, 5)
            for sample in [rows[:2], rows+rows[:1], rows[:2]+["5 1 0 1 51 0 0 6"],
                           ["5 0 1 0 56 4 3 0"]+rows[1:], ["5 0 1 1 49 0 0 6"]+rows[1:]]:
                path.write_text("\n".join(sample))
                with self.assertRaises(ValueError):
                    submissions(path, 5)


if __name__ == "__main__":
    unittest.main()
