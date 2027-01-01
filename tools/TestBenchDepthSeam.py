import json
import unittest
from unittest.mock import Mock, patch

import numpy as np

from BenchDepthSeam import analyze, crossings, summarize


class Seam(unittest.TestCase):
    def setUp(self):
        self.inside = np.zeros((7, 9), bool)
        self.inside[2:5, 3:7] = True
        self.plain = np.zeros((*self.inside.shape, 3), np.uint8)
        self.plain[self.inside, 0] = 255

    def test_real_edge_is_not_a_new_seam(self):
        stats = summarize(crossings(self.plain, self.plain, self.inside, ~self.inside))
        self.assertEqual(stats["edges"], 14)
        self.assertEqual(stats["controlMean"], 255)
        self.assertEqual(stats["addedMean"], 0)
        self.assertEqual(stats["up16"] + stats["down16"], 0)

    def test_small_step_and_negative_sign(self):
        blank = np.zeros_like(self.plain)
        self.plain[self.inside, 0] = 16
        delta = crossings(blank, self.plain, self.inside, ~self.inside)
        self.assertEqual(summarize(delta)["up16"], 14)
        self.assertEqual(summarize(delta[:, ::-1])["down16"], 14)
        self.plain[self.inside, 0] = 255
        full = crossings(self.plain, blank, ~self.inside, self.inside)
        self.assertEqual(summarize(full)["addedP95"], -255)

    def test_ambiguous_and_unseen(self):
        outside = ~self.inside
        outside[1, 3] = False
        self.assertEqual(len(crossings(self.plain, self.plain, self.inside, outside)), 13)
        outside[3, 3] = True
        with self.assertRaises(ValueError):
            crossings(self.plain, self.plain, self.inside, outside)
        self.assertEqual(summarize([]), {"edges": 0})

    def test_receipt(self):
        folder = Mock()
        rows = [dict(mark=0, eye=e, fileSha256=str(e), angle=2, distance=.2) for e in (0, 1)]
        file = Mock()
        folder.__truediv__ = Mock(return_value=file)
        file.read_text.return_value = json.dumps(dict(ownership=rows, revision="test",
            map=0, orbit=False, variant="tdcheck", visualOnly={"images": 2}))
        def studio(folder, *, strict_owner, on_classified):
            self.assertTrue(strict_owner)
            for r in rows:
                on_classified(r, self.plain, self.plain, self.inside, ~self.inside)
        with patch("BenchDepthSeam.inspect", studio):
            self.assertEqual(analyze(folder)["all"]["edges"], 28)
            rows[1]["fileSha256"] = "changed"
            with self.assertRaisesRegex(ValueError, "mismatch"):
                analyze(folder)


if __name__ == "__main__":
    unittest.main()
