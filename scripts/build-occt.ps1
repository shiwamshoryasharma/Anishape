# Builds OpenCascade (OCCT) with vcpkg into <repo>\..\deps, entirely on the repo's own drive: clone, downloads, binary cache,
# temp files and build trees all stay under that folder (nothing is written to the system drive).
# About 50 minutes and 8 GB the first time. The app build (scripts/build-windows.ps1) and the native tests pick the result up
# automatically from deps\installed\x64-windows-release.
$ErrorActionPreference = 'Stop'
$deps = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\deps'))
New-Item -ItemType Directory -Force $deps, "$deps\tmp", "$deps\cache", "$deps\downloads" | Out-Null
$env:TEMP = "$deps\tmp"; $env:TMP = "$deps\tmp"
$env:VCPKG_DOWNLOADS = "$deps\downloads"
$env:VCPKG_DEFAULT_BINARY_CACHE = "$deps\cache"
$env:VCPKG_DISABLE_METRICS = '1'
$vcpkgCommit = 'f116e96adc14724101579838bd227b6ebb766d4a'  # the vcpkg revision the shipped OCCT 8.0.1 build was made with
if (-not (Test-Path "$deps\vcpkg\.git")) {
  git clone https://github.com/microsoft/vcpkg "$deps\vcpkg"
  git -C "$deps\vcpkg" checkout $vcpkgCommit
}
if (-not (Test-Path "$deps\vcpkg\vcpkg.exe")) { & "$deps\vcpkg\bootstrap-vcpkg.bat" -disableMetrics }
& "$deps\vcpkg\vcpkg.exe" install opencascade --triplet x64-windows-release --x-install-root="$deps\installed" --no-print-usage
if ($LASTEXITCODE) { throw "vcpkg failed ($LASTEXITCODE)" }
