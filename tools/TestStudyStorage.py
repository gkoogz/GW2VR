"""Storage checks for offline replays. No game, private images or GPU needed."""
import os
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from StudyWorld import check_storage, data_folder


class StudyStorage(unittest.TestCase):
    @unittest.skipUnless(os.name=="nt", "Windows volume check")
    def test_existing_and_future_system_paths(self):
        windows=Path(os.environ["SystemRoot"])
        for p in (windows, windows/"System32", windows/"absent-study"/"missing"):
            with self.subTest(p=p), self.assertRaisesRegex(ValueError,"Windows drive"):
                data_folder(p)

    def test_refuse_old_tool_or_bad_storage(self):
        with patch.object(Path,"resolve",return_value=Path("LitStereoTests.exe")), \
             patch("StudyWorld.subprocess.run",return_value=SimpleNamespace(returncode=1,stderr="limit")) as check:
            with self.assertRaisesRegex(RuntimeError,"limit"):
                check_storage(Path("LitStereoTests.exe"),Path("study"),12345)
            self.assertEqual(check.call_args.args[0][1:],["--check-storage",Path("study"),"12345"])

    def test_invalid_byte_count(self):
        with patch.object(Path,"resolve",return_value=Path("LitStereoTests.exe")), \
             patch("StudyWorld.subprocess.run") as check:
            with self.assertRaises(ValueError):
                check_storage(Path("LitStereoTests.exe"),Path("study"),-1)
            check.assert_not_called()

if __name__=="__main__":
    unittest.main()
