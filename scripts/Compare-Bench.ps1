# Consume typed results from Run-Bench or reload runs.csv on the same PC.
[CmdletBinding(DefaultParameterSetName='Typed')]
param(
 [Parameter(Mandatory,ParameterSetName='Typed')][object[]]$Runs,
 [Parameter(Mandatory,ParameterSetName='File')][string]$Path
)
$ErrorActionPreference='Stop'
if($Path){
 $Runs=@(Import-Csv -LiteralPath $Path)
 foreach($row in $Runs){
  foreach($name in 'mean','p99','cpu_pct','peak_mb','lost'){
   $row.$name=[double]::Parse($row.$name,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::CurrentCulture)
  }
 }
}
foreach($i in 1..3){
 $off=@($Runs | Where-Object run -eq "$i-off")
 $on=@($Runs | Where-Object run -eq "$i-on")
 if($on.Count -ne 1 -or $off.Count -ne 1 -or $off[0].mean -le 0 -or $off[0].p99 -le 0){
  throw "Incomplete or duplicate pair $i"
 }
 $a=$off[0]
 $b=$on[0]
 [pscustomobject]@{
  pair=$i
  delta_pct=100*($b.mean/$a.mean-1)
  p99_delta_pct=100*($b.p99/$a.p99-1)
  cpu_pct=$b.cpu_pct
  peak_mb=$b.peak_mb
  lost=$b.lost
 }
}
