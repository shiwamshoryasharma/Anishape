# Anishape installer (runs from the self-extracting Setup.exe). Per-user install, no administrator rights.
#   interactive:  Setup.exe            -> small wizard (folder, desktop shortcut, launch)
#   silent:       Setup.exe /Q         -> installs (or updates) in place; used by the in-app updater
# Test/automation override: ANISHAPE_INSTALL_DIR chooses the folder.
param([switch]$Silent)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$ver = (Get-Content (Join-Path $here 'version.txt') -Raw).Trim()
$uninstKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Anishape'

$prev = $null
try { $prev = (Get-ItemProperty $uninstKey -ErrorAction Stop).InstallLocation } catch {}
$dir = if ($env:ANISHAPE_INSTALL_DIR) { $env:ANISHAPE_INSTALL_DIR } elseif ($prev) { $prev } else { Join-Path $env:LOCALAPPDATA 'Programs\Anishape' }
$desktop = $false; $launch = $true

function HasRuntime {
  try { return [bool](Get-AppxPackage -Name 'Microsoft.WindowsAppRuntime.1.8' -ErrorAction Stop | Where-Object { $_.Architecture -eq 'X64' } | Select-Object -First 1) } catch { return $false }
}

if (-not $Silent) {
  Add-Type -AssemblyName System.Windows.Forms, System.Drawing
  [System.Windows.Forms.Application]::EnableVisualStyles()
  $f = New-Object System.Windows.Forms.Form
  $f.Text = "Install Anishape $ver"; $f.Size = New-Object System.Drawing.Size(560, 330); $f.StartPosition = 'CenterScreen'; $f.FormBorderStyle = 'FixedDialog'; $f.MaximizeBox = $false
  $f.BackColor = [System.Drawing.Color]::FromArgb(19, 25, 35); $f.ForeColor = [System.Drawing.Color]::FromArgb(232, 237, 245); $f.Font = New-Object System.Drawing.Font('Segoe UI', 9.5)
  $t = New-Object System.Windows.Forms.Label; $t.Text = "Anishape  $ver"; $t.Font = New-Object System.Drawing.Font('Segoe UI Semibold', 15); $t.Location = '20,16'; $t.AutoSize = $true; $f.Controls.Add($t)
  $s = New-Object System.Windows.Forms.Label; $s.Text = 'Preview build. Unsigned: Windows SmartScreen may warn. No administrator rights are needed.'; $s.Location = '22,50'; $s.Size = '510,40'; $s.ForeColor = [System.Drawing.Color]::FromArgb(176, 188, 205); $f.Controls.Add($s)
  $l = New-Object System.Windows.Forms.Label; $l.Text = 'Install folder'; $l.Location = '22,96'; $l.AutoSize = $true; $f.Controls.Add($l)
  $tb = New-Object System.Windows.Forms.TextBox; $tb.Text = $dir; $tb.Location = '22,118'; $tb.Size = '400,26'; $f.Controls.Add($tb)
  $br = New-Object System.Windows.Forms.Button; $br.Text = 'Browse...'; $br.Location = '432,116'; $br.Size = '90,28'; $br.FlatStyle = 'Flat'
  $br.Add_Click({ $d = New-Object System.Windows.Forms.FolderBrowserDialog; $d.Description = 'Choose the folder to install Anishape into'; if ($d.ShowDialog() -eq 'OK') { $tb.Text = Join-Path $d.SelectedPath 'Anishape' } }); $f.Controls.Add($br)
  $cd = New-Object System.Windows.Forms.CheckBox; $cd.Text = 'Create a desktop shortcut'; $cd.Location = '22,156'; $cd.AutoSize = $true; $f.Controls.Add($cd)
  $cl = New-Object System.Windows.Forms.CheckBox; $cl.Text = 'Start Anishape when the installation finishes'; $cl.Checked = $true; $cl.Location = '22,184'; $cl.AutoSize = $true; $f.Controls.Add($cl)
  $rt = New-Object System.Windows.Forms.Label; $rt.Location = '22,216'; $rt.Size = '510,36'
  if (HasRuntime) { $rt.Text = 'Microsoft Windows App Runtime 1.8 (x64): found.'; $rt.ForeColor = [System.Drawing.Color]::FromArgb(64, 214, 160) }
  else { $rt.Text = 'Microsoft Windows App Runtime 1.8 (x64) was not found. Anishape will not start until it is installed (aka.ms/windowsappsdk).'; $rt.ForeColor = [System.Drawing.Color]::FromArgb(255, 174, 86) }
  $f.Controls.Add($rt)
  $ok = New-Object System.Windows.Forms.Button; $ok.Text = 'Install'; $ok.Location = '336,254'; $ok.Size = '90,30'; $ok.FlatStyle = 'Flat'; $ok.DialogResult = 'OK'; $f.Controls.Add($ok); $f.AcceptButton = $ok
  $ca = New-Object System.Windows.Forms.Button; $ca.Text = 'Cancel'; $ca.Location = '432,254'; $ca.Size = '90,30'; $ca.FlatStyle = 'Flat'; $ca.DialogResult = 'Cancel'; $f.Controls.Add($ca); $f.CancelButton = $ca
  if ($f.ShowDialog() -ne 'OK') { exit 3 }
  $dir = $tb.Text.Trim(); $desktop = $cd.Checked; $launch = $cl.Checked
} elseif (-not (HasRuntime)) {
  Write-Host 'Microsoft Windows App Runtime 1.8 (x64) is missing.'; if (-not $prev) { exit 2 }
}
if (-not $dir -or $dir.Length -lt 4) { throw 'invalid install folder' }
New-Item -ItemType Directory -Force $dir | Out-Null
$log = Join-Path $dir 'install.log'
function Log($m) { ('{0:s} {1}' -f (Get-Date), $m) | Add-Content $log }
Log "installing $ver into $dir (silent=$Silent)"

try {
  # stop a running copy that lives in this folder (an update is started by the app itself, which exits)
  $wasRunning = $false
  for ($i = 0; $i -lt 20; $i++) {
    $procs = Get-Process AnishapeStudio -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($dir, [StringComparison]::OrdinalIgnoreCase) }
    if (-not $procs) { break }
    $wasRunning = $true
    if ($i -ge 8) { $procs | Stop-Process -Force }
    Start-Sleep -Milliseconds 500
  }
  $payload = Join-Path $here 'payload.zip'
  & tar.exe -xf $payload -C $dir
  if ($LASTEXITCODE -ne 0) { throw "extract failed ($LASTEXITCODE)" }
  Copy-Item (Join-Path $here 'uninstall.ps1') (Join-Path $dir 'uninstall.ps1') -Force
  $exe = Join-Path $dir 'AnishapeStudio.exe'
  if (-not (Test-Path $exe)) { throw 'AnishapeStudio.exe is missing after extraction' }
  Remove-Item (Join-Path $dir 'updates') -Recurse -Force -ErrorAction SilentlyContinue  # installers downloaded by earlier updates

  $sh = New-Object -ComObject WScript.Shell
  $startMenu = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs'
  $mk = { param($path, $args2, $desc) $lnk = $sh.CreateShortcut($path); $lnk.TargetPath = $exe; $lnk.Arguments = $args2; $lnk.WorkingDirectory = $dir; $lnk.IconLocation = "$exe,0"; $lnk.Description = $desc; $lnk.Save() }
  & $mk (Join-Path $startMenu 'Anishape.lnk') '' 'Anishape workbench'
  & $mk (Join-Path $startMenu 'Anishape (legacy URDF studio).lnk') '--legacy' 'Anishape alpha-1 studio'
  if ($desktop) { & $mk (Join-Path ([Environment]::GetFolderPath('Desktop')) 'Anishape.lnk') '' 'Anishape workbench' }

  New-Item -Force $uninstKey | Out-Null
  $size = [int]((Get-ChildItem $dir -Recurse -File | Measure-Object Length -Sum).Sum / 1KB)
  $vals = @{DisplayName = 'Anishape'; DisplayVersion = $ver; Publisher = 'Anishape'; InstallLocation = $dir; DisplayIcon = "$exe,0"; EstimatedSize = $size
            UninstallString = "powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$(Join-Path $dir 'uninstall.ps1')`""; URLInfoAbout = 'https://github.com/shiwamshoryasharma/Anishape'}
  foreach ($k in $vals.Keys) { Set-ItemProperty $uninstKey -Name $k -Value $vals[$k] }
  foreach ($k in 'NoModify', 'NoRepair') { Set-ItemProperty $uninstKey -Name $k -Value 1 -Type DWord }
  Log 'installed'
  if (($launch -and -not $Silent) -or ($Silent -and $wasRunning)) { Start-Process $exe -WorkingDirectory $dir }  # an update restarts the app it replaced
} catch {
  Log "FAILED: $_"
  if (-not $Silent) { Add-Type -AssemblyName System.Windows.Forms; [System.Windows.Forms.MessageBox]::Show("Installation failed:`n$_`n`nSee $log", 'Anishape', 'OK', 'Error') | Out-Null }
  exit 1
}
exit 0
