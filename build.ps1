param([ValidateSet('Debug','Release','Both')][string]$Config='Both',[string]$Generator='')
$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
 if ($Generator) { & cmake -G $Generator -A x64 -S . -B build/win64 }
 else { & cmake --preset win64 }
 if($LASTEXITCODE){ throw 'CMake configure failed. Check MSVC x64, CMake 3.22+ and Windows SDK.' }
 foreach($mode in 'Debug','Release'){
  if($Config -notin @('Both',$mode)){continue}
  & cmake --build --preset ($mode.ToLowerInvariant()) --parallel
  if($LASTEXITCODE){throw "Build $mode failed"}
 }
}finally{Pop-Location}
