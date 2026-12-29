"""Real Windows MSDelta round trips on small synthetic bytes. Never run the output."""
from contextlib import redirect_stdout, redirect_stderr
import hashlib
import io
import os
from pathlib import Path
import random
import secrets
import stat
import struct
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils

from ..licensing import public_hex, verify
from . import __main__ as cli
from . import builder, interop, msdelta
from .builder import package


def sha(data):
    return hashlib.sha256(data).hexdigest()


def inert_setup(*, file_version=(9, 0x33001A), product_version=(9, 0x33001A),
                duplicate=False, **changes):
    """One small .rsrc section, no machine code. Only used with ephemeral test keys."""
    def string(text):
        return (text + "\0").encode("utf-16-le")

    def align(data):
        return data + b"\0" * (-len(data) % 4)

    def block(name, value=b"", children=(), kind=1):
        data = align(struct.pack("<3H", 0, len(value) // (1 + kind), kind) + string(name)) + value
        for child in children:
            data = align(data) + child
        return struct.pack("<H", len(data)) + data[2:]

    fields = dict(ProductName="GW2VR", FileDescription="GW2VR Setup", CompanyName="GW2VR",
                  OriginalFilename="GW2VR-Setup.exe", GW2VRSetupKind="production",
                  FileVersion="0.9.51.26", ProductVersion="0.9.51.26")
    fields.update(changes)
    values = [block(k, string(v)) for k, v in fields.items() if v is not None]
    if duplicate:
        values.append(values[0])
    strings = block("StringFileInfo", children=[block("040904b0", children=values)])
    translation = block("Translation", struct.pack("<HH", 0x409, 1200), kind=0)
    variables = block("VarFileInfo", children=[translation])
    fixed = struct.pack("<13I", 0xFEEF04BD, 0x10000, *file_version, *product_version, 63,
                        0, 0x40004, 1, 0, 0, 0)
    version = block("VS_VERSION_INFO", fixed, [strings, variables], 0)
    resources = bytearray(88)
    for i, tag in enumerate((16, 1, 0x409)):
        entry = (i + 1) * 24 | (0x80000000 if i < 2 else 0)
        struct.pack_into("<HII", resources, i * 24 + 14, 1, tag, entry)
    struct.pack_into("<II", resources, 72, 0x1000 + 88, len(version))
    resources.extend(version)
    image = bytearray(512)
    image[:2] = b"MZ"
    struct.pack_into("<I", image, 60, 128)
    struct.pack_into("<4sHH12xHH", image, 128, b"PE\0\0", 0x8664, 1, 240, 2)
    struct.pack_into("<H", image, 152, 0x20B)
    struct.pack_into("<H", image, 152 + 68, 2)
    struct.pack_into("<I", image, 152 + 108, 16)
    struct.pack_into("<II", image, 152 + 128, 0x1000, len(resources))
    struct.pack_into("<8sIIII", image, 152 + 240, b".rsrc", len(resources), 0x1000, len(resources), 512)
    return bytes(image + resources)


@unittest.skipUnless(os.name == "nt", "Windows MSDelta required")
class Updates(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="gw2vr-update-test-")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.base = self.root / "old.bin"
        self.target = self.root / "new.bin"
        self.out = self.root / "output"
        self.key = ec.generate_private_key(ec.SECP256R1())
        self.pin = public_hex(self.key.public_key())
        self.license_pin = public_hex(ec.generate_private_key(ec.SECP256R1()).public_key())
        self.old = b"MZ\0\0" + random.Random(42).randbytes(32768)
        self.new = self.old[:900] + b"\0patch\0" + self.old[920:]
        self.base.write_bytes(self.old)
        self.target.write_bytes(self.new)

    def build(self, bases=(), version="0.9.51.26"):
        return builder._package_bytes(version, builder._read(self.target), bases, self.out, self.key,
                                      self.pin, self.license_pin)

    def signed_lines(self):
        data = (self.out / "GW2VR.update").read_bytes()
        self.assertTrue(data.isascii() and data.endswith(b"\n") and b"\r" not in data)
        raw = data[-129:-1]
        self.assertRegex(raw, rb"^[0-9a-f]{128}\Z")
        signed = data[:-129]
        self.assertTrue(signed.endswith(b"\n"))
        der = utils.encode_dss_signature(int(raw[:64], 16), int(raw[64:], 16))
        public = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), bytes.fromhex("04" + self.pin))
        public.verify(der, signed, ec.ECDSA(hashes.SHA256()))
        with self.assertRaises(InvalidSignature):
            public.verify(der, signed[:-1], ec.ECDSA(hashes.SHA256()))
        return signed[:-1].decode("ascii").split("\n")

    def test_raw_round_trip_and_signed_bytes(self):
        result = self.build([self.base])
        self.assertEqual((self.out / "GW2VR-Setup.exe").read_bytes(), self.new)
        delta = (self.out / f"GW2VR-{sha(self.old)}.delta").read_bytes()
        self.assertLess(len(delta), len(self.new))
        self.assertEqual(result.deltas[0].patch_length, len(delta))
        self.assertEqual(self.signed_lines(), [
            "GW2VR-UPDATE-1", "0.9.51.26", f"{len(self.new)} {sha(self.new)}",
            f"{sha(self.old)} {len(delta)} {sha(delta)}"])
        engine = msdelta.MSDelta()
        self.assertEqual(engine.apply(self.old, delta, len(self.new)), self.new)
        with self.assertRaises(ValueError):
            engine.apply(self.old, delta, len(self.new) + 1)
        self.assertEqual(self.base.read_bytes(), self.old)

    def test_native_fixtures_have_independent_public_keys(self):
        root = self.root / "fixture"
        interop.fixture(root)
        self.out = root / "release"
        self.pin = (root / "update.pub").read_bytes().decode("ascii")
        license_pin = (root / "license.pub").read_bytes().decode("ascii")
        ticket = (root / "Pro.gw2vrlicense").read_bytes()
        self.assertTrue(verify(ticket, license_pin))
        self.assertFalse(verify(ticket, self.pin))
        self.assertEqual(len(ticket), 174)
        target = (root / "target.bin").read_bytes()
        self.assertEqual((self.out / "GW2VR-Setup.exe").read_bytes(), target)
        base = (root / "base.bin").read_bytes()
        delta = (self.out / f"GW2VR-{sha(base)}.delta").read_bytes()
        self.assertEqual(self.signed_lines(), [
            "GW2VR-UPDATE-1", "0.9.51.26", f"{len(target)} {sha(target)}",
            f"{sha(base)} {len(delta)} {sha(delta)}"])

    def test_full_only_and_nonbeneficial_patch(self):
        self.target.write_bytes(b"X")
        release = self.build([self.base])
        self.assertEqual(release.skipped, 1)
        self.assertEqual(self.signed_lines(), ["GW2VR-UPDATE-1", "0.9.51.26", "1 " + sha(b"X")])
        self.assertCountEqual([p.name for p in self.out.iterdir()], ["GW2VR-Setup.exe", "GW2VR.update"])
        self.out = self.root / "other"
        self.build(version="65535.0.65535.0")
        self.assertEqual(self.signed_lines()[1], "65535.0.65535.0")

    def test_unique_bases_and_sorted_rows(self):
        bases = []
        for i in range(8):
            item = self.root / f"older-{i}.bin"
            item.write_bytes(self.old + bytes([i]))
            bases.append(item)
        self.assertEqual(len(self.build(bases).deltas), 8)
        self.assertEqual([line.split()[0] for line in self.signed_lines()[3:]],
                         sorted(sha(path.read_bytes()) for path in bases))
        self.out = self.root / "dedup"
        result = self.build([self.base, self.target, self.base])
        self.assertEqual((len(result.deltas), result.skipped), (1, 2))
        self.out = self.root / "overflow"
        with self.assertRaises(ValueError):
            self.build(bases + [self.base])
        self.assertFalse(self.out.exists())

    def test_reject_noncanonical_versions_and_sizes(self):
        for version in ("0.0.0.0", "1.2.3", "1.2.3.4.5", "1.2.3.04", "+1.0.0.0", "1.2.65536.4",
                        "1.2.3.4\n", " 1.2.3.4", "1.2.3.-1", "1.2.3.\uff14", "1.2.3."):
            with self.subTest(version=version), self.assertRaises(ValueError):
                self.build(version=version)
        self.assertEqual(msdelta.MAX_BYTES, 64 * 1024 * 1024)
        oversized = SimpleNamespace(st_mode=stat.S_IFREG, st_size=msdelta.MAX_BYTES + 1)
        with patch.object(os, "fstat", return_value=oversized), self.assertRaises(ValueError):
            self.build()
        self.base.write_bytes(b"")
        with self.assertRaises(ValueError):
            self.build([self.base])
        self.assertFalse(self.out.exists())

    def test_partial_build_never_published(self):
        with patch.object(msdelta.MSDelta, "apply", return_value=b"wrong"), self.assertRaises(ValueError):
            self.build([self.base])
        self.assertFalse(self.out.exists())
        with patch.object(os, "fsync", side_effect=OSError()), self.assertRaises(OSError):
            self.build([self.base])
        self.assertCountEqual(list(self.root.iterdir()), [self.base, self.target])

    def test_existing_or_racing_output_stays_untouched(self):
        rename = os.rename

        def concurrent(stage, destination):
            destination.mkdir()
            (destination / "winner").write_bytes(b"first release")
            rename(stage, destination)

        with patch.object(os, "rename", side_effect=concurrent), self.assertRaises(OSError):
            self.build([self.base])
        with self.assertRaises(FileExistsError):
            self.build()
        self.assertEqual((self.out / "winner").read_bytes(), b"first release")
        self.assertEqual(list(self.out.iterdir()), [self.out / "winner"])
        self.assertFalse(list(self.root.glob(".gw2vr-build-*")))

    def test_only_reviewed_release_bytes(self):
        data = inert_setup()
        self.target.write_bytes(data)
        args = ("0.9.51.26", self.target, [], self.out, self.key, self.pin, self.license_pin)
        with patch.object(builder, "_manifest") as sign:
            for digest in ("", "F" * 64, sha(data) + "\n", sha(data)[:-1], sha(data[:-1])):
                with self.subTest(digest=digest), self.assertRaises(ValueError):
                    package(*args, expected_sha256=digest)
            self.target.write_bytes(data + b"post-review change")
            with self.assertRaises(ValueError):
                package(*args, expected_sha256=sha(data))
            with self.assertRaises(ValueError):
                package("0.9.51.27", *args[1:], expected_sha256=sha(self.target.read_bytes()))
            sign.assert_not_called()
            self.assertFalse(self.out.exists())
        self.target.write_bytes(data)
        result = package(*args, expected_sha256=sha(data))
        self.assertEqual(result.sha256, sha(data))
        self.assertEqual(self.signed_lines()[1:], ["0.9.51.26", f"{len(data)} {sha(data)}"])

    def test_metadata_is_exact_even_with_correct_digest(self):
        for change in [dict(GW2VRSetupKind="nonproduction"), dict(GW2VRSetupKind=None),
                       dict(GW2VRSetupKind="production\0other"), dict(duplicate=True),
                       dict(FileVersion="0.9.51.25"), dict(ProductVersion="0.9.51.27"),
                       dict(file_version=(9, 0x330019)), dict(product_version=(9, 0x33001B)),
                       dict(ProductName="Unknown"), dict(CompanyName="Unknown"),
                       dict(FileDescription="GW2VR"), dict(OriginalFilename="Other.exe")]:
            data = inert_setup(**change)
            self.target.write_bytes(data)
            with self.subTest(change=change), self.assertRaises(ValueError):
                builder.approved_target("0.9.51.26", self.target, sha(data))

    def test_reject_malformed_or_ambiguous_resources(self):
        data = inert_setup()
        invalid = [data[:60], data[:-1], self.new]
        for offset, fmt, replacement in [(60, "I", 0xFFFFFFFF), (132, "H", 0x14C),
                                         (150, "H", 0x2002), (152 + 68, "H", 3),
                                         (512 + 20, "I", 0xFFFFFFFF), (512 + 24 + 14, "H", 2),
                                         (512 + 48 + 14, "H", 2), (512 + 72, "I", 0),
                                         (512 + 76, "I", 0xFFFFFFFF), (512 + 88, "H", 0)]:
            altered = bytearray(data)
            struct.pack_into("<" + fmt, altered, offset, replacement)
            invalid.append(altered)
        for i, altered in enumerate(invalid):
            self.target.write_bytes(altered)
            with self.subTest(i=i), self.assertRaises(ValueError):
                builder.approved_target("0.9.51.26", self.target, sha(altered))

    def test_cli_refuses_unapproved_input_before_reading_key(self):
        argv = ["--version", "0.9.51.26", "--target", str(self.target), "--out", str(self.out)]
        with redirect_stderr(io.StringIO()), patch.object(cli, "_read") as read_key:
            with self.assertRaises(SystemExit):
                cli.main(argv)
            for digest in (sha(self.new), "0" * 64):
                self.assertEqual(cli.main(argv + ["--expected-sha256", digest]), 1)
            read_key.assert_not_called()
            self.assertFalse(self.out.exists())

    def test_dedicated_encrypted_key_and_cli(self):
        password = secrets.token_hex(32)
        pem = self.key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                     serialization.BestAvailableEncryption(password.encode()))
        for pin, other in [(self.pin, self.pin), (self.license_pin, self.pin), (self.pin, "0" * 128)]:
            with self.assertRaises(ValueError):
                builder.load_update_key(pem, password.encode(), pin, other)
        with self.assertRaises(ValueError):
            builder.load_update_key(pem, b"", self.pin, self.license_pin)
        plain = self.key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                       serialization.NoEncryption())
        with self.assertRaises((TypeError, ValueError)):
            builder.load_update_key(plain, password.encode(), self.pin, self.license_pin)
        env = dict(GW2VR_UPDATE_PUBLIC=self.pin, GW2VR_LICENSE_PUBLIC=self.license_pin,
                   GW2VR_UPDATE_KEY_FILE="memory", GW2VR_UPDATE_PASSWORD=password)
        data = inert_setup() + self.new
        self.target.write_bytes(data)
        argv = ["--version", "0.9.51.26", "--base", str(self.base), "--expected-sha256", sha(data),
                "--target", str(self.target), "--out", str(self.out)]

        def replace_after_approval(*args):
            self.target.write_bytes(b"changed")
            return pem

        log = io.StringIO()
        with redirect_stderr(log), redirect_stdout(log):
            with patch.dict(os.environ, {}, clear=True):
                self.assertEqual(cli.main(argv), 2)
            self.assertFalse(self.out.exists())
            with patch.dict(os.environ, env), patch.object(cli, "_read", side_effect=replace_after_approval):
                self.assertEqual(cli.main(argv), 0)
        self.assertNotIn(password, log.getvalue())
        self.assertNotIn("PRIVATE KEY", log.getvalue())
        self.assertEqual(len(self.signed_lines()), 4)
        self.assertEqual((self.out / "GW2VR-Setup.exe").read_bytes(), data)


if __name__ == "__main__":
    unittest.main()
