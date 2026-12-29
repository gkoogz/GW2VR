"""Exercise the native verifier with Python-built files and ephemeral test keys."""
import argparse
import os
from pathlib import Path
import random
import subprocess
import tempfile

from cryptography.hazmat.primitives.asymmetric import ec

from .. import licensing
from .builder import _package_bytes


def fixture(root: Path):
    """Populate a new, private test directory. No private key is serialized."""
    root.mkdir()
    base = root / "base.bin"
    target = root / "target.bin"
    before = b"MZ\0\0" + random.Random(47).randbytes(32768)
    base.write_bytes(before)
    after = before[:900] + b"\0patched\0" + before[920:]
    target.write_bytes(after)
    updater = ec.generate_private_key(ec.SECP256R1())
    issuer = ec.generate_private_key(ec.SECP256R1())
    update_pin = licensing.public_hex(updater.public_key())
    license_pin = licensing.public_hex(issuer.public_key())
    (root / "update.pub").write_bytes(update_pin.encode("ascii"))
    (root / "license.pub").write_bytes(license_pin.encode("ascii"))
    (root / "Pro.gw2vrlicense").write_bytes(licensing.issue(issuer))
    result = _package_bytes("0.9.51.26", after, [base], root / "release", updater, update_pin, license_pin)
    if len(result.deltas) != 1:
        raise ValueError("Expected a single synthetic test patch")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path, help="Path to the locally built ManifestTests.exe")
    exe = parser.parse_args().exe.resolve(strict=True)
    if not exe.is_file() or exe.name.lower() != "manifesttests.exe":
        parser.error("Expected ManifestTests.exe")
    with tempfile.TemporaryDirectory(prefix="gw2vr-interop-") as temp:
        root = Path(temp).resolve() / "fixture"
        fixture(root)
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith("GW2VR_")}
        subprocess.run([str(exe), "--interop", str(root)], check=True, cwd=temp, timeout=30, env=env)


if __name__ == "__main__":
    main()
