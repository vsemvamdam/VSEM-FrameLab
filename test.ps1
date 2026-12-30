param([ValidateSet('Debug','Release','Both')][string]$Config='Both',[switch]$Build)
$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try{
 if($Build){& .\build.ps1 -Config $Config}
 foreach($mode in 'Debug','Release'){
  if($Config -notin @('Both',$mode)){continue}
  & ctest --preset ($mode.ToLowerInvariant())
  if($LASTEXITCODE){throw "CTest $mode failed"}
  $cli=".\build\win64\$mode\FrameLab-CLI.exe"
  & $cli self-check
  if($LASTEXITCODE){throw 'Self-check failed'}
  if(Get-Command python.exe -ErrorAction SilentlyContinue){
   & python.exe .\tests\independent.py $cli
   if($LASTEXITCODE){throw 'Independent check failed or Python 3.9+ unavailable'}
  }else{Write-Warning 'Python not found. Independent check skipped.'}
 }
}finally{Pop-Location}
