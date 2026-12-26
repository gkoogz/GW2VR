# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File D:\GW2VR\Claude\swarm\build.ps1 -Name <worktree> [-Targets A,B] [-Test <ctest regex>] [-Jobs 2]
# Builds D:\GW2VR\Claude\swarm\<Name> with Ninja into D:\GW2VR\Claude\swarm\out\<Name>.
# At most two builds / test runs happen at once on this PC (named semaphore). Low priority.
param([Parameter(Mandatory)][string]$Name,[string]$Targets='',[string]$Test='',[int]$Jobs=2)
$root='D:\GW2VR\Claude\swarm'; $src="$root\$Name"; $out="$root\out\$Name"
$bt='C:\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake'
$xr='<LOCAL-FOLDER>'
$sem=New-Object Threading.Semaphore(2,2,'Global\gw2vr-swarm-build')
# The pilot puts team\QUIET there while a recording depends on the speed of the game. A forgotten one counts for 4 minutes.
$quiet="$root\team\QUIET"; $waited=0
while((Test-Path $quiet) -and ((Get-Date)-(Get-Item $quiet).LastWriteTime).TotalMinutes -lt 4){ if(!$waited){'waiting for a quiet recording to end'}; Start-Sleep 5; $waited+=5 }
[void]$sem.WaitOne()
$code=0
# Leave most of the PC to the game while the owner is playing.
$threads=if(Get-Process Gw2-64 -ErrorAction SilentlyContinue){3}else{6}
try {
  (Get-Process -Id $PID).PriorityClass='BelowNormal'
  cmd /c "`"C:\BuildTools\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object { if($_ -match '^([^=]+)=(.*)$'){ Set-Item "env:$($matches[1])" $matches[2] } }
  $env:CMAKE_TLS_VERIFY='1'
  # Shaders are translated once for every tree (tools/ShaderCache.h). A release build sets GW2VR_FRESH_SHADERS=1.
  # Only trees whose tool knows the seal at the end of a stored shader may read the store; an older one would bake it in.
  $sealed=(Test-Path "$src\tools\ShaderCache.h") -and (Select-String -Path "$src\tools\ShaderCache.h" -Pattern 'last 64 characters' -Quiet)
  if($env:GW2VR_FRESH_SHADERS -ne '1' -and $sealed){ $env:GW2VR_SHADER_CACHE="$root\out\shader-cache" } else { Remove-Item env:GW2VR_SHADER_CACHE -ErrorAction SilentlyContinue }
  if(!(Test-Path "$out\build.ninja") -or $Targets -or !$Test){
    if(!(Test-Path "$out\build.ninja")){
      & "$bt\CMake\bin\cmake.exe" -S $src -B $out -G Ninja "-DCMAKE_MAKE_PROGRAM=$bt\Ninja\ninja.exe" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON "-DFETCHCONTENT_SOURCE_DIR_OPENXR=$xr" *> "$out-configure.log"
      if($LASTEXITCODE){ Get-Content "$out-configure.log" -Tail 30; exit 1 }
    }
    $t=@($Targets -split ',' | Where-Object {$_}); if(!$t){$t=@('all')}
    . "$root\source-id.ps1"; $id=Get-SourceId $Name
    if($t -contains 'all'){ Remove-Item "$out.built" -ErrorAction SilentlyContinue }
    & "$bt\Ninja\ninja.exe" -C $out -k 0 -j $threads @t *> "$out-build.log"; $code=$LASTEXITCODE
    Select-String -Path "$out-build.log" -Pattern 'error [A-Z]+\d+|FAILED:|fatal error' | Select-Object -First 30 | ForEach-Object Line
    if(!$code -and $t -contains 'all'){ $id | Set-Content "$out.built" -Encoding ascii } # test.ps1 asks for this
    "build exit $code"
  }
  if(!$code -and $Test){
    & "$bt\CMake\bin\ctest.exe" --test-dir $out --output-on-failure --timeout 300 -j $Jobs -R $Test *> "$out-test.log"; $code=$LASTEXITCODE
    Select-String -Path "$out-test.log" -Pattern 'Test +#|tests passed|Failed|Not Run' | ForEach-Object Line
    "test exit $code"
  }
} finally { [void]$sem.Release() }
exit $code
