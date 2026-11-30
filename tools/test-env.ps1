# Dot-sourced by every test script: all temp files, reports, screenshots, saved projects and recovery files go to
# <repo>\.testtmp (same drive as the repo, git-ignored) instead of the system drive.
$script:TestRoot = Join-Path (Split-Path $PSScriptRoot -Parent) '.testtmp'
New-Item -ItemType Directory -Force (Join-Path $script:TestRoot 'recovery') | Out-Null
$env:TEMP = $script:TestRoot
$env:TMP = $script:TestRoot
$env:ANISHAPE_RECOVERY_DIR = Join-Path $script:TestRoot 'recovery'
