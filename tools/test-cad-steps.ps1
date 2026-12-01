# Headless: checks that the UI's feature generators (src/ui/cadSteps.ts) produce features the real CAD kernel accepts.
# Run tools\test-native.ps1 first (it builds native\build\cad_cli.exe).
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
. (Join-Path $PSScriptRoot 'test-env.ps1')
$work = Join-Path $env:TEMP 'anishape-cad-steps'
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $work | Out-Null
$env:PATH = "$(Join-Path $root '..\deps\installed\x64-windows-release\bin');$env:PATH"
Push-Location $root
try {
  npx tsc src/ui/cadSteps.ts --outDir "$work\js" --module commonjs --target es2019 --skipLibCheck
  if ($LASTEXITCODE) { throw 'tsc failed' }
  node tools/test-cad-steps.js native/build/cad_cli.exe "$work\js\ui\cadSteps.js" "$work\cases"
  exit $LASTEXITCODE
} finally { Pop-Location }
