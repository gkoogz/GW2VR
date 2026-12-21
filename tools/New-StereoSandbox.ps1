# Builds a local, disposable graphics check. Nothing is enabled or launched.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Build,
    [Parameter(Mandatory=$true)][string]$Destination
)
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath($Destination)
if(Test-Path -LiteralPath $root) { throw 'Choose a new, empty destination path.' }
$cache = Get-Content -Raw -LiteralPath (Join-Path $Build 'CMakeCache.txt')
if($cache -notmatch '(?m)^CMAKE_MSVC_RUNTIME_LIBRARY:[^=]+=MultiThreaded\s*$') {
    throw 'Configure a separate Release build with -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded for the clean guest.'
}
$files = foreach($target in 'WorldTransitionTests','GpuStreamsTests','SharedLightTests','DrawBatchTests','MaterialTests','InstanceTests','StreamReplayTests','WorldLedgerTests') {
    Get-Item -LiteralPath (Join-Path $Build "Release/$target.exe")
}
$inputFolder = Join-Path $root 'Bin'
$reports = Join-Path $root 'Results'
[IO.Directory]::CreateDirectory($inputFolder) | Out-Null
[IO.Directory]::CreateDirectory($reports) | Out-Null
foreach($file in $files) {
    Copy-Item -LiteralPath $file.FullName -Destination $inputFolder
}
# All commands run inside the guest. Each executable selects a hardware
# device and returns a nonzero exit code if it cannot exercise that path.
$cmd = @'
@echo off
setlocal
set "DEST=C:\GW2VRResults"
if "%~1"=="--local" set "DEST=%~dp0..\Results"
if not exist "%DEST%\" exit /b 2
set "OUT=%DEST%\stereo-%RANDOM%-%RANDOM%.txt"
if exist "%OUT%" exit /b 2
echo GW2VR offscreen stereo and player tests>"%OUT%" || exit /b 2
set "FAIL=0"
for %%P in (WorldTransitionTests GpuStreamsTests SharedLightTests) do call :test %%P
for %%P in (DrawBatchTests MaterialTests WorldTransitionTests) do call :test %%P --player-hardware
call :test InstanceTests --position-hardware
call :test InstanceTests --canopy-hardware
call :test StreamReplayTests
call :test WorldLedgerTests --hardware
if "%FAIL%"=="0" (
  echo PASS - all hardware checks completed. No live game or physical headset tested.>>"%OUT%"
) else (
  echo INCOMPLETE - inspect the test results.>>"%OUT%"
)
exit /b %FAIL%

:test
echo Running %1 %2>>"%OUT%"
"%~dp0%1.exe" %2 >>"%OUT%" 2>&1
set "RC=%ERRORLEVEL%"
>>"%OUT%" echo %1 exit %RC%
if "%RC%"=="77" echo Hardware device or required feature unavailable.>>"%OUT%"
if not "%RC%"=="0" set "FAIL=1"
exit /b 0
'@
[IO.File]::WriteAllText((Join-Path $inputFolder 'Probe.cmd'), $cmd.Replace("`r","").Replace("`n","`r`n")+"`r`n", [Text.Encoding]::ASCII)
$read = [Security.SecurityElement]::Escape($inputFolder)
$write = [Security.SecurityElement]::Escape($reports)
$profile = @"
<Configuration>
  <vGPU>Enable</vGPU>
  <Networking>Disable</Networking>
  <AudioInput>Disable</AudioInput>
  <VideoInput>Disable</VideoInput>
  <ClipboardRedirection>Disable</ClipboardRedirection>
  <PrinterRedirection>Disable</PrinterRedirection>
  <MemoryInMB>4096</MemoryInMB>
  <MappedFolders>
    <MappedFolder>
      <HostFolder>$read</HostFolder>
      <SandboxFolder>C:\GW2VRProbe</SandboxFolder>
      <ReadOnly>true</ReadOnly>
    </MappedFolder>
    <MappedFolder>
      <HostFolder>$write</HostFolder>
      <SandboxFolder>C:\GW2VRResults</SandboxFolder>
      <ReadOnly>false</ReadOnly>
    </MappedFolder>
  </MappedFolders>
  <LogonCommand>
    <Command>C:\Windows\System32\cmd.exe /d /q /c C:\GW2VRProbe\Probe.cmd</Command>
  </LogonCommand>
</Configuration>
"@
[IO.File]::WriteAllText((Join-Path $root 'Check stereo.wsb'), $profile, [Text.UTF8Encoding]::new($false))
Write-Output $root
