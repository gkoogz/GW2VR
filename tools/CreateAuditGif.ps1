[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Take,
    [Parameter(Mandatory)][ValidateRange(0,999)][int]$Pose,
    [Parameter(Mandatory)][string]$OutputGif,
    [ValidateRange(256,1600)][int]$Height=680
)
# Alternate the two recorded eye buffers only in the angular region
# they share. A pixel-aligned crop alone confuses asymmetric optical
# centres with binocular disparity.
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$root=(Get-Item -LiteralPath $Take).FullName
$rows=@(Get-Content -LiteralPath "$root/eyes.tsv" | Where-Object { $_ -match "^$Pose " })
if($rows.Length -ne 2){throw 'Expected a unique left/right pair.'}
$l=[double[]]($rows[0] -split '\s+')
$r=[double[]]($rows[1] -split '\s+')
if($l[1] -ne 0 -or $r[1] -ne 1 -or $l[2] -ne $r[2]){throw 'Capture ID or eye index mismatch.'}
foreach($i in 10..13){if([math]::Abs($l[$i]-$r[$i]) -gt .00001){throw 'Canted headsets require a ray transform.'}}
$left=[Math]::Max($l[17],$r[17])
$right=[Math]::Min($l[18],$r[18])
$bottom=[Math]::Max($l[19],$r[19])
$top=[Math]::Min($l[20],$r[20])
if($left -ge $right -or $bottom -ge $top){throw 'Eye frusta do not intersect.'}
$width=[int][math]::Round($Height*($right-$left)/($top-$bottom))
$font=($env:WINDIR+'\Fonts\segoeuib.ttf').Replace('\','/').Replace(':','\:')
function Get-RayFilter([double[]]$Eye,[string]$Label) {
    $x0=($left-$Eye[17])/($Eye[18]-$Eye[17])
    $y0=($Eye[20]-$top)/($Eye[20]-$Eye[19])
    $xs=($right-$left)/($Eye[18]-$Eye[17])
    $ys=($top-$bottom)/($Eye[20]-$Eye[19])
    $crop="format=rgb24,crop=w=round(iw*$xs):h=round(ih*$ys):x=round(iw*$x0):y=round(ih*$y0):exact=1"
    $scale="scale=$width`:$Height`:flags=lanczos,setsar=1"
    $badge="drawbox=x=12:y=12:w=29:h=29:color=0x101d29@0.85:t=fill,drawtext=fontfile='$font':text='$Label':fontsize=19:fontcolor=white:x=26-text_w/2:y=26-text_h/2"
    return "$crop,$scale,$badge"
}
$lensLeft=Get-RayFilter $l 'L'
$lensRight=Get-RayFilter $r 'R'
$filters="[0:v]${lensLeft}[l];[1:v]${lensRight}[r];[l][r]concat=n=2:v=1:a=0,settb=1/100,setpts=N*48,split[a][b];[a]palettegen=max_colors=256:reserve_transparent=0:stats_mode=full[p];[b][p]paletteuse=dither=bayer:bayer_scale=3:new=0[out]"
$id=$Pose.ToString('D2')
$dest=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputGif)
if([io.path]::GetExtension($dest) -ne '.gif'){throw 'Expected a gif path.'}
& ffmpeg.exe -loglevel error -hide_banner -nostdin -y -framerate 25/12 -i "$root/$id-0-final.ppm" -framerate 25/12 -i "$root/$id-1-final.ppm" -filter_complex_threads 2 -filter_complex $filters -map '[out]' -an -frames:v 2 -enc_time_base 1/100 -fps_mode passthrough -gifflags '-offsetting-transdiff' -loop 0 -final_delay 48 $dest
if($LASTEXITCODE){throw "Eye encode failed."}
Get-Item -LiteralPath $dest | Select-Object Name,Length
