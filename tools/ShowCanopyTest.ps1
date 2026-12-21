# Make a comparison from the standalone D3D11 test's own render targets.
# Each pose has two consecutive frames. Centre both passes on the optical
# axis of that eye. These offsets never depend on the measured scene.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Directory,
    [Parameter(Mandatory)][string]$OutputGif
)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$ffmpeg=(Get-Command ffmpeg.exe -CommandType Application | Select-Object -First 1).Source
$output=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputGif)
if([IO.Path]::GetExtension($output) -ne '.gif' -or (Test-Path -LiteralPath $output)){
    throw 'Choose a new .gif path'
}
$frames=@('source','control','split') | ForEach-Object {
    $file=Get-Item -LiteralPath (Join-Path $Directory "$_.rgba")
    $count=if($_ -eq 'source'){1}else{24}
    if($file.Length -ne 500*300*4*$count){throw "Incomplete raw image sequence in $file"}
    $file.FullName
}
$axes=Get-Content -LiteralPath (Join-Path $Directory 'axes.tsv')
if($axes.Count -ne 2){throw 'Missing eye projection data'}
$origin=foreach($line in $axes) {
    $pair=$line.Split([char]9)
    if($pair.Length -ne 2){throw 'Invalid optical centre'}
    $x=[int][Math]::Round([double]::Parse($pair[0],[cultureinfo]::InvariantCulture))-172
    $y=[int][Math]::Round([double]::Parse($pair[1],[cultureinfo]::InvariantCulture))-64
    if($x -lt 0 -or $x -gt 156 -or $y -lt 0 -or $y -gt 60){throw 'Optical centre outside the comparison crop'}
    [pscustomobject]@{x=$x;y=$y}
}
$crop="format=rgb24,crop=344:240:'if(mod(n,2),$($origin[1].x),$($origin[0].x))':'if(mod(n,2),$($origin[1].y),$($origin[0].y))'"
$font=(Get-Item -LiteralPath (Join-Path $env:WINDIR 'Fonts\segoeuib.ttf')).FullName.Replace('\','/').Replace(':','\:')
$headline="drawtext=fontfile='$font':expansion=none:fontsize=17:fontcolor=0xEEF4FA"
$note="drawtext=fontfile='$font':expansion=none:fontsize=14:fontcolor=0xAEC1D4"
$eye="drawtext=fontfile='$font':expansion=none:fontsize=15:fontcolor=0x6AE1D3"
$filters=@(
    '[0:v]format=rgb24,crop=380:300:60:0,scale=304:240:flags=area,loop=loop=23:size=1:start=0,setpts=N/(4*TB)[source]',
    "[1:v]${crop}[control]",
    "[2:v]${crop}[restored]",
    ("[source][control][restored]xstack=inputs=3:layout=0_0|320_0|680_0:shortest=1:fill=0x101D2B,"+
     "pad=1056:320:16:44:color=0x101D2B,"+
     "$($headline):text='Desktop camera':x=16:y=14,"+
     "$($headline):text='Eye without leaf geometry':x=336:y=14,"+
     "$($headline):text='Eye with leaf geometry':x=696:y=14,"+
     "$($note):text='Synthetic Direct3D test     /     12 head poses     /     Cropped to align optical axes':x=16:y=294,"+
     "$($eye):text='LEFT EYE':x=w-tw-16:y=294:enable='not(mod(n,2))',"+
     "$($eye):text='RIGHT EYE':x=w-tw-16:y=294:enable='mod(n,2)',split[show][colors]"),
    '[colors]palettegen=stats_mode=full[palette]',
    '[show][palette]paletteuse=dither=none[out]'
) -join ';'
$raw='-f','rawvideo','-pixel_format','rgba','-video_size','500x300','-framerate','4'
& $ffmpeg -nostdin -hide_banner -loglevel error -n @raw -i $frames[0] @raw -i $frames[1] @raw -i $frames[2] -filter_complex_threads 1 -filter_complex $filters -map '[out]' -an -frames:v 24 -fps_mode passthrough -loop 0 -final_delay 25 $output
if($LASTEXITCODE){throw 'Could not encode the test comparison'}
Get-Item -LiteralPath $output | Select-Object FullName,Length
