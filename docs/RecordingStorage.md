# Diagnostic recording storage

Recording is off by default. A developer build needs one explicitly configured data folder on a fixed local volume separate from Windows. Reuse that same root across build directories. Keep the archive outside the working root. Source, game files, installer and headset settings are independent of this option.

## Configure a data folder

Here is a PowerShell example for a configured build and a separate data drive. The folders must already exist when the tools run.

```powershell
$root = 'D:\GW2VR'
$folders = 'frame-audit', 'audit', 'name-check', 'study', 'replays'
foreach ($folder in $folders) {
    [IO.Directory]::CreateDirectory((Join-Path $root $folder)) | Out-Null
}
cmake -S . -B build "-DGW2VR_CAPTURE_ROOT:PATH=$root"
cmake --build build --config Release --target CaptureStorageTests LitStereoTests GW2VRFrameHost
```

Use the directory containing the built executables for the next steps. With a multi-configuration generator that may be `build\Release`.

```powershell
$bin = '.\build\Release'
& "$bin\CaptureStorageTests.exe"
& "$bin\CaptureStorageTests.exe" --exercise $root
& "$bin\CaptureStorageTests.exe" --inspect $root "$root\frame-audit"
& "$bin\LitStereoTests.exe" --check-storage "$root\replays" 5000000000
```

The last command checks whether another 5 GB would fit. It exits without creating replay frames or a GPU device. Check the exit status before proceeding. The exercise uses an 8 KiB fixture, verifies an exclusive writer and removes its own temporary files. A zero-byte `.gw2vr-recording.lock` at the root is normal. The exclusive handle is released on close, including process termination.

| Developer target | Directory under the root |
| --- | --- |
| GW2VRFrameHost and GW2VRFrameAudit | `frame-audit` |
| GW2VRAudit | `audit` |
| GW2VRNameCheck | `name-check` |
| GW2VRStudy | `study` |
| GW2VRSim and WalkingTests with GW2VR_SIM_EYE_PAIRS | `eyes` and `court` respectively, created by the operator before use |
| LitStereoTests study exports | An existing subdirectory such as `replays\sample-01` |

Use the selected directory for the audit request and its inputs. Do not arm the recorder unless a capture is intended. Empty or stale requests leave the recorder off. For a new take, rename the previous output **within the data root** and create an empty recording folder. Preserve the run manifest with the take. For replay, the input can be external. Choose an output under the same working root. Older in-place export commands require a working copy under that root. Never run them in an archive.

## Accounting and failure behavior

The working limit is 100,000,000,000 bytes across all retained files in the configured tree. The recorder and bulk replay executable take an exclusive lease, inventory that tree once at startup and reserve output bytes before exporting images or streams. Hardlinked names count separately. Renaming an earlier take does not create new capacity.

The tools also keep 100 GiB of volume space free and withhold 256 MiB for allocation and small supporting records. They recheck free space and process writes at reservation boundaries after 32 MiB or one second. Other writes from the same process may cause an early stop. They reject the Windows volume, linked directories, uncountable trees, missing paths, concurrent writers and insufficient space. An incomplete audit is not a successful capture. Keep it separate from usable results.

If the allowance is exhausted, stop and archive completed takes. Verify paths, sizes and SHA-256 digests before removing any duplicates. Recheck headroom before starting another run. The tools neither delete old recordings nor choose an alternate drive automatically.

This is an application limit. Other programs, ad hoc scripts, older binaries and a separately configured root cannot be held to it by the recorder. Keep those writes out of the system volume, check their worst-case size before starting and avoid concurrent writes to the working folder. The normal headset build performs no recording inventory or storage polling.
