# Builds dist\Anishape-Setup-<version>-win-x64.exe (+ .sha256) from dist\Anishape-win-x64 with IExpress, which ships with Windows
# (no extra tools, nothing downloaded). Run scripts\build-windows.ps1 first. Everything is written under the repo's own drive.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$ver = (Get-Content (Join-Path $root 'package.json') -Raw | ConvertFrom-Json).version
$app = Join-Path $root 'dist\Anishape-win-x64'
if (-not (Test-Path (Join-Path $app 'AnishapeStudio.exe'))) { throw 'build the app first (scripts\build-windows.ps1)' }
$work = Join-Path $root ".testtmp\installer-$ver"
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $work | Out-Null
$out = Join-Path $root "dist\Anishape-Setup-$ver-win-x64.exe"
Remove-Item $out, "$out.sha256" -Force -ErrorAction SilentlyContinue

# payload: the app folder as one archive (IExpress flattens folders); stray build artefacts are left out
& tar.exe -a -c -f (Join-Path $work 'payload.zip') -C $app --exclude=updates --exclude='*.exp' --exclude='*.lib' --exclude='*.pdb' .
if ($LASTEXITCODE) { throw 'payload archive failed' }
Copy-Item (Join-Path $PSScriptRoot 'installer\install.ps1'), (Join-Path $PSScriptRoot 'installer\uninstall.ps1') $work
Set-Content -Path (Join-Path $work 'version.txt') -Value $ver -Encoding ASCII
Copy-Item (Join-Path $root 'LICENSE') (Join-Path $work 'LICENSE.txt')
$cmd = 'powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File install.ps1'
$sed = @"
[Version]
Class=IEXPRESS
SEDVersion=3
[Options]
PackagePurpose=InstallApp
ShowInstallProgramWindow=0
HideExtractAnimation=1
UseLongFileName=1
InsideCompressed=0
CAB_FixedSize=0
CAB_ResvCodeSigning=0
RebootMode=N
InstallPrompt=
DisplayLicense=$work\LICENSE.txt
FinishMessage=
TargetName=$out
FriendlyName=Anishape $ver Setup
AppLaunched=$cmd
PostInstallCmd=<None>
AdminQuietInstCmd=$cmd -Silent
UserQuietInstCmd=$cmd -Silent
SourceFiles=SourceFiles
[SourceFiles]
SourceFiles0=$work\
[SourceFiles0]
%FILE0%=
%FILE1%=
%FILE2%=
%FILE3%=
%FILE4%=
[Strings]
FILE0="payload.zip"
FILE1="install.ps1"
FILE2="uninstall.ps1"
FILE3="version.txt"
FILE4="LICENSE.txt"
"@
$sedPath = Join-Path $work 'setup.sed'
Set-Content -Path $sedPath -Value $sed -Encoding ASCII
Start-Process -FilePath "$env:WINDIR\System32\iexpress.exe" -ArgumentList '/N', '/Q', $sedPath -Wait -WindowStyle Hidden
for ($i = 0; $i -lt 120 -and -not (Test-Path $out); $i++) { Start-Sleep -Milliseconds 500 }
if (-not (Test-Path $out)) { throw 'IExpress did not produce the installer' }
Start-Sleep -Seconds 2   # let IExpress finish writing
$hash = (Get-FileHash $out -Algorithm SHA256).Hash.ToLower()
Set-Content -Path "$out.sha256" -Value "$hash  $(Split-Path $out -Leaf)" -Encoding ASCII
"installer: $out  ($([int]((Get-Item $out).Length / 1MB)) MB)  sha256 $hash"
