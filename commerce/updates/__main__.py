"""Local packaging only. Credentials never appear on the command line."""
import argparse
import os
import sys

from cryptography.exceptions import InvalidSignature, UnsupportedAlgorithm

from .builder import _package_bytes, _read, approved_target, load_update_key


def main(argv=None):
    parser = argparse.ArgumentParser(description="Build a signed Windows GW2VR update directory locally",
                                     allow_abbrev=False)
    parser.add_argument("--version", required=True, help="four canonical components, e.g. 0.9.51.26")
    parser.add_argument("--target", required=True, help="final setup executable")
    parser.add_argument("--expected-sha256", required=True, help="independently approved installer SHA-256")
    parser.add_argument("--base", action="append", default=[], help="previous setup executable (up to eight)")
    parser.add_argument("--out", required=True, help="new output directory inside an existing folder")
    args = parser.parse_args(argv)
    try:
        data = approved_target(args.version, args.target, args.expected_sha256)
    except (OSError, ValueError):
        print("Setup rejected. Check the approved SHA-256, production metadata and version.", file=sys.stderr)
        return 1
    try:
        update_pin = os.environ["GW2VR_UPDATE_PUBLIC"]
        license_pin = os.environ["GW2VR_LICENSE_PUBLIC"]
        key = load_update_key(_read(os.environ["GW2VR_UPDATE_KEY_FILE"], 16384),
                              os.environ["GW2VR_UPDATE_PASSWORD"].encode("utf-8"), update_pin, license_pin)
    except (KeyError, TypeError, ValueError, OSError, UnsupportedAlgorithm):
        print("Check the encrypted update key, password and both public pins.", file=sys.stderr)
        return 2
    try:
        result = _package_bytes(args.version, data, args.base, args.out, key, update_pin, license_pin)
    except (OSError, ValueError, InvalidSignature, UnsupportedAlgorithm) as error:
        print(f"Package failed ({type(error).__name__}). Check inputs and the fresh destination.", file=sys.stderr)
        return 1
    print(f"GW2VR {result.version}   {result.length} bytes   SHA-256 {result.sha256}")
    for delta in result.deltas:
        print(f"{delta.filename}   {delta.patch_length} bytes   {delta.patch_length / result.length:.1%} of full")
    print(f"Included {len(result.deltas)} deltas. Skipped {result.skipped} bases.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
