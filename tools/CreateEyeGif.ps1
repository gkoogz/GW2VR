# Forward and rear eye captures must have identical symmetric lens settings.
# Pass the path without -L.ppm and -R.ppm. Y is the top input row, zero based.
[CmdletBinding()]
param(
    [Parameter(Mandatory,Position=0)][string]$SourceBase,
    [Parameter(Mandatory,Position=1)][ValidateNotNullOrEmpty()][string]$Title,
    [Parameter(Mandatory,Position=2)][string]$OutputGif,
    [Parameter(Position=3)][Alias('CropWidth')][ValidateRange(0,16384)][int]$Width=0,
    [Parameter(Position=4)][Alias('CropHeight')][ValidateRange(0,16384)][int]$Height=0,
    [Parameter(Position=5)][Alias('CropY')][ValidateRange(-1,16384)][int]$Y=-1
)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$ffmpeg=(Get-Command ffmpeg.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
function Get-PpmGeometry([string]$Path) {
    $stream=[IO.File]::OpenRead($Path)
    try {
        $bytes=New-Object byte[] 2048
        $count=$stream.Read($bytes,0,$bytes.Length)
        $header=[Text.Encoding]::ASCII.GetString($bytes,0,$count) -replace '#[^\r\n]*',''
        if($header -notmatch '^P6\s+(\d+)\s+(\d+)\s+255\s'){throw "Expected an 8-bit binary PPM file at $Path"}
        return [int]$Matches[1],[int]$Matches[2]
    } finally { $stream.Dispose() }
}
$left=(Get-Item -LiteralPath "$SourceBase-L.ppm").FullName
$right=(Get-Item -LiteralPath "$SourceBase-R.ppm").FullName
$destination=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputGif)
if([IO.Path]::GetExtension($destination) -ne '.gif'){ throw 'OutputGif must name a .gif file.' }
if($Title -match '[\r\n]'){ throw 'Use a one-line GIF title.' }
$iw,$ih=Get-PpmGeometry $left
$rw,$rh=Get-PpmGeometry $right
if($iw -ne $rw -or $ih -ne $rh){throw 'Both eye dimensions must match.'}
if(!$Width){$Width=$iw}
if(!$Height){$Height=$ih}
$x=[int][Math]::Floor(($iw-$Width)/2)
if($Y -lt 0){$Y=[int][Math]::Floor(($ih-$Height)/2)}
if($Width -lt 320 -or $Width -gt $iw -or $Y -lt 0 -or $Height -lt 1 -or $Y+$Height -gt $ih){
    throw "Invalid crop for ${iw}x${ih}. Use at least 320 pixels of width and stay inside both captures."
}
$margin=[int][Math]::Max(14,[Math]::Round($Width*.027))
$label=[int][Math]::Max(14,[Math]::Min(22,[Math]::Round($Width*.020)))
$badge=[int][Math]::Ceiling($label*6.3)
$badgeX=$Width-$badge-$margin
$bar=[int][Math]::Ceiling($label*3.4)
$outH=$Height+$bar
$size=[int][Math]::Min([Math]::Round($label*1.22),[Math]::Floor(($badgeX-2*$margin)/(.64*$Title.Length)))
if($size -lt 12){throw 'Use a shorter title or a wider crop.'}
$font=Join-Path $env:WINDIR 'Fonts\segoeuib.ttf'
if(!(Test-Path -LiteralPath $font -PathType Leaf)){throw 'Segoe UI Bold is unavailable.'}
$textFile=Join-Path $PSScriptRoot ('eye-title-'+[guid]::NewGuid().ToString('N')+'.txt')
$fontArg=$font.Replace('\','/').Replace(':','\:')
$textArg=$textFile.Replace('\','/').Replace(':','\:')
$crop="format=rgb24,crop=${Width}:${Height}:${x}:${Y}:exact=1"
$titleFilter="drawtext=fontfile='$fontArg':textfile='$textArg':expansion=none:fontsize=${size}:fontcolor=0xEFF4F8:x=${margin}:y=${Height}+(${bar}-text_h)/2"
$eyeFilter="drawtext=fontfile='$fontArg':expansion=none:fontsize=${label}:fontcolor=0x74E3D2:x=${badgeX}+(${badge}-text_w)/2:y=${Height}+(${bar}-text_h)/2"
$filters=@(
    "[0:v]$crop[l]",
    "[1:v]$crop[r]",
    ("[l][r]concat=n=2:v=1:a=0,settb=1/100,setpts=N*40,pad=${Width}:${outH}:0:0:color=0x101B26,"+
    "drawbox=x=0:y=${Height}:w=iw:h=2:color=0x315257:t=fill,"+
    "drawbox=x=$($badgeX-5):y=$($Height+[int]($bar*.24)):w=2:h=$([int]($bar*.52)):color=0x345459:t=fill,"+
    "$titleFilter,$eyeFilter`:text='LEFT EYE':enable='eq(n,0)',$eyeFilter`:text='RIGHT EYE':enable='eq(n,1)',split[a][b]"),
    "[a]palettegen=max_colors=256:reserve_transparent=0:stats_mode=full[pal]",
    "[b][pal]paletteuse=dither=bayer:bayer_scale=3:new=0[out]"
) -join ';'
try {
    [IO.File]::WriteAllText($textFile,$Title,[Text.UTF8Encoding]::new($false))
    & $ffmpeg -hide_banner -loglevel error -nostdin -y -framerate 5/2 -i $left -framerate 5/2 -i $right -filter_complex $filters -map '[out]' -an -frames:v 2 -enc_time_base 1/100 -fps_mode passthrough -gifflags '-offsetting-transdiff' -loop 0 -final_delay 40 $destination
    if($LASTEXITCODE -ne 0){ throw "FFmpeg failed with exit code $LASTEXITCODE." }
    Get-Item -LiteralPath $destination | Select-Object FullName,Length
} finally {
    if(Test-Path -LiteralPath $textFile -PathType Leaf){ Remove-Item -LiteralPath $textFile }
}
