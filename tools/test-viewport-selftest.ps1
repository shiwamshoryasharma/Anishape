# M1 integration test: launches the real RNW app in viewport-lab self-test mode (no simulated input), waits for the
# JSON report written by the app itself, prints it and returns a non-zero exit code on failure.
param([string]$AppDir = (Join-Path (Split-Path $PSScriptRoot -Parent) 'dist\Anishape-win-x64'), [int]$TimeoutSec = 90)
$ErrorActionPreference = 'Stop'
$report = Join-Path $env:TEMP 'anishape-m1-selftest.json'
Remove-Item $report -ErrorAction SilentlyContinue
Get-Process AnishapeStudio -ErrorAction SilentlyContinue | Stop-Process -Force
$p = Start-Process (Join-Path $AppDir 'AnishapeStudio.exe') -ArgumentList '--viewport-lab', '--selftest' -PassThru
$sw = [Diagnostics.Stopwatch]::StartNew()
$peakWs = 0
while (-not (Test-Path $report) -and -not $p.HasExited -and $sw.Elapsed.TotalSeconds -lt $TimeoutSec) {
  Start-Sleep -Milliseconds 500
  $peakWs = [Math]::Max($peakWs, [int]((Get-Process AnishapeStudio -ErrorAction SilentlyContinue | Measure-Object WorkingSet64 -Sum).Sum / 1MB))
}
if (-not (Test-Path $report)) {
  if (-not $p.HasExited) { $p.Kill() }
  Write-Host "FAILED: no report (exit code $($p.ExitCode))"; exit 1
}
Start-Sleep -Milliseconds 300
$r = Get-Content $report -Raw | ConvertFrom-Json
foreach ($c in $r.checks) { '{0,-5} {1}  [{2}]' -f ($(if ($c.pass) { 'PASS' } else { 'FAIL' })), $c.name, $c.detail }
"peak working set of the app process during the test: $peakWs MB; elapsed $([int]$sw.Elapsed.TotalSeconds) s"
if (-not $p.HasExited) { $p.Kill() }
if ($r.pass) { 'ALL PASSED'; exit 0 } else { 'FAILED'; exit 1 }
