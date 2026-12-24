# Puts the saved GW2VR.dll back in place of the test rig and checks its hash.
# Only the coordinator runs this. It touches addons\GW2VR\GW2VR.dll and nothing else in the game folder.
#   powershell -NoProfile -ExecutionPolicy Bypass -File rig-remove.ps1
param([string]$Game='C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2',
      [string]$Backup='D:\GW2VR\Claude\backup-0.9.50.26\rig')
$ErrorActionPreference='Stop'
function Hash($file){ (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLower() }
function IsRig($file){ (Get-Item -LiteralPath $file).VersionInfo.FileDescription -like '*test rig*' }
if(Get-Process Gw2-64 -ErrorAction SilentlyContinue){ 'REFUSED: Gw2-64.exe is running. Close the game first.'; exit 2 }
$target=Join-Path $Game 'addons\GW2VR\GW2VR.dll'
$saved=Join-Path $Backup 'GW2VR.dll.before-rig'; $note="$saved.sha256"
if(!(Test-Path -LiteralPath $saved) -or !(Test-Path -LiteralPath $note)){ "REFUSED: no saved GW2VR.dll in $Backup."; exit 2 }
$want=(Get-Content -LiteralPath $note -Raw).Trim()
if((Hash $saved) -ne $want){ "REFUSED: the saved GW2VR.dll no longer has its recorded hash $want."; exit 3 }
if((Test-Path -LiteralPath $target) -and !(IsRig $target)){
  if((Hash $target) -eq $want){ "No rig installed. GW2VR.dll is the saved one: $want"; exit 0 }
  'REFUSED: the installed GW2VR.dll is neither the rig nor the saved one. Left alone.'; exit 2
}
Copy-Item -LiteralPath $saved -Destination $target -Force   # this replaces, and so deletes, the rig copy
$now=Hash $target
if($now -ne $want){ "FAILED: installed $now, wanted $want. Copy $saved over $target by hand."; exit 3 }
"restored GW2VR.dll : $now  $target"
'The rig is gone from the game folder.'
