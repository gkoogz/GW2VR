"""Check the archived scorer never borrows an installed module or executes an altered blob."""
import sys
import unittest
from unittest.mock import patch
from types import ModuleType
import pinned


class OriginalReader(unittest.TestCase):
    def test_foreign_modules(self):
        foreign = ModuleType('BenchPlan')
        foreign.MIB = -42
        paths = list(sys.path)
        with patch.dict(sys.modules, {'BenchPlan':foreign, 'BenchLab':None}):
            before = {k:sys.modules[k] for k in pinned.SCORERS if k in sys.modules}
            b = pinned.original()
            self.assertEqual(1 << 20,b.BenchLab.MIB)
            self.assertIs(b.BenchPlayerScore.validate,b.BenchPlan.validate)
            self.assertIs(b.SessionEvidence.read,b.MotionTiming.read)
            self.assertEqual(before,{k:sys.modules[k] for k in pinned.SCORERS if k in sys.modules})
            self.assertEqual(paths,sys.path)
            self.assertNotIn("hudproof",b.BenchPlan.VARIANTS)

    def test_changed_source(self):
        src = pinned.texts('B')
        for name in pinned.SCORERS:
            with self.subTest(name=name):
                item = 'tools/'+name+'.py'
                with patch.object(pinned,'texts',return_value={**src,item:src[item]+b'\n# drift\n'}):
                    with self.assertRaisesRegex(ValueError,'digest mismatch'):
                        pinned.original()

    def test_changed_revision(self):
        with patch.object(pinned,'PINS',{'B': {'revision':'current'}}):
            with self.assertRaisesRegex(ValueError,'Unexpected B'):
                pinned.original()


if __name__ == '__main__':
    unittest.main()
