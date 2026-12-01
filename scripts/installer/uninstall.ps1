# Anishape uninstaller. Removes the program files, shortcuts and the Apps & features entry. Projects and recovery data are kept.
param([switch]$Silent)
$ErrorActionPreference = 'Continue'
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Anishape'
if (-not $Silent) {
  Add-Type -AssemblyName System.Windows.Forms
  $r = [System.Windows.Forms.MessageBox]::Show("Remove Anishape from`n$dir ?`n`nYour project files and the crash-recovery folder are not deleted.", 'Uninstall Anishape', 'YesNo', 'Question')
  if ($r -ne 'Yes') { exit 3 }
}
Get-Process AnishapeStudio -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($dir, [StringComparison]::OrdinalIgnoreCase) } | Stop-Process -Force
Start-Sleep -Milliseconds 600
$startMenu = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs'
foreach ($p in (Join-Path $startMenu 'Anishape.lnk'), (Join-Path $startMenu 'Anishape (legacy URDF studio).lnk'), (Join-Path ([Environment]::GetFolderPath('Desktop')) 'Anishape.lnk')) { Remove-Item $p -Force -ErrorAction SilentlyContinue }
Remove-Item $key -Recurse -Force -ErrorAction SilentlyContinue
# this script lives in the folder being removed: finish the deletion from a detached shell after we exit
Start-Process cmd.exe -ArgumentList "/c ping -n 3 127.0.0.1 >nul & rmdir /s /q `"$dir`"" -WindowStyle Hidden
exit 0
