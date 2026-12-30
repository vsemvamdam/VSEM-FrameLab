# Windows x64 with LLVM-MinGW UCRT, CMake and Ninja on PATH.
[CmdletBinding()]
param([ValidateSet('Debug','Release','Both')][string]$Config='Both')
$ErrorActionPreference='Stop'
Push-Location (Join-Path $PSScriptRoot '..')
try {
 foreach($mode in 'Debug','Release'){
  if($Config -notin @('Both',$mode)){continue}
  $out="build/$mode"
  & cmake -S . -B $out -G Ninja "-DCMAKE_BUILD_TYPE=$mode" "-DCMAKE_TOOLCHAIN_FILE=scripts/llvm-mingw.cmake"
  if($LASTEXITCODE){throw "Configure $mode failed"}
  & cmake --build $out --parallel 8
  if($LASTEXITCODE){throw "Build $mode failed"}
  & ctest --test-dir $out --output-on-failure
  if($LASTEXITCODE){throw "Tests $mode failed"}
  & python tests/independent.py "$out/FrameLab-CLI.exe"
  if($LASTEXITCODE){throw "Independent checks $mode failed"}
  if($mode -eq 'Release'){
   & python tests/audit.py $out
   if($LASTEXITCODE){throw 'PE audit failed'}
  }
 }
}finally{Pop-Location}
