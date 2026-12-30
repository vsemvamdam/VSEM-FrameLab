# CTest runs in the build directory. No capture privileges or GPU required.
$ErrorActionPreference='Stop'
$dir=Join-Path (Get-Location) 'qpc-fixture'
$null=New-Item -ItemType Directory -Path $dir -Force
$truth=Join-Path $dir 'truth.csv'
$sample=Join-Path $dir 'sample.csv'
$ref=Join-Path $dir 'reference.csv'
@(
 'QPC,Frequency,MsBetweenPresents,DelayMs,TimeInSeconds'
 '1040000,10000,2,0,4'
 '1050000,10000,10,8,5'
 '1060000,10000,18,16,6'
 '1070000,10000,35,33,7'
 '1080000,10000,102,100,8'
) | Set-Content -LiteralPath $truth -Encoding ASCII
@(
 'Stream,EndMs,PresentMs,Flags,Peak'
 '1,2900,3,0,0'
 '2,4000,2,0,0'
 '2,5000,10,4,1'
 '2,6000,18,32,1'
 '2,7000,35,0,1'
 '2,8000,102,0,1'
) | Set-Content -LiteralPath $sample -Encoding ASCII
@(
 'TimeInQPC,MsBetweenPresents'
 '1040000,2'
 '1050000,10'
 '1060000,18'
 '1070000,35'
 '1080000,102'
) | Set-Content -LiteralPath $ref -Encoding ASCII
$script=Join-Path $PSScriptRoot '../scripts/Measure-Bench.ps1'
$r=& $script -Truth $truth -Capture $sample -Origin 1000000 -Reference $ref
if($r.frames -ne 5 -or $r.lab_stream -ne 2 -or $r.lab_missing -or $r.lab_excluded -or
   $r.pm_missing -or $r.extra_peaks -or $r.lab_mae_median_ms -ne 0 -or $r.pm_mae_median_ms -ne 0){
   throw 'Failed QPC or primary stream check'
}
foreach($ms in 8,16,33,100){
 if($r."scheduled_$ms" -ne 1 -or $r."miss_$ms" -ne 0){throw "Missing $ms ms"}
}
$rows=Get-Content -LiteralPath $sample
$rows[3]='2,5000,10,2,0'
$rows[5]='2,7200,35,0,1'
$rows | Set-Content -LiteralPath $sample -Encoding ASCII
$r=& $script -Truth $truth -Capture $sample -Origin 1000000
if($r.lab_missing -ne 1 -or $r.lab_excluded -ne 1 -or $r.extra_peaks -ne 1 -or
   $r.miss_8 -ne 1 -or $r.miss_33 -ne 1){throw 'Failed QPC negative control'}
$runs=foreach($i in 1..3){
 [pscustomobject]@{run="$i-off";mean=2.0;p99=4.0;cpu_pct=0;peak_mb=0;lost=0}
 [pscustomobject]@{run="$i-on";mean=2.01;p99=4.2;cpu_pct=.05;peak_mb=70;lost=0}
}
$compare=Join-Path $PSScriptRoot '../scripts/Compare-Bench.ps1'
$paired=@(& $compare -Runs $runs)
if($paired.Count -ne 3 -or [math]::Abs($paired[0].delta_pct-.5) -gt .0001){throw 'Pair calculation failed'}
$csv=Join-Path $dir 'runs.csv'
$runs | Export-Csv -LiteralPath $csv -Encoding UTF8
$again=@(& $compare -Path $csv)
if($again.Count -ne 3 -or [math]::Abs($again[2].p99_delta_pct-5) -gt .0001){throw 'Pair reload failed'}
Write-Host 'PASS QPC, primary stream, dropped frames, focus, omissions, extra peaks'
