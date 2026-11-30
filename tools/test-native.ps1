# Configures, builds and runs the native (non-RNW) tests with MSVC + the CMake/Ninja that ship with Visual Studio.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -all -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -version '[17.0,18.0)' -property installationPath | Select-Object -First 1
if (-not $vs) { throw 'Visual Studio 2022 / Build Tools with the C++ workload not found' }
$cmakeDir = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake'
$env:PATH = "$cmakeDir\CMake\bin;$cmakeDir\Ninja;$env:PATH"

# import the x64 MSVC environment
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
cmd /c "`"$vcvars`" >nul && set" | ForEach-Object { if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] } }

$build = Join-Path $root 'native\build'
. (Join-Path $PSScriptRoot 'test-env.ps1')  # after vcvars, which would otherwise leave TEMP on the system drive
cmake -S "$root\native" -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE) { throw 'cmake configure failed' }
cmake --build $build
if ($LASTEXITCODE) { throw 'cmake build failed' }
ctest --test-dir $build --output-on-failure
exit $LASTEXITCODE
