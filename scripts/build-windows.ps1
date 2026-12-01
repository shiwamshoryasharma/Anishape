# Builds Anishape for Windows x64 (release) into dist\Anishape-win-x64.
# Needs: Node 22+, Rust (MSVC), Visual Studio 2022 or Build Tools with "Desktop development with C++".
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root

$version = (Get-Content package.json | ConvertFrom-Json).version
if (-not (Test-Path node_modules)) { npm install --no-audit --no-fund }
node scripts/patch-rnw.mjs

Write-Host '== engine (Rust, wgpu/DX12, CUDA probe)'
Push-Location engine
cargo build --release
if ($LASTEXITCODE) { throw 'engine build failed' }
Pop-Location

Write-Host '== JS bundle (React Native)'
New-Item -ItemType Directory -Force windows/AnishapeStudio/Bundle | Out-Null
npx react-native bundle --platform windows --entry-file index.js --bundle-output windows/AnishapeStudio/Bundle/index.windows.bundle --assets-dest windows/AnishapeStudio/Bundle --dev false
if ($LASTEXITCODE) { throw 'bundle failed' }

Write-Host '== native host (MSBuild)'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -all -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -version '[17.0,18.0)' -property installationPath | Select-Object -First 1
if (-not $vs) { throw 'Visual Studio 2022 / Build Tools with the C++ workload not found' }
$msbuild = Join-Path $vs 'MSBuild\Current\Bin\amd64\MSBuild.exe'
$sdk = (Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\Include" -Directory | Where-Object { $_.Name -like '10.*' } | Sort-Object Name -Descending | Select-Object -First 1).Name
& $msbuild windows/AnishapeStudio.sln -t:AnishapeStudio -restore -m -nologo -v:minimal `
  -p:Configuration=Release -p:Platform=x64 -p:NuGetAudit=false -p:VisualStudioVersion=17.0 -p:PlatformToolset=v143 `
  -p:ApplicationType= -p:ApplicationTypeRevision= -p:AppContainerApplication=false -p:WindowsTargetPlatformVersion=$sdk
if ($LASTEXITCODE) { throw 'msbuild failed' }

Write-Host '== package'
Get-Process AnishapeStudio, anishape-engine -ErrorAction SilentlyContinue | Stop-Process -Force  # running copies lock dist\
$out = "dist/Anishape-win-x64"
Remove-Item $out -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $out | Out-Null
Copy-Item windows/x64/Release/* $out -Recurse -Exclude *.pdb
# OpenCascade runtime (LGPL-2.1 with the OCCT exception, dynamically linked) and its dependencies, when the CAD kernel was built in
$occtBin = Join-Path (Split-Path $root -Parent) 'deps\installed\x64-windows-release\bin'
if (Test-Path $occtBin) { Get-ChildItem $occtBin -Filter *.dll | Copy-Item -Destination $out }
# license texts that must travel with the redistributed binaries
$lic = Join-Path $out 'licenses'
New-Item -ItemType Directory -Force $lic | Out-Null
Copy-Item LICENSE (Join-Path $lic 'Anishape-MIT-LICENSE.txt')
Copy-Item THIRD-PARTY-NOTICES.md $out
$share = Join-Path (Split-Path $root -Parent) 'deps\installed\x64-windows-release\share'
foreach ($port in 'opencascade', 'freetype', 'libpng', 'zlib', 'bzip2', 'brotli') {
  $c = Join-Path $share "$port\copyright"
  if (Test-Path $c) { Copy-Item $c (Join-Path $lic "$port-copyright.txt") }
}
# the new native workbench (M0-M3) is started with a flag; the plain exe is still the legacy prototype UI
Set-Content -Path (Join-Path $out 'Anishape-Workbench.cmd') -Value '@echo off' , 'start "" "%~dp0AnishapeStudio.exe" --viewport-lab' -Encoding ASCII
Set-Content -Path (Join-Path $out 'Anishape-Legacy.cmd') -Value '@echo off' , 'start "" "%~dp0AnishapeStudio.exe" --legacy' -Encoding ASCII  # the alpha-1 URDF studio (separate engine)
Remove-Item "$out/sourcemaps" -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$out/engine" | Out-Null
Copy-Item engine/target/release/anishape-engine.exe "$out/engine/"
Copy-Item LICENSE, README.md $out
Write-Host "done: $out (v$version)"

# release archive + checksum (the release notes quote the SHA-256)
$zip = "dist/Anishape-$version-win-x64.zip"
Remove-Item $zip, "$zip.sha256" -ErrorAction SilentlyContinue
tar.exe -a -c -f $zip -C dist Anishape-win-x64
if ($LASTEXITCODE) { throw 'tar failed' }
$hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
Set-Content "$zip.sha256" "$hash  $(Split-Path $zip -Leaf)" -Encoding ASCII
Write-Host "archive: $zip  sha256 $hash"
