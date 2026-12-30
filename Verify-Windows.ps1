# Windows PowerShell 5.1+ or PowerShell 7. Run from the extracted portable folder.
[CmdletBinding()]
param([switch]$CheckFiles,[switch]$Pairs,[switch]$BenchOnly,[switch]$Detailed,[string]$ResultsRoot,[switch]$Full,[switch]$Quick,[switch]$ElevateCollector,[switch]$Defender,
      [string]$PresentMon)
$ErrorActionPreference='Stop'
if(!$PresentMon){$PresentMon=Join-Path $PSScriptRoot '..\Reference\PresentMon-2.3.1-x64.exe'}
$csvOptions=@{}
if($PSVersionTable.PSVersion.Major -lt 6){$csvOptions.NoTypeInformation=$true}
$cli=Join-Path $PSScriptRoot 'FrameLab-CLI.exe'
$bench=Join-Path $PSScriptRoot 'FrameLab-Bench.exe'
$tests=Join-Path $PSScriptRoot 'FrameLab-Tests.exe'
$measure=Join-Path $PSScriptRoot 'scripts/Measure-Bench.ps1'
$demo=Join-Path $PSScriptRoot 'examples/Demo.json'
$manifest=Join-Path $PSScriptRoot 'SHA256SUMS.txt'
function Test-ReleaseFiles {
 $expected=@('FrameLab-CLI.exe','FrameLab-Bench.exe','FrameLab-Collector.exe','FrameLab-Tests.exe','VSEM-FrameLab.exe','scripts/Measure-Bench.ps1','scripts/Compare-Bench.ps1','scripts/compare_presentmon.py','scripts/compare_game_runs.py','scripts/compare_game_versions.py','examples/Demo.json','Verify-Windows.ps1')
 $seen=@{}
 foreach($s in Get-Content -LiteralPath $manifest){
  if($s -notmatch '^([0-9a-fA-F]{64})  ([A-Za-z0-9_][A-Za-z0-9_./ -]*)$' -or $s.Contains('..')) {throw 'Unsafe checksum list'}
  $want=$Matches[1];$file=$Matches[2]
  if ($seen.ContainsKey($file)) {throw "Duplicate manifest entry $file"}
  $seen[$file]=$true
  if((Get-FileHash -LiteralPath (Join-Path $PSScriptRoot $file) -Algorithm SHA256).Hash -ne $want){throw "Checksum error $file"}
 }
 foreach($file in $expected){if(!$seen.ContainsKey($file)){throw "Missing manifest entry $file"}}
 foreach($path in $cli,$bench,$tests,$measure,$demo){if(!(Test-Path -LiteralPath $path -PathType Leaf)){throw "Missing file $path"}}
 Write-Host "PASS portable files and hashes ($($seen.Count))"
}
Test-ReleaseFiles
if($CheckFiles){return}
if ($env:OS -ne 'Windows_NT' -or ![Environment]::Is64BitOperatingSystem){throw 'Windows x64 required'}
if(!$ResultsRoot){$ResultsRoot=Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'VSEM-FrameLab'}
$dest=Join-Path ($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($ResultsRoot)) ('Checks-'+(Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
$null=New-Item -Path $dest -ItemType Directory -Force
$log=Join-Path $dest 'status.txt'
function Write-Check($msg){Write-Host $msg;Add-Content -LiteralPath $log -Encoding UTF8 -Value $msg}
function Assert-Native($what){if($LASTEXITCODE -ne 0){throw "$what exit $LASTEXITCODE"}}
function Trace-List { @(& "$env:SystemRoot\System32\logman.exe" query -ets 2>$null | Where-Object {$_ -match 'VSEM\.(Present|System|Reference)\.'}) }
function Lab-Children { @(Get-Process -Name FrameLab-Collector,FrameLab-Bench,FrameLab-CLI -ErrorAction SilentlyContinue | ForEach-Object {$_.Id}) }
function Run-Bench([string]$id,[bool]$on,[int]$sec,[bool]$pm=$false,[bool]$detail=$false){
 Write-Check "RUN $id   capture=$on   seconds=$sec"
 $truth=Join-Path $dest "$id-bench.csv"
 $path=Join-Path $dest "$id-lab.csv"
 $reference=Join-Path $dest "$id-pm.csv"
 $benchArgs="$sec `"$truth`""
 if($on){$benchArgs+=' --wait-capture'}
 $b=Start-Process -PassThru -FilePath $bench -ArgumentList $benchArgs
 $ref=$null
 $sync=0
 $lines=@()
 try{
  if ($on){
   $ready=$null
   for($i=0;$i -lt 200 -and !$b.HasExited;$i++){
    try{$ready=[Threading.EventWaitHandle]::OpenExisting("Local\VSEM.FrameLab.Bench.$($b.Id)");break}
    catch [Threading.WaitHandleCannotBeOpenedException]{Start-Sleep -Milliseconds 20}
   }
   if(!$ready){throw 'Bench synchronization unavailable'}
   $ready.Dispose()
  }
  if ($pm){
   $sa='--process_id '+$b.Id+' --session_name VSEM.Reference.'+[guid]::NewGuid().ToString('N')+' --output_file "'+$reference+'" --v1_metrics --qpc_time --no_track_input --no_console_stats --terminate_on_proc_exit --timed '+($sec+240)+' --terminate_after_timed'
   $ref=Start-Process -FilePath $PresentMon -ArgumentList $sa -PassThru -WindowStyle Hidden
  }
  if($on){
   $cliArgs=@('capture',[string]$b.Id,[string]($sec+4),$path,'--bench-sync')
   if($detail){$cliArgs+='--full'}
   if($ElevateCollector){$cliArgs+='--elevate'}
   $lines=@(& $cli @cliArgs)
   Assert-Native "capture $id"
   $wakeLine=$lines | Where-Object {$_ -match '^packet_wakes='} | Select-Object -First 1
   if($wakeLine){Write-Check "$id $wakeLine"}
   $syncLine=$lines | Where-Object {$_ -match '^bench_origin='} | Select-Object -First 1
   if(!$syncLine){throw 'Missing capture clock'}
   $sync=[double]($syncLine -split '=')[1]
  }
 }finally{
  if($on -and !$b.HasExited){
   try{
    $cancel=[Threading.EventWaitHandle]::OpenExisting("Local\VSEM.FrameLab.Bench.$($b.Id).Cancel")
    $null=$cancel.Set()
    $cancel.Dispose()
   }catch [Threading.WaitHandleCannotBeOpenedException]{}
  }
  if(!$b.WaitForExit(($sec+10)*1000)){throw "Bench timeout. Check $($b.Id) manually."}
  if($ref -and !$ref.WaitForExit(15000)){throw 'Reference timeout'}
 }
 if($b.ExitCode -ne 0){throw "D3D bench exit $($b.ExitCode)"}
 if($pm -and ($ref.ExitCode -ne 0 -or !(Test-Path -LiteralPath $reference))){throw 'PresentMon reference failed. Check ETW rights.'}
 $params=@{Truth=$truth}
 if($on){$params.Capture=$path;$params.Origin=$sync}
 if($pm){$params.Reference=$reference}
 $stats=& $measure @params
 $obj=[ordered]@{run=$id;capture=$on;mean=$stats.mean;p99=$stats.p99;cpu_pct=0;peak_mb=0;lost=0;kernel=0;coverage=0;startup=0}
 if($on){
  $line=$lines | Where-Object {$_ -match '^cpu_pct='} | Select-Object -First 1
  if(!$line){throw 'No resource counters'}
  foreach($field in $line.Split(' ')){$pair=$field.Split('=');$obj[$pair[0]]=[double]::Parse($pair[1],[Globalization.CultureInfo]::InvariantCulture)}
  if($obj.lost -gt 0){Write-Check "FAIL $id lost events"}
  if($detail -and $obj.kernel -ne 0){Write-Check "FAIL system trace $($obj.kernel)"}
  $missed=$stats.miss_8+$stats.miss_16+$stats.miss_33+$stats.miss_100
  $scheduled=$stats.scheduled_8+$stats.scheduled_16+$stats.scheduled_33+$stats.scheduled_100
  Write-Check "$id matched $($stats.frames-$stats.lab_missing)/$($stats.frames) peaks $($scheduled-$missed)/$scheduled extra $($stats.extra_peaks) lost $($obj.lost) startup $($obj.startup)"
  if(!$scheduled -or $missed){Write-Check "FAIL $id missed scheduled delays"}
  if($pm -and $stats.pm_missing -gt .05*$stats.frames){Write-Check "FAIL $id over 5% unmatched reference"}
  if(($stats.lab_missing+$stats.lab_excluded) -gt .05*$stats.frames){Write-Check "FAIL $id over 5% unmatched. Check focus, trace and clock."}
 }
 $stats|ConvertTo-Json|Set-Content -LiteralPath (Join-Path $dest "$id-match.json") -Encoding UTF8
 [pscustomobject]$obj
}
try{
 Write-Check "Output $dest"
 Write-Check 'PASS portable hashes'
 if($Defender){
  $mp=Join-Path $env:ProgramFiles 'Windows Defender/MpCmdRun.exe'
  if(Test-Path -LiteralPath $mp){& $mp -Scan -ScanType 3 -File $PSScriptRoot -DisableRemediation;Assert-Native 'Defender';Write-Check 'PASS local Defender scan'}
  else{Write-Check 'NOT TESTED Defender unavailable'}
 }else{Write-Check 'NOT TESTED antivirus. Use -Defender on offline PC.'}
 & $tests;Assert-Native 'tests'
 & $cli self-check | Tee-Object -FilePath (Join-Path $dest 'local-hardware.txt');Assert-Native 'self-check'
 $replay=Join-Path $dest 'demo.json'
 & $cli analyze $demo $replay;Assert-Native 'replay'
 & $cli analyze $replay;Assert-Native 'reopen'
 Write-Check 'PASS offline tests and JSON replay'
 if($Quick -or $Full -or $Pairs -or $Detailed -or $BenchOnly){
  $before=@(Trace-List);$beforeP=@(Lab-Children)
  if($before.Count -or $beforeP.Count){throw 'Other FrameLab activity. Finish it first.'}
  Write-Check 'Keep the DirectX window focused. No game is started.'
  $rows=@()
  try{
   if($BenchOnly){
    $rows+=Run-Bench 'offline' $false 15
    $truth=Join-Path $dest 'offline-bench.csv'
    $replay=Join-Path $dest 'offline-replay.json'
    & $cli analyze $truth $replay
    Assert-Native 'DirectX QPC replay'
    $expected=@(Import-Csv -LiteralPath $truth | Where-Object {[int]$_.DelayMs -gt 0})
    $data=Get-Content -LiteralPath $replay -Raw | ConvertFrom-Json
    $indices=@($data.episodes | ForEach-Object {[int]$_[1]})
    $k=0
    $hits=0
    foreach($f in (Import-Csv -LiteralPath $truth)){
     if([int]$f.DelayMs -and $indices -contains $k){$hits++}
     $k++
    }
    if($hits -ne $expected.Count -or !$hits){Write-Check "FAIL QPC replay peaks $hits/$($expected.Count)"}
    else{Write-Check "PASS DirectX QPC replay peaks $hits/$($expected.Count) without ETW"}
   }
   if($Quick -or $Full){$rows+=Run-Bench 'smoke' $true 15}
   if($Full -or $Pairs){
    foreach($key in '1-off','1-on','2-on','2-off','3-off','3-on'){
     $rows+=Run-Bench $key ($key.EndsWith('-on')) 30
     $rows|Export-Csv -LiteralPath (Join-Path $dest 'runs.csv') @csvOptions -Encoding UTF8
    }
    $pairRows=@(& (Join-Path $PSScriptRoot 'scripts/Compare-Bench.ps1') -Runs $rows)
    $pairRows|Export-Csv -LiteralPath (Join-Path $dest 'pairs.csv') @csvOptions -Encoding UTF8
    foreach($field in 'delta_pct','p99_delta_pct','cpu_pct','peak_mb','lost'){
     $vals=$pairRows|Measure-Object -Property $field -Minimum -Maximum -Average
     Write-Check "$field mean=$($vals.Average) min=$($vals.Minimum) max=$($vals.Maximum)"
     if(($field -eq 'cpu_pct' -and $vals.Average -gt 1) -or ($field -eq 'peak_mb' -and $vals.Maximum -gt 200) -or ($field -eq 'delta_pct' -and $vals.Average -ge 2)){Write-Check "FAIL target $field"}
    }
   }
   if($Full -and (Test-Path -LiteralPath $PresentMon)){
     if((Get-FileHash -LiteralPath $PresentMon -Algorithm SHA256).Hash -ne '364e5d98d4d134bd54dd25c22ed2ca2f4883f8bc3ed6502bee0c151e3436d30c'){throw 'Unexpected reference hash'}
     try{$rows+=Run-Bench 'reference' $true 30 $true}catch{Write-Check "FAIL reference $_"}
   }elseif($Full){Write-Check 'NOT TESTED PresentMon reference missing'}
   if($Full -or $Detailed){
    try{$rows+=Run-Bench 'detail' $true 25 $false $true}catch{Write-Check "FAIL detailed $_"}
   }
   if($Full){
    $rows+=Run-Bench 'stability' $true 900
   }
  }finally{
   if($rows.Count){$rows|Export-Csv -LiteralPath (Join-Path $dest 'runs.csv') @csvOptions -Encoding UTF8}
   Start-Sleep -Seconds 3
   $orphan=@(Trace-List);$remaining=@(Lab-Children)
   if($orphan.Count -or $remaining.Count){Write-Check 'FAIL check remaining processes and ETW sessions. No sessions stopped by script.'}
   elseif($LASTEXITCODE -eq 0){Write-Check 'PASS no visible FrameLab processes or traces'}
   else{Write-Check 'NOT TESTED ETW inventory requires permission'}
  }
 }else{Write-Check 'NOT TESTED DirectX, resource use and ETW. Use -BenchOnly for QPC replay or -Quick for live capture.'}
 Write-Check 'Manual checks: see docs/Windows.md. No screenshots or uploads generated by this script.'
 if(Select-String -Path $log -Pattern '^FAIL' -Quiet){throw 'Check failed. Review status.txt'}
}catch{Write-Check "FAIL $_";throw}
