from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase, main
from CompareMatched import compare


pose = b"0 0 0 0 0 0 1 -1 1 -1 1\n"


def eye(p=pose, red=0, z=0):
    return b"2 2 1\n" + p + pose + bytes([red]) + bytes(15) + bytes([z]) + bytes(15)


class TestMatched(TestCase):
    def check(self, other, magic=b"GW2MATCH", extra=b""):
        with TemporaryDirectory() as d:
            path = Path(d, "fixture")
            path.write_bytes(magic + b" 1 29 6.0\n" + eye() + other + b"END" + extra)
            return compare(path)

    def test_equal(self):
        r = self.check(eye())
        self.assertEqual([r[k] for k in ("pixels","depth","solid","changed","peak")], [4,0,0,0,0])

    def test_codes(self):
        r = self.check(eye(red=1,z=1))
        self.assertEqual([r[k] for k in ("changed","peak","overOne","alpha","depth","solid")],[1,1,0,0,1,0])
        self.assertEqual(self.check(eye(red=8))["overFour"],1)

    def test_wrong_camera_or_ordinary_stereo(self):
        for data in ((eye(), b"GW2STEREO"), (eye(b"1"+pose[1:]),), (eye(),b"GW2MATCH",b"."), (eye()[:-14],)):
            with self.assertRaises(ValueError):
                self.check(*data)


if __name__ == "__main__":
    main()
