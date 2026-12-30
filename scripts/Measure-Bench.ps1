param([Parameter(Mandatory)][string]$Truth,[string]$Capture,[double]$Origin=0,[string]$Reference)
$ErrorActionPreference='Stop'
$ci=[Globalization.CultureInfo]::InvariantCulture
function Number($v) { [double]::Parse($v, $ci) }
function Read-Qpc([string]$value) {
 [long]$ticks=0
 if(![long]::TryParse($value,[Globalization.NumberStyles]::None,$ci,[ref]$ticks)){
  throw 'Expected integer QPC ticks'
 }
 return $ticks
}
function Get-Median([double[]]$values) {
 if (!$values.Count) { return $null }
 [array]::Sort($values)
 return ($values[[int][math]::Floor(($values.Length-1)/2)]+$values[[int][math]::Floor($values.Length/2)])/2
}
$frames=@(Import-Csv -LiteralPath $Truth)
if (!$frames.Count) {throw 'Bench did not produce intervals'}
$hz=Number $frames[0].Frequency
$stable=@($frames | Where-Object { (Number $_.TimeInSeconds) -ge 4 })
[double[]]$ms=@($stable | ForEach-Object { Number $_.MsBetweenPresents })
if (!$ms.Count) {throw 'Too short'}
[array]::Sort($ms)
$result=[ordered]@{mean=($ms | Measure-Object -Average).Average; p99=$ms[[math]::Ceiling($ms.Count*.99)-1];frames=$ms.Count}
if ($Capture) {
 # The first observed swap chain can disappear before it produces any intervals.
 $all=@(Import-Csv -LiteralPath $Capture)
 $counts=@{}
 $main=0
 $best=0
 foreach($row in $all){
  if(([int]$row.Flags -band 155) -ne 0){continue}
  $stream=[int]$row.Stream
  $counts[$stream]++
  if($counts[$stream] -gt $best){$main=$stream;$best=$counts[$stream]}
 }
 if(!$main){throw 'No valid foreground intervals in capture'}
 $result['lab_stream']=$main
 $samples=@($all | Where-Object {[int]$_.Stream -eq $main})
 $loops=@(@{prefix='lab';samples=$samples})
 if ($Reference) {
  $pmRows=@(Import-Csv -LiteralPath $Reference)
  if(!$pmRows.Count){throw 'No pm data'}
  $fields=$pmRows[0].PSObject.Properties.Name
  if($fields -contains 'QPCTime'){$clock='QPCTime'}
  elseif($fields -contains 'TimeInQPC'){$clock='TimeInQPC'}
  else{throw 'Expected QPCTime or TimeInQPC in reference'}
  # Dropped still describes a Present. Never fill gaps from a different chain or PID.
  $chains=@{}
  $primary=$null
  $best=0
  foreach($row in $pmRows){
   if([string]$row.MsBetweenPresents -in @('','NA','N/A')){continue}
   $key="$($row.ProcessID)/$($row.SwapChainAddress)"
   if(!$chains.ContainsKey($key)){$chains[$key]=[Collections.Generic.List[object]]::new()}
   $chain=$chains[$key]
   $chain.Add($row)
   if($chain.Count -gt $best){$primary=$chain;$best=$chain.Count}
  }
  $loops+=@{prefix='pm';samples=$primary}
 }
 foreach ($loop in $loops) {
  $prefix=$loop.prefix
  $times=[Collections.Generic.List[double]]::new()
  $deltas=[Collections.Generic.List[double]]::new()
  $peaks=[Collections.Generic.List[double]]::new()
  $flags=[Collections.Generic.List[int]]::new()
  foreach($row in $loop.samples) {
   if($prefix -eq 'lab'){
    $q=$Origin+(Number $row.EndMs)*$hz/1000
    $deltas.Add((Number $row.PresentMs))
    $flags.Add([int]$row.Flags)
    if([int]$row.Peak){$peaks.Add($q)}
   } else {
    $q=Read-Qpc $row.$clock
    $deltas.Add((Number $row.MsBetweenPresents))
   }
   # The nearest-neighbour search advances only on strictly increasing timestamps.
   if($times.Count -and $q -le $times[$times.Count-1]){throw "Non-increasing $prefix timestamps"}
   $times.Add($q)
  }
  if (!$times.Count) {throw "No $prefix data"}
  $idx=0
  $lastMatch=-1
  if($prefix -eq "lab"){$result["lab_excluded"]=0}
  $errors=[Collections.Generic.List[double]]::new()
  $scheduled=[Collections.Generic.List[double]]::new()
  $result[$prefix+'_missing']=0
  if ($prefix -eq 'lab') {foreach ($delay in 8,16,33,100){$result['scheduled_'+$delay]=0;$result['miss_'+$delay]=0}}
  $previous=$null
  foreach($f in $stable){
   $q=Read-Qpc $f.QPC
   if($null -ne $previous -and $q -le $previous){throw 'Non-increasing bench timestamps'}
   $previous=$q
   while ($idx+1 -lt $times.Count -and [math]::Abs($times[$idx+1]-$q) -lt [math]::Abs($times[$idx]-$q)){$idx++}
   if ($idx -eq $lastMatch -or [math]::Abs($times[$idx]-$q) -gt .00075*$hz){$result[$prefix+'_missing']++}
   else {
    $lastMatch=$idx
    $errors.Add([math]::Abs($deltas[$idx]-(Number $f.MsBetweenPresents)))
    if($prefix -eq 'lab' -and ($flags[$idx] -band 155)){$result['lab_excluded']++}
   }
   $delay=[int]$f.DelayMs
   if($delay -and $prefix -eq 'lab'){
    $scheduled.Add($q)
    $result['scheduled_'+$delay]++
    $found=$false
    foreach($p in $peaks){if([math]::Abs($p-$q) -le .00075*$hz){$found=$true;break}}
    if(!$found -and $prefix -eq 'lab'){$result['miss_'+$delay]++}
   }
  }
  $result[$prefix+'_mae_median_ms']=Get-Median $errors.ToArray()
  if($prefix -eq 'lab'){
   $result['extra_peaks']=0
   foreach ($p in $peaks){
    if($p -lt (Number $stable[0].QPC)){continue}
    $found=$false
    foreach($q in $scheduled){if([math]::Abs($p-$q) -le .00075*$hz){$found=$true;break}}
    if(!$found){$result['extra_peaks']++}
   }
  }
 }
}
[pscustomobject]$result
