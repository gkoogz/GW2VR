"""GW2VR Pro Forever wire format shared with the offline Windows verifier."""
import re
import secrets

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import ec, utils
from cryptography.hazmat.primitives.serialization import load_pem_private_key

HEADER = b"GW2VR-PRO-1\n"
FILE = re.compile(rb"GW2VR-PRO-1\n[0-9a-f]{32}\n[0-9a-f]{128}\n")


def public_hex(key: ec.EllipticCurvePublicKey) -> str:
    if not isinstance(key, ec.EllipticCurvePublicKey) or not isinstance(key.curve, ec.SECP256R1):
        raise ValueError("A P-256 license key is required")
    xy = key.public_numbers()
    return f"{xy.x:064x}{xy.y:064x}"


def load_key(pem: bytes, password: bytes, expected_hex: str, updater_hex: str):
    """Accept only the dedicated encrypted key, matched to the two client pins."""
    if not password or not re.fullmatch("[0-9a-f]{128}", updater_hex):
        raise ValueError("Missing key password or update public key")
    ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), b"\x04" + bytes.fromhex(updater_hex))
    key = load_pem_private_key(pem, password=password)
    if not isinstance(key, ec.EllipticCurvePrivateKey) or public_hex(key.public_key()) != expected_hex:
        raise ValueError("The license signing key does not match the client")
    if expected_hex == updater_hex:
        raise ValueError("License and update keys must be separate")
    return key


def issue(key: ec.EllipticCurvePrivateKey) -> bytes:
    """Only the random ID is signed alongside the format header. No expiry or email."""
    public_hex(key.public_key())
    payload = HEADER + secrets.token_hex(16).encode("ascii") + b"\n"
    r, s = utils.decode_dss_signature(key.sign(payload, ec.ECDSA(hashes.SHA256())))
    return payload + f"{r:064x}{s:064x}\n".encode("ascii")


def verify(license_file: bytes, public_key_hex: str) -> bool:
    """Reference check for the worker and format tests, independent of the ledger."""
    if (not isinstance(license_file, bytes) or not FILE.fullmatch(license_file)
            or not isinstance(public_key_hex, str) or not re.fullmatch("[0-9a-f]{128}", public_key_hex)):
        return False
    try:
        key = ec.EllipticCurvePublicKey.from_encoded_point(
            ec.SECP256R1(), b"\x04" + bytes.fromhex(public_key_hex))
        payload, raw = license_file[:-1].rsplit(b"\n", 1)
        der = utils.encode_dss_signature(int(raw[:64], 16), int(raw[64:], 16))
        key.verify(der, payload + b"\n", ec.ECDSA(hashes.SHA256()))
        return True
    except (ValueError, InvalidSignature):
        return False
