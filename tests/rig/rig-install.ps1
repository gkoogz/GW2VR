# Puts the test rig (GW2VRDesk.dll, simulated headset) in place of addons\GW2VR\GW2VR.dll.
# Only the coordinator runs this. It touches that one file and nothing else in the game folder.
#   powershell -NoProfile -ExecutionPolicy Bypass -File rig-install.ps1 -Dll D:\GW2VR\Claude\swarm\out\host\rig\GW2VRDesk.dll
param([Parameter(Mandatory)][string]$Dll,
      [string]$Game='C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2',
      [string]$Backup='D:\GW2VR\Claude\backup-0.9.50.26\rig')
$ErrorActionPreference='Stop'
function Hash($file){ (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLower() }
function IsRig($file){ (Get-Item -LiteralPath $file).VersionInfo.FileDescription -like '*test rig*' }
if(Get-Process Gw2-64 -ErrorAction SilentlyContinue){ 'REFUSED: Gw2-64.exe is running. Close the game first.'; exit 2 }
if(!(Test-Path -LiteralPath $Dll)){ "REFUSED: no file $Dll"; exit 2 }
if(!(IsRig $Dll)){ "REFUSED: $Dll is not the test rig (its file description does not say so)."; exit 2 }
$target=Join-Path $Game 'addons\GW2VR\GW2VR.dll'
if(!(Test-Path -LiteralPath $target)){ "REFUSED: no $target. GW2VR is not installed there."; exit 2 }
$saved=Join-Path $Backup 'GW2VR.dll.before-rig'; $note="$saved.sha256"
New-Item -ItemType Directory -Force $Backup | Out-Null
if(IsRig $target){
  if(!(Test-Path -LiteralPath $saved)){ 'REFUSED: a rig is installed but no saved GW2VR.dll exists to go back to.'; exit 2 }
  'A rig is installed already. Replacing it, the saved GW2VR.dll stays as it is.'
} else {
  $now=Hash $target
  if((Test-Path -LiteralPath $saved) -and (Hash $saved) -ne $now){
    # The player's GW2VR.dll changed since the last save. Keep the older save under its hash.
    $old=Hash $saved
    Move-Item -LiteralPath $saved -Destination "$saved.$($old.Substring(0,8))" -Force
  }
  if(!(Test-Path -LiteralPath $saved)){
    Copy-Item -LiteralPath $target -Destination $saved
    if((Hash $saved) -ne $now){ 'REFUSED: the saved copy does not match. Nothing was changed.'; exit 3 }
    Set-Content -LiteralPath $note -Value $now -Encoding ascii
  }
}
Copy-Item -LiteralPath $Dll -Destination $target -Force
$rig=Hash $Dll
if((Hash $target) -ne $rig){ 'FAILED: the installed file does not match the rig. Run rig-remove.ps1.'; exit 3 }
"saved GW2VR.dll : $(Hash $saved)  $saved"
"rig installed   : $rig  $target"
'Remove it with rig-remove.ps1 before the owner plays.'
