# Signed Windows update packages

This offline build tool assembles one release directory. It never runs either installer, uploads files, changes an installation, or contacts Stripe. Every directory includes the complete new setup and a signed manifest. Smaller, verified patches are optional.

## Inputs

Use Windows, Python 3.10 or later, and the `cryptography` version in [requirements.txt](../requirements.txt). Supply the final, already reviewed setup and up to eight previous installer copies a client may have retained. Previous installers are opaque delta inputs.

### Approve the exact release

1. Independently confirm the source, build configuration, bundled files, release version and installer signature. Complete any code signing before approval. Record the approved SHA-256 of that final installer in the trusted release record.
2. Set `$approvedSha256` from that record. Supply it as exactly 64 lowercase hex characters. Hashing the current input at signing time or trusting an unchecked checksum beside it defeats the independent check.
3. Supply the same four-component version recorded in the release approval. A version change or any change to the installer requires a new review.

Before opening the signing key, the CLI checks the digest and [reads the executable's version resource](metadata.py) directly from the same immutable bytes used for packaging. It requires an x64 Windows GUI application with one unambiguous setup version resource. Both numeric and text file and product versions must match the requested version. Product and company must be `GW2VR`, description `GW2VR Setup`, original filename `GW2VR-Setup.exe` and `GW2VRSetupKind` exactly `production`. The [build rule](../../installer/Embed.cmake) sets this marker only for Release builds without stand-ins. Older unmarked targets, test builds and conflicting metadata are rejected. The tool never loads the target as an executable or library.

These checks catch a mistaken target or mislabeled release. Anyone building a binary can include matching strings, so provenance and any Authenticode verification remain the operator's responsibility. The Python `package` entry point also requires the keyword `expected_sha256`. For a read-only preflight use `commerce.updates.approved_target(version, target_path, expected_sha256)` without any signing credentials.

### Signing credentials

Provide four inputs from a trusted signing environment.

| Name | Value |
| --- | --- |
| `GW2VR_UPDATE_KEY_FILE` | Path to an encrypted P-256 private key in PEM format, outside the repository and release directory |
| `GW2VR_UPDATE_PASSWORD` | Its password, injected by a secret store |
| `GW2VR_UPDATE_PUBLIC` | Update public key pinned in the client |
| `GW2VR_LICENSE_PUBLIC` | Separate license public key pinned in the client |

Both public values use 128 lowercase hex characters, comprising the 32-byte big-endian x coordinate followed by the 32-byte big-endian y coordinate. The update private key must match the configured update pin. Using the same key for updates and licenses fails. No license private key is needed.

## Build locally

With the repository root on `PYTHONPATH`, use a private build directory as the working directory. Keep temporary files and release output on the intended data drive. The output parent must exist and the requested release folder must be new.

```powershell
python -B -m commerce.updates --version 0.9.51.26 `
  --target .\new\GW2VR-Setup.exe `
  --expected-sha256 $approvedSha256 `
  --base .\previous\GW2VR-Setup.exe `
  --out .\releases\0.9.51.26
```

Repeat `--base` for older builds. Omit it for a full-installer-only release. Versions contain four decimal components from 0 through 65535 with no leading zeros except the single digit zero. The client reserves `0.0.0.0` for an unknown version. Empty files and setups over 64 MiB are rejected. Each patch is also capped at 64 MiB.

The [builder](builder.py) stages files in a temporary sibling, flushes them, checks the bytes after writing, then renames the staged directory into place. A competing build cannot replace an existing destination. Failed staging produces no partially populated release directory. Publishing and any server-side atomic switch are separate operator tasks.

## Delta verification

[The Windows adapter](msdelta.py) loads the system copy of MSDelta and uses [CreateDeltaB](https://learn.microsoft.com/en-us/windows/win32/devnotes/msdelta-createdeltab) with the RAW-only file set and no flags. It supplies empty option buffers and a fixed zero file time, then releases MSDelta-owned output with [DeltaFree](https://learn.microsoft.com/en-us/windows/win32/devnotes/msdelta-deltafree). Microsoft documents the caller-buffer form of [ApplyDeltaProvidedB in the Windows SDK header](https://github.com/microsoft/win32metadata/blob/main/generation/WinSDK/RecompiledIdlHeaders/um/msdelta.h).

The builder checks each candidate's type, flags and expected output length with `GetDeltaInfoB`. It reconstructs the target in a caller-owned memory buffer sized from the actual new installer and compares every byte before including a patch. Duplicate bases, an unchanged setup, or a patch at least as large as the new setup contribute no row. MSDelta's documented default file limit is 32 MiB. For larger inputs the builder keeps the default flags and omits the patch on a size refusal. Other creation or verification failures abort staging.

## Signed files

* `GW2VR-Setup.exe` contains the exact target bytes.
* `GW2VR-<baseSha256>.delta` contains a single RAW patch for that base.
* `GW2VR.update` is ASCII, with one space between fields, LF after every line including the last, and no byte order mark.

```text
GW2VR-UPDATE-1
<targetVersion>
<targetLength> <targetSha256>
<baseSha256> <patchLength> <patchSha256>
<signature>
```

There are zero to eight base rows, ordered by the base digest. Lengths are decimal byte counts. Every SHA-256 digest is 64 lowercase hex characters. The last line holds the 128 lowercase hex characters of the P-256 ECDSA signature, with fixed-width 32-byte big-endian r followed by s. SHA-256 covers all preceding bytes, including the LF immediately before the signature. The signing tool verifies that encoding against the key whose pin it checked.

## Client verification

The [native verifier](../../src/distribution/Manifest.h) uses the update public key pinned in the client. It reads no keys, filenames or network addresses from the release. Pass the exact manifest bytes, limited to 2,048 bytes, and the installed version to `vr::dist::readManifest`. Only `Available` yields a usable manifest. A correctly signed equal or older version returns `Current`. A bad signature, malformed input or missing authority leaves no usable manifest.

1. Pass retained setup bytes to `Manifest::select`. A match supplies the patch filename and expected byte count. A missing or unknown base selects the complete setup.
2. Enforce the expected length during download. For a patch, call `Manifest::apply` with the same base bytes. It rechecks both digests before handing the patch to MSDelta, inspects the RAW header, then allocates exactly the signed target length. It returns the verified setup or clears the output on failure.
3. For the complete setup, including any fallback, require `Manifest::full` to succeed. Both paths check the signed target length and SHA-256. If the result is stored, recheck the actual bytes before installation. The library performs no download, installation or launch.

## Manual delivery

The [delivery worker](../../src/distribution/Delivery.h) has two synchronous operations. The host calls them from its background worker on separate player requests. An absent update authority prevents the check. Without an authenticated newer manifest, the install request stops before accessing files or the network.

* `checkUpdate` retrieves only `https://github.com/gkoogz/GW2VR/releases/latest/download/GW2VR.update`. It verifies the signed version, lengths and digests.
* `installOnExit` requests assets under `/gkoogz/GW2VR/releases/download/v<signed version>/`. A patch is selected only if the retained `addons/GW2VR/setup/GW2VR-Setup.exe` matches a signed base digest. A missing base, an unmatched base or an unavailable patch uses the signed complete setup. A downloaded patch that fails verification stops installation.

WinHTTP uses direct HTTPS GET requests with finite connection and read timeouts. It follows up to three redirects, limited to this repository's versioned manifest and GitHub release asset hosts. Cookies, automatic authentication and automatic redirects are disabled. GitHub sees the requesting IP, a generic updater user agent and the requested asset name. Patch names can identify the previous public setup. The request includes no game paths, license, account information or telemetry. The updater never records redirect URLs, which may contain temporary GitHub query parameters. It counts actual response bytes even if a server omits the content length.

The host supplies existing absolute, separate game and private user directories on local fixed drives. The updater rejects redirected path components. It writes a new copy under `GW2VR-Update-<targetSha256>` in the user directory. It checks any existing copy in place and refuses changed or multiply linked files. Before launch it locks the installer against writing or replacement, verifies the bytes again, and keeps that handle and the directory handles open through startup. On a later update it may remove the prior staged setup if it still exactly matches the installed copy. It does not scan other folders or remove unknown files.

## Install after the game exits

When the player requests installation, the running game must start the verified setup directly with `CreateProcessW`. Use an absolute path to the staged setup as the application name. The setup accepts this exact form without additional switches.

```text
"<staging directory>\GW2VR-Setup.exe" /quiet /dir "<absolute game folder>" /waitpid <game process ID>
```

The shipping helper also requires a private readiness handshake. The host passes only two unnamed event handles through an explicit process handle list. Their values travel in a child-only environment alongside the Windows and temporary directory settings. The installer checks that the supplied ID belongs to its live parent, that the parent predates it, and that the executable and directory match the requested installation. It signals readiness, then waits up to ten seconds for acknowledgment. A failed handshake cancels the request. `Scheduled` means the host received readiness and acknowledged it. Installation is still pending.

The installer waits for the game to exit on that specific process handle. If the game has already exited before verification, another instance is using the same installation, or the file or directory changed, it stops. After exit it briefly holds the game executable open exclusively while the normal setup transaction runs. The helper uses its inherited rights and never requests elevation or restarts the game. If an update needs additional permissions or consent, use the interactive installer separately.

## Offline tests

Run `python -B -m unittest commerce.updates.test_builder -v` with an isolated working directory and temporary directory. The suite uses small synthetic buffers, an inert version resource, a real Windows delta round trip and fresh in-memory signing keys. It checks rejection of stand-ins, incorrect or ambiguous metadata, mismatched approvals, replacement of the input after verification, exact signed bytes, base ordering, size and version errors, key separation, non-beneficial patches, atomic output and failure cleanup. No release credentials or real installer are used.

Run the locally built `ManifestTests.exe` without arguments to test the C++ parser, signature checks, version ordering and delta application. Then run the cross-language check using that same trusted test executable.

```powershell
python -B -m commerce.updates.interop "D:\build\ManifestTests.exe"
```

The [test runner](interop.py) generates two fresh signing keys in memory. It supplies only public keys, a Python-issued test license and synthetic update files to the native verifier. Windows must accept each signature under its own key, reject the other key, reject changed bytes and reconstruct the exact synthetic target. The temporary directory is removed on exit. The synthetic setup is never executed.

With a private CMake build and temp directory, run `ctest -C Release -R "^(Installer-plan|InstallerE2E-waitpid)$" --output-on-failure` from the build directory. The handoff test launches only the test programs in its synthetic game folders. It checks that the original installation stays intact while the game is running and after rejected requests, then verifies updating and removing the stand-in files.

`DeliveryTests.exe` uses an in-memory transport and launcher. It covers redirects, byte caps, selected patch versus complete setup, changed files, incomplete downloads and the file lock held during launch. For the native readiness check, run `DeliveryTests.exe --handoff "<absolute path to SetupTestB.exe>"` in the same isolated environment. It uses a copy of the test program as a synthetic game. It checks that an early successful exit without readiness is rejected, then confirms a real handshake with the stand-in installer and checks the installed bytes after the synthetic game exits. Neither test makes network requests.
