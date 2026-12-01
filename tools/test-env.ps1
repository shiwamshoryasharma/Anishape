# Dot-sourced by every test script: all temp files, reports, screenshots, saved projects and recovery files go to
# <repo>\.testtmp (same drive as the repo, git-ignored) instead of the system drive.
$script:TestRoot = Join-Path (Split-Path $PSScriptRoot -Parent) '.testtmp'
New-Item -ItemType Directory -Force (Join-Path $script:TestRoot 'recovery') | Out-Null
$env:TEMP = $script:TestRoot
$env:TMP = $script:TestRoot
$env:ANISHAPE_RECOVERY_DIR = Join-Path $script:TestRoot 'recovery'
# OpenCascade runtime DLLs (vcpkg install on the same drive) for native tests that use the CAD kernel
$occtBin = Join-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) 'deps\installed\x64-windows-release\bin'
if ((Test-Path $occtBin) -and -not $env:ANISHAPE_NO_OCCT_PATH) {  # set it to prove a packaged copy carries its own DLLs
  $env:PATH = "$occtBin;$env:PATH" }
