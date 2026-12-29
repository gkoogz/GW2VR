# Developer packaging, run from an x64 Visual Studio developer shell.
# The destination can run on a clean PC without PowerShell or a compiler.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Build,
    [Parameter(Mandatory)][string]$Bundle
)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
if(Test-Path -LiteralPath $Bundle) { throw 'Choose a new destination.' }
$bin=(Resolve-Path -LiteralPath $Build).Path
$compiler=(Get-Command cl.exe -CommandType Application).Source
# Explicit names. Do not collect a build tree, paths from CTest, game files,
# private logs, diagnostics, shader caches or source captures.
$hostFiles=@('GW2VRProxyTest.dll','GW2VRProxy.dll','HostProbe.dll','OtherLoader.dll',
             'standalone\GW2VR.dll','GoodRender.dll')
$checks=[ordered]@{
    'Installer payload'    = @('installer\GW2VR-Setup.exe','/verify','/quiet')
    'DirectX exports'      = @('StandaloneTests.exe','roles') + $hostFiles
    'Standalone host'      = @('StandaloneTests.exe','shipped') + $hostFiles
    'Window and swap chain'= @('ClientAspectTests.exe')
    'Scene after resize'   = @('WorldTransitionTests.exe','--warp','--source-layout')
    'Menus and DPI'        = @('UxTests.exe')
    'Resolution settings'  = @('EyeResolutionTests.exe')
    'Fixed and Orbit'      = @('WalkAnchorTests.exe')
    'Frame transfer'       = @('BridgeTests.exe','--warp')
    'Map handoff'          = @('MaterialTests.exe','--map-handoff')
    'Desktop windows'      = @('PaneBoardTests.exe')
    'Window placement'     = @('PanePlaceTests.exe')
    'Ground pointer'       = @('GroundDropTests.exe')
    'Mouse handoff'        = @('MouseHandoffTests.exe')
    'Camera turns'         = @('StrafeTests.exe','--display')
    'Dragging after pause' = @('StrafeTests.exe','--pause')
    'Left drag'            = @('StrafeTests.exe','--left')
    'Color transfer'       = @('LitStereoTests.exe','--display-codes')
    '1080p HUD and ray'    = @('LitStereoTests.exe','--client-1080')
    '1440p HUD and ray'    = @('LitStereoTests.exe','--client-sweep')
    '4K UHD HUD and ray'   = @('LitStereoTests.exe','--client-4k')
}
$files=@('installer\LICENSES.txt')+$hostFiles
foreach($case in $checks.Values) { $files+=$case[0] }
$files=@($files | Sort-Object -Unique)
$items=[ordered]@{}
foreach($name in $files) {
    $path=Join-Path $bin $name
    if($name -eq 'GoodRender.dll') { $path=Join-Path $PSScriptRoot '..\third_party\good_render\bin\GoodRender.dll' }
    $items[$name]=(Get-Item -LiteralPath $path).FullName
}
$version=(Get-Item -LiteralPath $items['standalone\GW2VR.dll']).VersionInfo.FileVersion
if($version -notmatch '^\d+\.\d+\.\d+\.\d+$') { throw 'Unversioned player' }
# Keep build intermediates with the rest of the build, outside the kit.
$scratch=New-Item -ItemType Directory -Force -Path (Join-Path $bin 'WindowsCheckFiles')
$header=@("constexpr char version[]=""$version"";",'constexpr File files[]={')
$list=foreach($name in $files) {
    $hash=(Get-FileHash -LiteralPath $items[$name] -Algorithm SHA256).Hash
    $header+='    {LR"('+ $name +')","'+ $hash +'"},'
    "$hash  $name"
}
$header+='};','constexpr Check checks[]={'
foreach($label in $checks.Keys) {
    $case=$checks[$label]
    $values=@(foreach($arg in ($case | Select-Object -Skip 1)) {
        if($arg -in $hostFiles) { '"@/'+$arg+'"' } else { $arg }
    })
    $header+='    {"'+$label+'",LR"('+$case[0]+')",LR"('+($values -join ' ')+')"},'
}
$header+='};'
Set-Content -LiteralPath (Join-Path $scratch.FullName 'WindowsCheckFiles.h') -Value $header -Encoding ascii
Push-Location -LiteralPath $scratch.FullName
try {
    & $compiler /nologo /MT /W4 /WX /std:c++20 /EHsc /O2 /I. (Join-Path $PSScriptRoot 'WindowsCheck.cpp') bcrypt.lib advapi32.lib
    if($LASTEXITCODE) { throw "WindowsCheck build failed ($LASTEXITCODE)" }
} finally { Pop-Location }
$exe=Join-Path $scratch.FullName 'WindowsCheck.exe'
$items['WindowsCheck.exe']=$exe
$list+=((Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash+'  WindowsCheck.exe')
$out=New-Item -ItemType Directory -Path $Bundle
foreach($sub in 'installer','standalone') {
    $null=New-Item -ItemType Directory -Path (Join-Path $out.FullName $sub)
}
foreach($name in $items.Keys) {
    Copy-Item -LiteralPath $items[$name] -Destination (Join-Path $out.FullName $name)
}
Set-Content -LiteralPath (Join-Path $out.FullName 'checksums.sha256') -Value $list -Encoding ascii
@(
    "GW2VR $version - Windows 10 and 11 x64 tests"
    'Extract the whole kit into a short writable folder. Run WindowsCheck.exe.'
    'Keep this folder separate from your game. No installation or headset is needed.'
    'The checks use software rendering and can take several minutes.'
    'Read summary.txt in the new check folder. Nothing is uploaded.'
    'The installer in the installer subfolder is only used to verify the payload.'
) | Set-Content -LiteralPath (Join-Path $out.FullName 'README.txt') -Encoding ascii
Write-Output "Packed $($checks.Count) tests for GW2VR $version."
