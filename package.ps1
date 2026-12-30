[CmdletBinding()]
param([string]$Bin,[string]$Destination,[switch]$Build)
$ErrorActionPreference='Stop'
if(!$Bin){$Bin=Join-Path $PSScriptRoot 'build/win64/Release'}
if(!$Destination){$Destination=Join-Path $PSScriptRoot 'dist'}
if($Build){& (Join-Path $PSScriptRoot 'build.ps1') -Config Release;& (Join-Path $PSScriptRoot 'test.ps1') -Config Release}
$null=New-Item -ItemType Directory -Force -Path $Destination
$dest=(Resolve-Path -LiteralPath $Destination).Path
$folder=Join-Path $dest 'VSEM-FrameLab'
$zip=Join-Path $dest 'VSEM-FrameLab-Windows-x64.zip'
if((Test-Path -LiteralPath $folder) -or (Test-Path -LiteralPath $zip)){throw 'Destination already contains a release. Use a new -Destination.'}
$null=New-Item -ItemType Directory -Path $folder
$exe=@('VSEM-FrameLab.exe','FrameLab-CLI.exe','FrameLab-Collector.exe','FrameLab-Bench.exe','FrameLab-Tests.exe')
foreach($name in $exe){
 $src=(Resolve-Path -LiteralPath (Join-Path $Bin $name)).Path
 $raw=[IO.File]::ReadAllBytes($src)
 $pe=[BitConverter]::ToInt32($raw,60)
 if([BitConverter]::ToUInt16($raw,$pe+4) -ne 0x8664){throw "Not AMD64: $name"}
 Copy-Item -LiteralPath $src -Destination $folder
}
foreach($name in 'README.md','STATUS.md','Verify-Windows.ps1','licenses','docs','examples'){
 Copy-Item -Recurse -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $folder
}
$null=New-Item -ItemType Directory -Path (Join-Path $folder 'scripts')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'scripts/Measure-Bench.ps1') -Destination (Join-Path $folder 'scripts')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'scripts/Compare-Bench.ps1') -Destination (Join-Path $folder 'scripts')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'scripts/compare_presentmon.py') -Destination (Join-Path $folder 'scripts')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'scripts/compare_game_runs.py') -Destination (Join-Path $folder 'scripts')
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'scripts/compare_game_versions.py') -Destination (Join-Path $folder 'scripts')
$lines=Get-ChildItem -File -Recurse -LiteralPath $folder | Sort-Object FullName | ForEach-Object {
 $relative=$_.FullName.Substring($folder.Length+1).Replace('\','/')
 (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()+'  '+$relative
}
$lines|Set-Content -LiteralPath (Join-Path $folder 'SHA256SUMS.txt') -Encoding ASCII
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($folder,$zip,[IO.Compression.CompressionLevel]::Optimal,$true)
((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()+'  '+[IO.Path]::GetFileName($zip))|Set-Content -LiteralPath (Join-Path $dest 'SHA256SUMS.txt') -Encoding ASCII
Write-Host $zip
