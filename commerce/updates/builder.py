"""Stage a complete release next to its destination, verify it, then rename once."""
import hashlib
from itertools import islice
import os
from pathlib import Path
import re
import stat
import tempfile
from typing import NamedTuple

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils

from ..licensing import public_hex
from .metadata import check_setup
from .msdelta import MAX_BYTES, MSDelta

SETUP = "GW2VR-Setup.exe"
MANIFEST = "GW2VR.update"
MAX_BASES = 8
COMPONENT = r"(?:0|[1-9][0-9]{0,4})"
VERSION = re.compile(rf"{COMPONENT}(?:\.{COMPONENT}){{3}}")


class Delta(NamedTuple):
    base_sha256: str
    patch_length: int
    patch_sha256: str

    @property
    def filename(self):
        return f"GW2VR-{self.base_sha256}.delta"


class Release(NamedTuple):
    version: str
    length: int
    sha256: str
    deltas: tuple[Delta, ...]
    skipped: int


def _read(path, limit=MAX_BYTES):
    file = Path(path)
    if file.is_symlink() or not file.is_file():
        raise ValueError("Expected a regular file")
    with file.open("rb") as handle:
        info = os.fstat(handle.fileno())
        if not stat.S_ISREG(info.st_mode) or not 0 < info.st_size <= limit:
            raise ValueError("Empty or oversized input")
        data = handle.read(info.st_size + 1)
        if len(data) != info.st_size:
            raise ValueError("Input size changed during packaging")
        return data


def _save(file, data):
    with file.open("xb") as handle:
        if handle.write(data) != len(data):
            raise OSError("Short write")
        handle.flush()
        os.fsync(handle.fileno())
    with file.open("rb") as handle:
        for offset in range(0, len(data), 1024 * 1024):
            if handle.read(1024 * 1024) != data[offset:offset + 1024 * 1024]:
                raise OSError("Staged output does not match")
        if handle.read(1):
            raise OSError("Staged output grew")


def _check_key(key, update_pin, license_pin):
    if not isinstance(key, ec.EllipticCurvePrivateKey) or public_hex(key.public_key()) != update_pin:
        raise ValueError("The update signing key does not match the client pin")
    if not re.fullmatch("[a-f0-9]{128}", license_pin) or license_pin == update_pin:
        raise ValueError("A distinct license public key is required")
    ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), b"\x04" + bytes.fromhex(license_pin))


def load_update_key(pem, password, update_pin, license_pin):
    if not password:
        raise ValueError("Encrypted update key required")
    key = serialization.load_pem_private_key(pem, password=password)
    _check_key(key, update_pin, license_pin)
    return key


def _manifest(release, key):
    lines = ["GW2VR-UPDATE-1", release.version, f"{release.length} {release.sha256}"]
    lines.extend(f"{d.base_sha256} {d.patch_length} {d.patch_sha256}" for d in release.deltas)
    payload = ("\n".join(lines) + "\n").encode("ascii")
    algorithm = ec.ECDSA(hashes.SHA256())
    r, s = utils.decode_dss_signature(key.sign(payload, algorithm))
    signature = f"{r:064x}{s:064x}".encode("ascii")
    # Verify the actual fixed-width wire representation before exposing any file.
    der = utils.encode_dss_signature(int(signature[:64], 16), int(signature[64:], 16))
    key.public_key().verify(der, payload, algorithm)
    return payload + signature + b"\n"


def _patches(stage, target, digest, bases):
    engine = MSDelta()
    seen = {digest}
    for path in bases:
        source = _read(path)
        base = hashlib.sha256(source).hexdigest()
        if base in seen:
            continue
        seen.add(base)
        patch = engine.create(source, target)
        if patch is None or len(patch) >= len(target):
            continue
        if not patch or len(patch) > MAX_BYTES or engine.apply(source, patch, len(target)) != target:
            raise ValueError("Delta did not reconstruct the exact target")
        row = Delta(base, len(patch), hashlib.sha256(patch).hexdigest())
        _save(stage / row.filename, patch)
        yield row


def _check_version(version):
    if (not VERSION.fullmatch(version) or version == "0.0.0.0"
            or any(int(part) > 65535 for part in version.split("."))):
        raise ValueError("Expected a four-component canonical version")


def approved_target(version, target, expected_sha256):
    """Verify the actual bytes once, without opening the signing key or running the target."""
    _check_version(version)
    if not re.fullmatch("[a-f0-9]{64}", expected_sha256):
        raise ValueError("Expected a reviewed lowercase SHA-256")
    data = _read(target)
    if hashlib.sha256(data).hexdigest() != expected_sha256:
        raise ValueError("Setup differs from the approved SHA-256")
    check_setup(data, version)
    return data


def package(version, target, bases, out, key, update_pin, license_pin, *, expected_sha256):
    """Build only the reviewed production installer for exactly this version."""
    data = approved_target(version, target, expected_sha256)
    return _package_bytes(version, data, bases, out, key, update_pin, license_pin)


def _package_bytes(version, target, bases, out, key, update_pin, license_pin):
    """Stage the immutable approved buffer, or an ephemeral synthetic test fixture."""
    if os.name != "nt":
        raise OSError("The release builder requires Windows")
    _check_version(version)
    if not isinstance(target, bytes) or not 0 < len(target) <= MAX_BYTES:
        raise ValueError("Expected bounded target bytes")
    _check_key(key, update_pin, license_pin)
    bases = tuple(islice(bases, MAX_BASES + 1))
    if len(bases) > MAX_BASES:
        raise ValueError("At most eight base installers are supported")
    out = Path(out)
    if not out.name or out.name == ".." or os.path.lexists(out):
        raise FileExistsError("The output directory must be new")
    parent = out.parent.resolve(strict=True)
    digest = hashlib.sha256(target).hexdigest()
    # Staging on the same volume as the new directory allows an atomic
    # Windows rename. os.rename fails if another build won the same name.
    with tempfile.TemporaryDirectory(prefix=".gw2vr-build-", dir=parent) as private:
        stage = Path(private) / "release"
        stage.mkdir()
        _save(stage / SETUP, target)
        deltas = tuple(sorted(_patches(stage, target, digest, bases))) if bases else ()
        release = Release(version, len(target), digest, deltas, len(bases) - len(deltas))
        _save(stage / MANIFEST, _manifest(release, key))
        os.rename(stage, parent / out.name)
    return release
