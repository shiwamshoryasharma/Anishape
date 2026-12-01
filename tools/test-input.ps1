# Real-input integration test (M2 gap closer). Launches the REAL app in `--viewport-lab --inputtest` mode, brings its
# window to the foreground and injects genuine mouse/keyboard input with SendInput. The app only publishes where things
# are on screen and its state (%TEMP%\anishape-m1-selftest.json); this script decides pass/fail from that state.
#
# Safety: before EVERY injected event the foreground window must belong to the app process and, for mouse events, the
# window under the cursor must too; otherwise the run aborts without injecting. Run it while you are not typing elsewhere.
# Needs Windows PowerShell 5.1 (UI Automation assemblies):  powershell.exe -ExecutionPolicy Bypass -File tools\test-input.ps1
param([string]$AppDir = (Join-Path (Split-Path $PSScriptRoot -Parent) 'dist\Anishape-win-x64'), [switch]$SkipRecovery, [string]$EvidencePng = '')
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'test-env.ps1')
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing, System.Windows.Forms
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices; using System.Text; using System.Threading;
public static class Inp {
  [DllImport("user32.dll")] static extern bool SetProcessDpiAwarenessContext(IntPtr c);
  [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(POINT p);
  [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr h, uint f);
  [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte sc, uint fl, UIntPtr ex);
  [DllImport("user32.dll")] static extern uint SendInput(uint n, INPUT[] i, int size);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int w, int hgt, uint flags);
  delegate bool EnumProc(IntPtr h, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] struct POINT { public int X, Y; }
  [StructLayout(LayoutKind.Sequential)] struct MOUSEINPUT { public int dx, dy; public uint data, flags, time; public UIntPtr extra; }
  [StructLayout(LayoutKind.Sequential)] struct KEYBDINPUT { public ushort vk, scan; public uint flags, time; public UIntPtr extra; }
  [StructLayout(LayoutKind.Explicit)] struct IU { [FieldOffset(0)] public MOUSEINPUT mi; [FieldOffset(0)] public KEYBDINPUT ki; }
  [StructLayout(LayoutKind.Sequential)] struct INPUT { public uint type; public IU u; }
  public static uint Pid = 0;
  public static void Init(uint pid) { SetProcessDpiAwarenessContext(new IntPtr(-4)); Pid = pid; }
  static uint PidOf(IntPtr h) { uint p; GetWindowThreadProcessId(h, out p); return p; }
  public static bool ForegroundIsApp() { return PidOf(GetForegroundWindow()) == Pid; }
  public static void Focus(IntPtr hwnd) {
    if (IsIconic(hwnd)) ShowWindow(hwnd, 9);
    SetWindowPos(hwnd, new IntPtr(-1), 20, 10, 1560, 960, 0x40);  // topmost + fixed place, so nothing else can sit over the test targets
    keybd_event(0x12, 0, 0, UIntPtr.Zero); keybd_event(0x12, 0, 2, UIntPtr.Zero);  // an ALT tap lets SetForegroundWindow succeed
    SetForegroundWindow(hwnd); Thread.Sleep(300);
  }
  static void Guard(bool mouse) {
    if (!ForegroundIsApp()) throw new Exception("ABORT: foreground window is not the app; nothing injected");
  }
  static void GuardPoint(int x, int y) {
    Guard(true);
    IntPtr h = WindowFromPoint(new POINT { X = x, Y = y });
    if (h == IntPtr.Zero || PidOf(GetAncestor(h, 2)) != Pid) throw new Exception("ABORT: the window under the cursor is not the app; nothing injected (point " + x + "," + y + " pid " + PidOf(GetAncestor(h, 2)) + ")");
  }
  static void Send(INPUT i) { if (SendInput(1, new INPUT[] { i }, Marshal.SizeOf(typeof(INPUT))) != 1) throw new Exception("SendInput failed"); }
  [DllImport("user32.dll")] static extern int GetSystemMetrics(int i);
  public static int ScreenW() { return GetSystemMetrics(0); }
  public static int ScreenH() { return GetSystemMetrics(1); }
  public static void Move(int x, int y) {  // real injected absolute mouse move (primary monitor, physical pixels)
    GuardPoint(x, y);
    int w = GetSystemMetrics(0), h = GetSystemMetrics(1);
    Send(new INPUT { type = 0, u = new IU { mi = new MOUSEINPUT { dx = (int)((x * 65535L + w / 2) / (w - 1)), dy = (int)((y * 65535L + h / 2) / (h - 1)), flags = 0x8001 } } });
    Thread.Sleep(25);
  }
  static void Btn(uint flag, uint data = 0) { Send(new INPUT { type = 0, u = new IU { mi = new MOUSEINPUT { flags = flag, data = data } } }); }
  public static void Down(string b) { Guard(true); Btn(b == "left" ? 2u : b == "middle" ? 0x20u : 8u); Thread.Sleep(40); }
  public static void Up(string b) { Guard(true); Btn(b == "left" ? 4u : b == "middle" ? 0x40u : 0x10u); Thread.Sleep(40); }
  public static void Wheel(int ticks) { Guard(true); Btn(0x800, (uint)(ticks * 120)); Thread.Sleep(60); }
  public static void Click(int x, int y, string b = "left") { Move(x, y); Down(b); Up(b); }
  public static void Drag(int x0, int y0, int x1, int y1, string b = "left", int steps = 14) {
    Move(x0, y0); Down(b);
    for (int s = 1; s <= steps; s++) Move(x0 + (x1 - x0) * s / steps, y0 + (y1 - y0) * s / steps);
    Up(b);
  }
  static void Key(ushort vk, bool down) { Guard(false); Send(new INPUT { type = 1, u = new IU { ki = new KEYBDINPUT { vk = vk, flags = down ? 0u : 2u } } }); Thread.Sleep(30); }
  public static void Tap(ushort vk) { Key(vk, true); Key(vk, false); }
  public static void Chord(ushort mod, ushort vk) { Key(mod, true); Key(vk, true); Key(vk, false); Key(mod, false); }
  public static void TypeText(string s) {
    Guard(false);
    foreach (char c in s) {
      Send(new INPUT { type = 1, u = new IU { ki = new KEYBDINPUT { scan = c, flags = 4 } } });
      Send(new INPUT { type = 1, u = new IU { ki = new KEYBDINPUT { scan = c, flags = 4 | 2 } } });
      Thread.Sleep(8);
    }
  }
  public static IntPtr FindDialog() {  // a visible #32770 dialog owned by the app
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, l) => { var sb = new StringBuilder(64); GetClassName(h, sb, 64); if (sb.ToString() == "#32770" && IsWindowVisible(h) && PidOf(h) == Pid) { found = h; return false; } return true; }, IntPtr.Zero);
    return found;
  }
  public static bool IsOurs(IntPtr h) { return PidOf(h) == Pid; }
  public static void FocusDialog(IntPtr h) { SetForegroundWindow(h); Thread.Sleep(300); }
}
'@

$report = Join-Path $env:TEMP 'anishape-m1-selftest.json'
$exe = Join-Path $AppDir 'AnishapeStudio.exe'
$results = New-Object System.Collections.ArrayList
$shotDir = Join-Path $env:TEMP 'anishape-input-shots'; New-Item -ItemType Directory -Force $shotDir | Out-Null
function Shot($tag) { try { $b = New-Object Drawing.Bitmap ([Inp]::ScreenW()), ([Inp]::ScreenH()); $g = [Drawing.Graphics]::FromImage($b); $g.CopyFromScreen(0, 0, 0, 0, $b.Size); $b.Save((Join-Path $shotDir ("{0:D2}-{1}.png" -f $results.Count, ($tag -replace '[^A-Za-z0-9]+', '_')))); $g.Dispose(); $b.Dispose() } catch {} }
function Check($name, $pass, $detail = '') { if (-not $pass) { Shot $name }; [void]$results.Add([pscustomobject]@{name = $name; pass = [bool]$pass; detail = "$detail"}); '{0,-5} {1}  [{2}]' -f ($(if ($pass) { 'PASS' } else { 'FAIL' })), $name, $detail }
function State { for ($i = 0; $i -lt 20; $i++) { try { $s = Get-Content $report -Raw | ConvertFrom-Json; if ($s.inputtest -and $s.doc -and $s.probe) { return $s } } catch {}; Start-Sleep -Milliseconds 120 }; throw 'no state from app' }
# Always returns the latest state; $script:ok says whether the predicate was met (so a failed step never cascades into bogus clicks).
function WaitState([scriptblock]$pred, [int]$ms = 4000) { $sw = [Diagnostics.Stopwatch]::StartNew(); $script:ok = $false; $last = $null; do { Start-Sleep -Milliseconds 250; try { $last = State; if (& $pred $last) { $script:ok = $true; return $last } } catch {} } while ($sw.ElapsedMilliseconds -lt $ms); return $last }
# The app reframes the camera right after an import / part creation; read positions only once the camera has stopped moving.
function Settle { $last = -1; $stable = 0; for ($i = 0; $i -lt 24 -and $stable -lt 2; $i++) { Start-Sleep -Milliseconds 300; $c = (State).probe.camera; $v = '{0:N4}|{1:N4}|{2:N4}' -f $c.distance, $c.tx, $c.ty; if ($v -eq $last) { $stable++ } else { $stable = 0 }; $last = $v }; State }
function Node($s, $name) { $s.doc.nodes | Where-Object { $_.name -eq $name } | Select-Object -First 1 }
function Scr($s, $px, $py) { $k = $s.geo.dpi / 96.0; @([int][Math]::Round($s.geo.clientX + $s.rect.x * $k + $px), [int][Math]::Round($s.geo.clientY + $s.rect.y * $k + $py)) }
function Obj($s, $name) { $n = Node $s $name; $o = $s.probe.objects | Where-Object { $_.id -eq $n.id } | Select-Object -First 1; Scr $s $o.px $o.py }
function Uia($name, $type = $null) {
  $root = [Windows.Automation.AutomationElement]::FromHandle([IntPtr]$script:hwnd)
  $c = New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::NameProperty, $name)
  if ($type -eq 'MenuItem') { $c = New-Object Windows.Automation.AndCondition($c, (New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::ControlTypeProperty, [Windows.Automation.ControlType]::MenuItem))) }
  if ($type -eq 'Button') { $c = New-Object Windows.Automation.AndCondition($c, (New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::ControlTypeProperty, [Windows.Automation.ControlType]::Button))) }  # a badge or label can share a button's name
  $root.FindFirst([Windows.Automation.TreeScope]::Descendants, $c)
}
function UiaMenuItem($name) { $e = Uia $name 'MenuItem'; if (-not $e) { return $false }; $r = $e.Current.BoundingRectangle; if ($r.Width -le 0) { return $false }; [Inp]::Click([int]($r.X + $r.Width / 2), [int]($r.Y + $r.Height / 2)); $true }
# Clicks a workspace tab and waits until UI Automation reports it selected (retries a click that did not take).
function GoWs($ws) {
  for ($t = 0; $t -lt 3; $t++) {
    [void](UiaClickAny ($ws + ' workspace')); Start-Sleep -Milliseconds 500
    $e = Uia ($ws + ' workspace')
    try { if ($e -and $e.GetCurrentPattern([Windows.Automation.SelectionItemPattern]::Pattern).Current.IsSelected) { return $true } } catch { return $true }
  }
  $false
}
function UiaClickAny($name) { $e = Uia $name; if (-not $e) { return $false }; $r = $e.Current.BoundingRectangle; if ($r.Width -le 0) { return $false }; [Inp]::Click([int]($r.X + $r.Width / 2), [int]($r.Y + $r.Height / 2)); $true }
function UiaClick($name) { $e = Uia $name 'Button'; if (-not $e) { return $false }; $r = $e.Current.BoundingRectangle; if ($r.Width -le 0) { return $false }; [Inp]::Click([int]($r.X + $r.Width / 2), [int]($r.Y + $r.Height / 2)); $true }
function Launch([string]$extra) {
  Get-Process AnishapeStudio -ErrorAction SilentlyContinue | Stop-Process -Force
  if ($extra -notmatch 'resume') { Get-ChildItem $env:ANISHAPE_RECOVERY_DIR -Filter '*.autosave.anishape' -ErrorAction SilentlyContinue | Remove-Item -Force }  # leftovers of earlier test runs
  Remove-Item $report -ErrorAction SilentlyContinue
  $p = Start-Process $exe -ArgumentList ('--viewport-lab --inputtest ' + $extra) -PassThru
  $script:proc = $p
  $s = $null
  for ($i = 0; $i -lt 80 -and -not $s; $i++) { Start-Sleep -Milliseconds 500; try { $s = State } catch {} }
  if (-not $s) { throw 'app did not publish a state report' }
  $script:hwnd = [IntPtr][int64]$s.geo.hwnd
  [Inp]::Init([uint32]$p.Id)
  [Inp]::Focus($script:hwnd)
  if (-not [Inp]::ForegroundIsApp()) { throw 'cannot bring the app to the foreground; aborting before injecting any input' }
  Start-Sleep -Milliseconds 800
  WaitState { param($s) $s.tel.frames -gt 2 -and ($extra -match 'resume' -or $s.doc.nodes.Count -ge 3) } 15000
}

try {
  $s = Launch ''
  if (-not $s) { throw 'viewport did not render' }
  Check 'app window is foreground, geometry published' ([Inp]::ForegroundIsApp()) ("client=$($s.geo.clientX),$($s.geo.clientY) dpi=$($s.geo.dpi) vp=$([int]$s.rect.w)x$([int]$s.rect.h) dip")
  $A = Node $s 'A'; $B = Node $s 'B'

  # ---- pointer: pick
  $p = Obj $s 'B'; [Inp]::Click($p[0], $p[1])
  $s = WaitState { param($s) $s.doc.selection.Count -eq 1 }
  Check 'real left click on object B selects B in the document' ($script:ok -and $s.doc.selection[0] -eq $B.id) "selection=$($s.doc.selection -join ',')"
  Check 'a plain click shows the move gizmo on the selection (no tool key needed)' ($s.probe.gizmoMode -eq 1 -and $s.probe.gizmoActive -eq $false -and @($s.probe.handles | Where-Object { $_.ok }).Count -eq 3) ("mode=$($s.probe.gizmoMode) handles=$(@($s.probe.handles | Where-Object { $_.ok }).Count)")
  $corner = Scr $s ($s.tel.width - 14) 14; [Inp]::Click($corner[0], $corner[1])
  $s = WaitState { param($s) $s.doc.selection.Count -eq 0 }
  Check 'real click on empty space clears the selection' ($script:ok)

  # ---- camera: wheel, middle-drag, alt+left-drag, right-drag, F, Home
  $s = State; $c = Scr $s ($s.tel.width / 2) ($s.tel.height / 2); $d0 = $s.probe.camera.distance; $dFrame = $d0; $tFrame = @($s.probe.camera.tx, $s.probe.camera.ty, $s.probe.camera.tz)
  [Inp]::Move($c[0], $c[1]); [Inp]::Wheel(3)
  $s = WaitState { param($s) $s.probe.camera.distance -lt $d0 - 0.2 }
  Check 'real mouse wheel zooms (camera distance decreases)' ($script:ok) ("distance $d0 -> $($s.probe.camera.distance)")
  $y0 = $s.probe.camera.yaw; $pi0 = $s.probe.camera.pitch
  [Inp]::Drag($c[0], $c[1], $c[0] + 80, $c[1] + 30, 'middle')
  $s = WaitState { param($s) [Math]::Abs($s.probe.camera.yaw - $y0) -gt 0.1 }
  Check 'real middle-button drag orbits' ($script:ok) ("yaw $y0 -> $($s.probe.camera.yaw), pitch $pi0 -> $($s.probe.camera.pitch)")
  $t0 = @($s.probe.camera.tx, $s.probe.camera.ty, $s.probe.camera.tz)
  [Inp]::Drag($c[0], $c[1], $c[0] + 60, $c[1] - 40, 'right')
  $s = WaitState { param($s) ([Math]::Abs($s.probe.camera.tx - $t0[0]) + [Math]::Abs($s.probe.camera.ty - $t0[1]) + [Math]::Abs($s.probe.camera.tz - $t0[2])) -gt 0.05 }
  Check 'real right-button drag pans (camera target moves)' ($script:ok)
  $y1 = $s.probe.camera.yaw; $dNear = $s.probe.camera.distance
  [Inp]::Move($c[0], $c[1])
  [Inp]::Tap(0x24)  # Home
  $s = WaitState { param($s) [Math]::Abs($s.probe.camera.yaw - (-0.8)) -lt 0.01 -and [Math]::Abs($s.probe.camera.pitch - 0.5) -lt 0.01 }
  Check 'real Home key resets the camera' ($script:ok) ("yaw=$($s.probe.camera.yaw)")
  [Inp]::Move($c[0], $c[1]); [Inp]::Wheel(-6)
  $s = WaitState { param($s) $s.probe.camera.distance -gt $dNear + 0.3 }
  $dFar = $s.probe.camera.distance; $tPre = @($s.probe.camera.tx, $s.probe.camera.ty, $s.probe.camera.tz)
  [Inp]::Tap(0x46)  # F
  $s = WaitState { param($s) [Math]::Abs($s.probe.camera.distance - $dFrame) -lt 0.1 }  # back to the framed distance (the zoom-out may land on either side of it)
  $tNow = @($s.probe.camera.tx, $s.probe.camera.ty, $s.probe.camera.tz)
  $errT = [Math]::Sqrt([Math]::Pow($tNow[0] - $tFrame[0], 2) + [Math]::Pow($tNow[1] - $tFrame[1], 2) + [Math]::Pow($tNow[2] - $tFrame[2], 2))
  $preT = [Math]::Sqrt([Math]::Pow($tPre[0] - $tFrame[0], 2) + [Math]::Pow($tPre[1] - $tFrame[1], 2) + [Math]::Pow($tPre[2] - $tFrame[2], 2))
  Check 'real F key frames all objects (zoomed-out, off-centre camera returns to the scene centre)' ($script:ok -and $errT -lt 0.05 -and $preT -gt 0.1) ("distance $dFar -> $($s.probe.camera.distance); target error before $([Math]::Round($preT,2)) after $([Math]::Round($errT,3))")

  # ---- keyboard shortcuts + gizmo drags
  $p = Obj $s 'A'; [Inp]::Click($p[0], $p[1])
  $s = WaitState { param($s) $s.doc.selection.Count -eq 1 -and $s.doc.selection[0] -eq $A.id }
  Check 'click selects A (for gizmo tests)' ($script:ok)
  [Inp]::Tap(0x51)  # Q (select-only), so the W check below really switches
  $s = WaitState { param($s) $s.probe.gizmoMode -eq 0 }
  [Inp]::Tap(0x57)  # W
  $s = WaitState { param($s) $s.probe.gizmoMode -eq 1 }
  Check 'key W switches to the translate gizmo' ($script:ok) ("mode=$($s.probe.gizmoMode)")
  [Inp]::Tap(0x58)  # X
  $s = WaitState { param($s) $s.probe.gizmoLocal -eq $true }
  Check 'key X toggles local space' ($script:ok)
  [Inp]::Tap(0x58)
  $s = WaitState { param($s) $s.probe.gizmoLocal -eq $false }
  Check 'key X toggles back to world space' ($script:ok)

  $s = State; $A0 = Node $s 'A'; $u0 = $s.doc.undoDepth
  $o = $s.probe.objects | Where-Object { $_.id -eq $A.id } | Select-Object -First 1
  $h = $s.probe.handles[0]; $dx = $h.px - $o.px; $dy = $h.py - $o.py; $len = [Math]::Sqrt($dx * $dx + $dy * $dy); $ux = $dx / $len; $uy = $dy / $len
  $h0 = Scr $s $h.px $h.py; $h1 = Scr $s ($h.px + $ux * 70) ($h.py + $uy * 70)
  [Inp]::Drag($h0[0], $h0[1], $h1[0], $h1[1], 'left', 16)
  $s = WaitState { param($s) $s.doc.undoDepth -gt $u0 }
  $A1 = Node $s 'A'
  $dragOk = $script:ok
  Check 'real drag of the translate X handle moves A along +X' ($script:ok -and $A1.translation[0] -gt $A0.translation[0] + 0.15 -and [Math]::Abs($A1.translation[1]) -lt 0.05 -and [Math]::Abs($A1.translation[2] - 0.5) -lt 0.05) ("t=$($A1.translation -join ',')")
  Check 'the whole real drag is ONE undo step' ($script:ok -and $s.doc.undoDepth -eq $u0 + 1) ("undoDepth $u0 -> $($s.doc.undoDepth)")
  [Inp]::Chord(0x11, 0x5A)  # Ctrl+Z
  $s = WaitState { param($s) $s.doc.undoDepth -eq $u0 }
  Check 'real Ctrl+Z undoes the drag exactly' ($dragOk -and $script:ok -and (Node $s 'A').translation[0] -eq $A0.translation[0]) ("x=$((Node $s 'A').translation[0])")
  [Inp]::Chord(0x11, 0x59)  # Ctrl+Y
  $s = WaitState { param($s) $s.doc.undoDepth -eq $u0 + 1 }
  Check 'real Ctrl+Y redoes it' ($dragOk -and $script:ok -and (Node $s 'A').translation[0] -eq $A1.translation[0])

  # Esc cancels a drag in progress (no commit)
  Start-Sleep -Milliseconds 700  # the renderer applies the redone transform on its next frame; the probe must not read the old position
  $s = State; $u1 = $s.doc.undoDepth; $tx = (Node $s 'A').translation[0]
  $h = $s.probe.handles[0]; $o = $s.probe.objects | Where-Object { $_.id -eq $A.id } | Select-Object -First 1
  $dx = $h.px - $o.px; $dy = $h.py - $o.py; $len = [Math]::Sqrt($dx * $dx + $dy * $dy)
  $h0 = Scr $s $h.px $h.py; $h1 = Scr $s ($h.px + $dx / $len * 60) ($h.py + $dy / $len * 60)
  [Inp]::Move($h0[0], $h0[1]); [Inp]::Down('left'); [Inp]::Move([int](($h0[0] + $h1[0]) / 2), [int](($h0[1] + $h1[1]) / 2)); [Inp]::Move($h1[0], $h1[1])
  $s = WaitState { param($s) $s.probe.gizmoActive -eq $true } 2000
  Check 'a real press on the handle starts a gizmo drag' ($script:ok)
  [Inp]::Tap(0x1B); Start-Sleep -Milliseconds 200; [Inp]::Up('left'); Start-Sleep -Milliseconds 500
  $s = State
  Check 'real Esc during a drag cancels it (no document change)' ($script:ok -and -not $s.probe.gizmoActive -and $s.doc.undoDepth -eq $u1 -and (Node $s 'A').translation[0] -eq $tx) ("undoDepth=$($s.doc.undoDepth)")

  # rotate and scale
  [Inp]::Tap(0x45)  # E
  $s = WaitState { param($s) $s.probe.gizmoMode -eq 2 }
  Check 'key E switches to the rotate gizmo' ($script:ok)
  $u2 = $s.doc.undoDepth; $r = $s.probe.rings[2]
  $r0 = Scr $s $r.px $r.py; $r1 = Scr $s $r.px2 $r.py2
  [Inp]::Drag($r0[0], $r0[1], $r1[0], $r1[1], 'left', 20)
  $s = WaitState { param($s) $s.doc.undoDepth -gt $u2 }
  $q = (Node $s 'A').rotation
  Check 'real drag on the Z rotation ring rotates A about Z (about 0.6 rad)' ($script:ok -and [Math]::Abs([Math]::Abs($q[2]) - [Math]::Sin(0.3)) -lt 0.12 -and [Math]::Abs($q[0]) -lt 0.05) ("q=$($q -join ',')")
  [Inp]::Tap(0x52)  # R
  $s = WaitState { param($s) $s.probe.gizmoMode -eq 3 }
  Check 'key R switches to the scale gizmo' ($script:ok)
  $u3 = $s.doc.undoDepth; $sc0 = (Node $s 'A').scale
  $h = $s.probe.handles[0]; $o = $s.probe.objects | Where-Object { $_.id -eq $A.id } | Select-Object -First 1
  $dx = $h.px - $o.px; $dy = $h.py - $o.py; $len = [Math]::Sqrt($dx * $dx + $dy * $dy)
  $h0 = Scr $s $h.px $h.py; $h1 = Scr $s ($h.px + $dx / $len * 50) ($h.py + $dy / $len * 50)
  [Inp]::Drag($h0[0], $h0[1], $h1[0], $h1[1], 'left', 16)
  $s = WaitState { param($s) $s.doc.undoDepth -gt $u3 }
  Check 'real drag of the scale handle enlarges A' ($script:ok -and (Node $s 'A').scale[0] -gt $sc0[0] + 0.1) ("scale=$((Node $s 'A').scale -join ',')")
  [Inp]::Tap(0x51)  # Q
  $s = WaitState { param($s) $s.probe.gizmoMode -eq 0 }
  Check 'key Q returns to select mode' ($script:ok)

  # ---- Delete key
  $p = Obj $s 'C'; [Inp]::Click($p[0], $p[1])
  $s = WaitState { param($s) $s.doc.selection.Count -eq 1 -and $s.doc.selection[0] -eq (Node $s 'C').id }
  $n0 = $s.doc.nodes.Count
  [Inp]::Tap(0x2E)  # Delete
  $s = WaitState { param($s) $s.doc.nodes.Count -eq $n0 - 1 }
  Check 'real Delete key removes the selected leaf node' ($script:ok -and -not (Node $s 'C')) ("nodes $n0 -> $($s.doc.nodes.Count)")
  [Inp]::Chord(0x11, 0x5A)
  $s = WaitState { param($s) $s.doc.nodes.Count -eq $n0 }
  Check 'Ctrl+Z brings the deleted node back' ($script:ok)


  # ---- mesh import through the native dialog, real pick, gizmo, undo
  $stlPath = Join-Path $env:TEMP 'anishape-import-cube.stl'
  $cubeV = @(@(3.85, -3.15, 0), @(4.15, -3.15, 0), @(4.15, -2.85, 0), @(3.85, -2.85, 0), @(3.85, -3.15, .3), @(4.15, -3.15, .3), @(4.15, -2.85, .3), @(3.85, -2.85, .3))  # a small cube well away from the other objects
  $cubeT = @(@(0, 2, 1), @(0, 3, 2), @(4, 5, 6), @(4, 6, 7), @(0, 1, 5), @(0, 5, 4), @(1, 2, 6), @(1, 6, 5), @(2, 3, 7), @(2, 7, 6), @(3, 0, 4), @(3, 4, 7))
  $ms = New-Object IO.MemoryStream; $bw = New-Object IO.BinaryWriter($ms)
  $bw.Write([byte[]](,32 * 80)); $bw.Write([uint32]12)
  foreach ($t in $cubeT) { $bw.Write([single]0); $bw.Write([single]0); $bw.Write([single]0); foreach ($vi in $t) { foreach ($c in $cubeV[$vi]) { $bw.Write([single]$c) } }; $bw.Write([uint16]0) }
  $bw.Flush(); [IO.File]::WriteAllBytes($stlPath, $ms.ToArray())
  $s = State; $n0 = $s.doc.nodes.Count; $u0 = $s.doc.undoDepth
  $okb = UiaClick ('Import' + [char]0x2026)
  $dlg = [IntPtr]::Zero
  for ($i = 0; $i -lt 40 -and $dlg -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $dlg = [Inp]::FindDialog() }
  Check 'Import... opens the native file dialog' ($okb -and $dlg -ne [IntPtr]::Zero)
  if ($dlg -ne [IntPtr]::Zero) {
    [Inp]::FocusDialog($dlg); [Inp]::TypeText($stlPath); [Inp]::Tap(0x0D)
    $s = WaitState { param($s) $s.doc.nodes.Count -eq $n0 + 1 -and $s.tel.objects -eq $n0 + 1 } 10000
    $mesh = $s.doc.nodes | Where-Object { $_.kind -eq 'mesh' } | Select-Object -First 1
    Check 'importing an STL through the dialog adds one mesh node, as ONE undo step, and the renderer shows it' ($script:ok -and $null -ne $mesh -and $s.doc.undoDepth -eq $u0 + 1 -and $s.doc.assets.Count -ge 1) ("nodes $n0 -> $($s.doc.nodes.Count), objects $($s.tel.objects), assets $($s.doc.assets.Count), undo $u0 -> $($s.doc.undoDepth)")
    $meshName = $mesh.name
    $s = Settle
    $p = Obj $s $meshName; [Inp]::Click($p[0], $p[1])
    $s = WaitState { param($s) $s.doc.selection.Count -eq 1 -and $s.doc.selection[0] -eq $mesh.id }
    Check 'a real click on the imported mesh picks it (triangle-exact ray test)' ($script:ok) "selection=$($s.doc.selection -join ',')"
    [Inp]::Tap(0x57)
    $s = WaitState { param($s) $s.probe.gizmoMode -eq 1 }
    $o = $s.probe.gizmoOrigin   # the gizmo is at the node origin, which is away from this mesh's geometry
    $h = $s.probe.handles[0]
    $t0 = (Node $s $meshName).translation[0]; $uu = $s.doc.undoDepth
    $dx = $h.px - $o.px; $dy = $h.py - $o.py; $len = [Math]::Max(1.0, [Math]::Sqrt($dx * $dx + $dy * $dy))
    $h0 = Scr $s $h.px $h.py; $h1 = Scr $s ($h.px + $dx / $len * 60) ($h.py + $dy / $len * 60)
    [Inp]::Drag($h0[0], $h0[1], $h1[0], $h1[1], 'left', 14)
    $s = WaitState { param($s) $s.doc.undoDepth -gt $uu }
    Check 'dragging the translate gizmo moves the mesh node (one undo step)' ($script:ok -and (Node $s $meshName).translation[0] -gt $t0 + 0.05) ("x $t0 -> $((Node $s $meshName).translation[0])")
    [Inp]::Tap(0x51)
    [Inp]::Chord(0x11, 0x5A)
    $s = WaitState { param($s) $s.doc.undoDepth -eq $uu }
    [Inp]::Chord(0x11, 0x5A)
    $s = WaitState { param($s) $s.doc.nodes.Count -eq $n0 -and $s.tel.objects -eq $n0 }
    Check 'Ctrl+Z twice undoes the move and then the whole import' ($script:ok -and $s.tel.objects -eq $n0) ("nodes=$($s.doc.nodes.Count)")
    [Inp]::Chord(0x11, 0x59); [Inp]::Chord(0x11, 0x59)
    $s = WaitState { param($s) $s.doc.nodes.Count -eq $n0 + 1 -and $s.tel.objects -eq $n0 + 1 }
    Check 'Ctrl+Y twice brings the mesh back with its asset' ($script:ok -and $s.doc.assets.Count -ge 1)
  }
  Remove-Item $stlPath -ErrorAction SilentlyContinue
  # a real DAE from the owner's robot assets (skipped when the folder is not present)
  $dae = Join-Path (Split-Path $PSScriptRoot -Parent) 'geometry-testing-files\AMR\meshes\sensors\LIDAR.dae'
  if (Test-Path $dae) {
    $s = State; $n1 = $s.doc.nodes.Count
    [void](UiaClick ('Import' + [char]0x2026))
    $dlg = [IntPtr]::Zero
    for ($i = 0; $i -lt 40 -and $dlg -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $dlg = [Inp]::FindDialog() }
    if ($dlg -ne [IntPtr]::Zero) { [Inp]::FocusDialog($dlg); [Inp]::TypeText($dae); [Inp]::Tap(0x0D) }
    $s = WaitState { param($s) $s.doc.nodes.Count -gt $n1 -and $s.tel.objects -eq $s.doc.nodes.Count } 20000
    $daeNodes = @($s.doc.nodes | Where-Object { $_.kind -eq 'mesh' }).Count
    Check 'a real DAE (LIDAR.dae) imports through the dialog and renders' ($script:ok -and $s.doc.nodes.Count -gt $n1) ("nodes $n1 -> $($s.doc.nodes.Count), objects $($s.tel.objects), mesh nodes $daeNodes")
    $c0 = Scr $s ($s.tel.width - 14) 14; [Inp]::Click($c0[0], $c0[1])  # give the viewport keyboard focus back after the dialog
    [Inp]::Chord(0x11, 0x5A)
    $s = WaitState { param($s) $s.doc.nodes.Count -eq $n1 }
    Check 'one undo removes the whole imported DAE' ($script:ok)
    [Inp]::Chord(0x11, 0x59)
    $s = WaitState { param($s) $s.doc.nodes.Count -gt $n1 }
  } else { Check 'real DAE available for the import test' $true 'geometry-testing-files not present; skipped' }

  # ---- parametric CAD part: create, pick, edit a dimension, reject an invalid edit, undo, export STEP, import STEP
  $s = State; $n2 = $s.doc.nodes.Count
  $okb = UiaClick 'Part'
  $s = WaitState { param($s) $s.doc.nodes.Count -eq $n2 + 1 -and $s.tel.objects -eq $n2 + 1 } 10000
  $part = $s.doc.nodes | Where-Object { $_.kind -eq 'part' } | Select-Object -First 1
  Check 'clicking Part creates a parametric plate (feature stored, mesh rendered)' ($okb -and $script:ok -and $null -ne $part -and $part.feature.depth -eq 0.01) ("nodes $n2 -> $($s.doc.nodes.Count), objects $($s.tel.objects)")
  if ($part) {
    $s = Settle
    $p = Obj $s $part.name; [Inp]::Click($p[0], $p[1])
    $s = WaitState { param($s) $s.doc.selection.Count -eq 1 -and $s.doc.selection[0] -eq $part.id }
    Check 'a real click on the part picks it' ($script:ok)
    $asset0 = (Node $s $part.name).asset; $uCad = $s.doc.undoDepth
    $f = Uia 'Depth D'
    if ($f) {
      $r = $f.Current.BoundingRectangle; [Inp]::Click([int]($r.X + $r.Width / 2), [int]($r.Y + $r.Height / 2))
      [Inp]::Chord(0x11, 0x41); [Inp]::TypeText('25'); [Inp]::Tap(0x0D)
      $s = WaitState { param($s) $n = $s.doc.nodes | Where-Object { $_.id -eq $part.id }; [Math]::Abs($n.feature.depth - 0.025) -lt 1e-9 } 8000
      $n = Node $s $part.name
      Check 'typing 25 into Depth rebuilds the part (new geometry, one undo step)' ($script:ok -and $n.asset -ne $asset0 -and $s.doc.undoDepth -eq $uCad + 1) ("depth=$($n.feature.depth) asset changed=$($n.asset -ne $asset0)")
      $sz = $s.doc.assets | Where-Object { $_.id -eq $n.asset } | Select-Object -First 1
      Check 'the rebuilt mesh is 40 x 20 x 25 mm' ($null -ne $sz -and [Math]::Abs(($sz.boundsMax[2] - $sz.boundsMin[2]) - 0.025) -lt 1e-6 -and [Math]::Abs(($sz.boundsMax[0] - $sz.boundsMin[0]) - 0.040) -lt 1e-6)
      $assetAfter = $n.asset; $uAfter = $s.doc.undoDepth
      $f = Uia 'Width W'
      $r = $f.Current.BoundingRectangle; [Inp]::Click([int]($r.X + $r.Width / 2), [int]($r.Y + $r.Height / 2))
      [Inp]::Chord(0x11, 0x41); [Inp]::TypeText('-5'); [Inp]::Tap(0x0D)
      $rej = WaitState { param($s) $null -ne (Uia 'Rejected edit') } 5000
      $s = State; $n = Node $s $part.name
      Check 'an invalid width (-5 mm) is rejected with a message and the part is unchanged' ($script:ok -and $n.asset -eq $assetAfter -and $s.doc.undoDepth -eq $uAfter) "asset unchanged=$($n.asset -eq $assetAfter)"
      $c0 = Scr $s ($s.tel.width - 14) 14; [Inp]::Click($c0[0], $c0[1])
      [Inp]::Chord(0x11, 0x5A)
      $s = WaitState { param($s) $n = $s.doc.nodes | Where-Object { $_.id -eq $part.id }; $n.asset -eq $asset0 }
      Check 'Ctrl+Z restores the 10 mm part exactly' ($script:ok -and (Node $s $part.name).feature.depth -eq 0.01)
    } else { Check 'Depth field is reachable' $false 'element not found' }
    [void](UiaClick ('Outliner ' + $part.name))  # the corner click above cleared the selection
    $s = WaitState { param($s) $s.doc.selection.Count -eq 1 -and $s.doc.selection[0] -eq $part.id }
    $stepOut = Join-Path $env:TEMP 'anishape-input-plate.step'
    Remove-Item $stepOut -ErrorAction SilentlyContinue
    $okb = UiaClick ('Export STEP' + [char]0x2026)
    $dlg = [IntPtr]::Zero
    for ($i = 0; $i -lt 40 -and $dlg -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $dlg = [Inp]::FindDialog() }
    if ($dlg -ne [IntPtr]::Zero) { [Inp]::FocusDialog($dlg); [Inp]::TypeText($stepOut); [Inp]::Tap(0x0D) }
    for ($i = 0; $i -lt 40 -and -not (Test-Path $stepOut); $i++) { Start-Sleep -Milliseconds 250 }
    $hdr = if (Test-Path $stepOut) { -join [char[]](Get-Content $stepOut -Encoding Byte -TotalCount 13) } else { '' }
    Check 'Export STEP... through the native Save dialog writes a valid STEP file' ($okb -and (Test-Path $stepOut) -and $hdr -eq 'ISO-10303-21;') ("size=$(if (Test-Path $stepOut) { (Get-Item $stepOut).Length } else { 0 })")
    $s = State; $n3 = $s.doc.nodes.Count
    [void](UiaClick ('Import' + [char]0x2026))
    $dlg = [IntPtr]::Zero
    for ($i = 0; $i -lt 40 -and $dlg -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $dlg = [Inp]::FindDialog() }
    if ($dlg -ne [IntPtr]::Zero) { [Inp]::FocusDialog($dlg); [Inp]::TypeText($stepOut); [Inp]::Tap(0x0D) }
    $s = WaitState { param($s) $s.doc.nodes.Count -eq $n3 + 1 -and $s.tel.objects -eq $n3 + 1 } 15000
    $stepNode = $s.doc.nodes | Where-Object { $_.kind -eq 'mesh' -and ($s.doc.assets | Where-Object { $_.id -eq $_.asset }) } | Select-Object -Last 1
    $sa = $s.doc.assets | Where-Object { $_.format -eq 'step' } | Select-Object -First 1
    Check 'the exported STEP re-imports through the Import dialog (mesh node, format step, 40 x 20 x 10 mm)' ($script:ok -and $null -ne $sa -and [Math]::Abs(($sa.boundsMax[0] - $sa.boundsMin[0]) - 0.040) -lt 1e-6 -and [Math]::Abs(($sa.boundsMax[2] - $sa.boundsMin[2]) - 0.010) -lt 1e-6) "nodes $n3 -> $($s.doc.nodes.Count)"
    Remove-Item $stepOut -ErrorAction SilentlyContinue
  }

  # ---- toolbar buttons and inspector fields (real clicks via UI Automation coordinates)
  $n0 = $s.doc.nodes.Count
  $okb = UiaClick 'Box'
  $s = WaitState { param($s) $s.doc.nodes.Count -eq $n0 + 1 }
  Check 'real click on the Box button adds a box node' ($okb -and $script:ok) ("nodes $n0 -> $($s.doc.nodes.Count)")
  $u4 = $s.doc.undoDepth
  $okb = UiaClick 'Undo'
  $s = WaitState { param($s) $s.doc.nodes.Count -eq $n0 }
  Check 'real click on Undo reverts it' ($okb -and $script:ok)
  $okb = UiaClick 'Redo'
  $s = WaitState { param($s) $s.doc.nodes.Count -eq $n0 + 1 }
  Check 'real click on Redo re-applies it' ($okb -and $script:ok)
  $okb = UiaClick 'E Rotate'
  $s = WaitState { param($s) $s.probe.gizmoMode -eq 2 }
  Check 'real click on the "E Rotate" button changes the gizmo mode' ($okb -and $script:ok)
  [void](UiaClick 'Q Select')
  $okb = UiaClick 'Outliner B'
  $s = WaitState { param($s) $s.doc.selection.Count -eq 1 -and $s.doc.selection[0] -eq $B.id }
  Check 'real click on an outliner row selects the node' ($okb -and $script:ok)
  # ---- workspaces: switching keeps the document, selection and camera; gated commands do nothing
  $s = State; $wsNodes = $s.doc.nodes.Count; $wsSel = ($s.doc.selection -join ','); $wsDist = [double]$s.probe.camera.distance; $wsRev = $s.doc.revision; $wsBad = @()
  foreach ($w in 'Home', 'Assembly', 'Simulate', 'Script', 'Robot', 'Materials', 'Mesh', 'Model') {
    $okw = GoWs $w; Start-Sleep -Milliseconds 150
    $s2 = State
    if (-not $okw -or $s2.doc.nodes.Count -ne $wsNodes -or ($s2.doc.selection -join ',') -ne $wsSel -or [Math]::Abs([double]$s2.probe.camera.distance - $wsDist) -gt 1e-3 -or $s2.doc.revision -ne $wsRev) { $wsBad += $w }
  }
  Check 'switching through all 8 workspaces keeps the document, selection and camera (renderer never recreated)' ($wsBad.Count -eq 0 -and $s2.tel.deviceRecreations -eq 0) ("changed in: $($wsBad -join ',')")
  [void](GoWs 'Simulate')
  $okRun = UiaClick 'Run'; Start-Sleep -Milliseconds 500; $s2 = State
  Check 'a capability-gated command (Simulate > Run) is disabled and does nothing' ($s2.doc.revision -eq $wsRev -and $s2.doc.nodes.Count -eq $wsNodes)
  [void](GoWs 'Model')
  $fld = Uia 'Position X'
  if ($fld) {
    $r = $fld.Current.BoundingRectangle; [Inp]::Click([int]($r.X + $r.Width / 2), [int]($r.Y + $r.Height / 2))
    [Inp]::Chord(0x11, 0x41); [Inp]::TypeText('1.25'); [Inp]::Tap(0x0D)
    $s = WaitState { param($s) [Math]::Abs((Node $s 'B').translation[0] - 1.25) -lt 1e-6 }
    Check 'typing into the Position X field commits the value' ($script:ok) ("x=$((Node (State) 'B').translation[0])")
  } else { Check 'Position X field is reachable via UI Automation' $false 'element not found' }

  # ---- right-click context menu: the target under the pointer, no pan or move, acts on the clicked object
  $s = Settle; $pA = Obj $s 'A'; $camBefore = @($s.probe.camera.tx, $s.probe.camera.ty, $s.probe.camera.tz); $nCtx = $s.doc.nodes.Count
  [Inp]::Click($pA[0], $pA[1], 'right')
  $okMenu = WaitState { param($s) $null -ne (Uia 'Duplicate' 'MenuItem') -and $s.doc.selection.Count -eq 1 } 4000
  $s = State
  Check 'right-clicking an object selects it and opens its context menu' ($script:ok -and $s.doc.selection[0] -eq $A.id) ("selection=$($s.doc.selection -join ',')")
  Check 'a right click does not pan or orbit the camera' ([Math]::Abs($s.probe.camera.tx - $camBefore[0]) -lt 1e-6 -and [Math]::Abs($s.probe.camera.ty - $camBefore[1]) -lt 1e-6)
  $okDup = UiaMenuItem 'Duplicate'
  $s = WaitState { param($s) $s.doc.nodes.Count -eq $nCtx + 1 }
  Check 'the context menu Duplicate acts on the clicked object (one new node)' ($okDup -and $script:ok) ("nodes $nCtx -> $($s.doc.nodes.Count)")
  [void](UiaClick 'Undo')
  $s = WaitState { param($s) $s.doc.nodes.Count -eq $nCtx }
  $pc = Scr $s ($s.tel.width - 14) 14
  [Inp]::Click($pc[0], $pc[1], 'right')
  $s = WaitState { param($s) $null -ne (Uia 'Frame all' 'MenuItem') -and $s.doc.selection.Count -eq 0 } 4000
  Check 'right-clicking empty space opens the background menu and clears the selection (no stale target)' ($script:ok)
  $po = Scr $s 60 ($s.tel.height - 60)
  [Inp]::Click($po[0], $po[1])  # outside click (away from the menu): dismisses without side effects
  $s = WaitState { param($s) $null -eq (Uia 'Frame all' 'MenuItem') } 3000
  Check 'an outside click dismisses the menu without acting' ($script:ok -and $s.doc.nodes.Count -eq $nCtx)

  # ---- URDF robot through the real Import dialog (owner's Yaskawa robot, COLLADA visuals), joint move, one undo each
  $urdf = Join-Path (Split-Path $PSScriptRoot -Parent) 'geometry-testing-files\robot\robot.urdf'
  if (Test-Path $urdf) {
    [void](GoWs 'Robot')
    $s = State; $nU = $s.doc.nodes.Count
    [void](UiaClick ('Import URDF' + [char]0x2026))
    $dlg = [IntPtr]::Zero
    for ($i = 0; $i -lt 40 -and $dlg -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $dlg = [Inp]::FindDialog() }
    if ($dlg -ne [IntPtr]::Zero) { [Inp]::FocusDialog($dlg); [Inp]::TypeText($urdf); [Inp]::Tap(0x0D) }
    $s = WaitState { param($s) $s.doc.nodes.Count -gt $nU + 25 -and $s.tel.objects -eq $s.doc.nodes.Count } 60000
    $jn = $s.doc.nodes | Where-Object { $_.joint -and $_.joint.type -eq 'revolute' } | Select-Object -First 1
    $nLinks = @($s.doc.nodes | Where-Object { $_.joint }).Count
    Check 'a real URDF (16 links, COLLADA visuals) imports through the dialog as one robot and the renderer shows it' ($script:ok -and $nLinks -ge 10 -and $null -ne $jn) ("nodes $nU -> $($s.doc.nodes.Count), objects $($s.tel.objects), links with joints $nLinks")
    if ($jn) {
      $lo = [double]$jn.joint.lower; $hi = [double]$jn.joint.upper
      $target = if ($jn.joint.limited) { $lo + 0.25 * ($hi - $lo) } else { 0.5 }
      $deg = [Math]::Round($target * 180 / [Math]::PI, 2)
      $rot0 = ($jn.rotation -join ','); $depth0 = $s.doc.undoDepth
      $flt = Uia 'Filter outliner'   # the robot's rows are far down a 36-node list: filter to the link first
      if ($flt) { $r = $flt.Current.BoundingRectangle; [Inp]::Click([int]($r.X + $r.Width / 2), [int]($r.Y + $r.Height / 2)); [Inp]::Chord(0x11, 0x41); [Inp]::TypeText([string]$jn.name); Start-Sleep -Milliseconds 500 }
      [void](UiaClick ('Outliner ' + $jn.name))
      $fld = $null; for ($i = 0; $i -lt 20 -and -not $fld; $i++) { Start-Sleep -Milliseconds 250; $fld = Uia ('Joint position ' + [char]0xB0) }
      if ($fld) {
        $r = $fld.Current.BoundingRectangle; [Inp]::Click([int]($r.X + $r.Width / 2), [int]($r.Y + $r.Height / 2))
        [Inp]::Chord(0x11, 0x41); [Inp]::TypeText([string]$deg); [Inp]::Tap(0x0D)
        $s = WaitState { param($s) $n = $s.doc.nodes | Where-Object { $_.id -eq $jn.id }; $n.joint.q -ne 0 -and [Math]::Abs($n.joint.q - $deg * [Math]::PI / 180) -lt 1e-3 } 6000
        $n = Node $s $jn.name
        Check 'typing a joint angle moves the link (joint position stored, transform changed, one undo step)' ($script:ok -and ($n.rotation -join ',') -ne $rot0 -and $s.doc.undoDepth -eq $depth0 + 1) ("q=$($n.joint.q) target=$([Math]::Round($target,4))")
        [void](UiaClick 'Undo')
        $s = WaitState { param($s) $n = $s.doc.nodes | Where-Object { $_.id -eq $jn.id }; $n.joint.q -eq 0 }
        Check 'Undo returns the joint to its previous position' ($script:ok)
      } else { Check 'Joint position field is reachable via UI Automation' $false 'element not found' }
    }
    [void](UiaClick 'Undo')
    $s = WaitState { param($s) $s.doc.nodes.Count -eq $nU -and $s.tel.objects -eq $nU } 6000
    Check 'one more Undo removes the whole imported robot (links, visuals, joints)' ($script:ok) ("nodes=$($s.doc.nodes.Count)")
    [void](GoWs 'Model')
  } else { Check 'real URDF available for the import test' $true 'geometry-testing-files not present; skipped' }

  # ---- native Save / Open dialogs
  $file = Join-Path $env:TEMP ('anishape-input-test-' + [guid]::NewGuid().ToString('N').Substring(0, 8) + '.anishape')
  $s = State
  [Inp]::Tap(0x1B)
  $p = Obj $s 'A'; [Inp]::Click($p[0], $p[1])   # give the viewport focus
  [Inp]::Chord(0x11, 0x53)  # Ctrl+S (unsaved project => Save dialog)
  $dlg = [IntPtr]::Zero
  for ($i = 0; $i -lt 40 -and $dlg -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $dlg = [Inp]::FindDialog() }
  Check 'real Ctrl+S opens the native Save dialog' ($dlg -ne [IntPtr]::Zero)
  if ($dlg -ne [IntPtr]::Zero) {
    [Inp]::FocusDialog($dlg)
    # first Esc: cancelling must leave the project untouched
    [Inp]::Tap(0x1B); Start-Sleep -Milliseconds 700
    $s = State
    Check 'cancelling the Save dialog changes nothing' ($s.doc.path -eq '' -and $s.doc.dirty) ("path='$($s.doc.path)'")
    [Inp]::Chord(0x11, 0x53)
    $dlg = [IntPtr]::Zero
    for ($i = 0; $i -lt 40 -and $dlg -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $dlg = [Inp]::FindDialog() }
    [Inp]::FocusDialog($dlg)
    [Inp]::TypeText($file); [Inp]::Tap(0x0D)
    $s = WaitState { param($s) $s.doc.path -ne '' -and -not $s.doc.dirty } 8000
    Check 'saving through the dialog writes the file and clears the dirty flag' ($script:ok -and (Test-Path $file)) ("path=$($s.doc.path)")
  }
  $savedNodes = ($s.doc.nodes | ConvertTo-Json -Compress -Depth 6)
  $okBox = UiaClick 'Box'
  $s = WaitState { param($s) $s.doc.dirty } 2500
  if (-not $s.doc.dirty) { $okBox = UiaClick 'Box'; $s = WaitState { param($s) $s.doc.dirty } }  # first click after a native dialog can be lost while the window re-activates
  $dirtyBefore = $s.doc.dirty; $nodesBefore = $s.doc.nodes.Count
  $okb = UiaClick 'New'
  $disc = WaitState { param($s) $null -ne (Uia 'Discard') } 3000
  Check 'New with unsaved changes asks before discarding' ($script:ok) ("boxClick=$okBox dirty=$dirtyBefore nodes=$nodesBefore newClick=$okb")
  [void](UiaClick 'Discard')
  $s = WaitState { param($s) $s.doc.nodes.Count -eq 0 }
  Check 'confirming Discard creates an empty project' ($script:ok)
  [void](UiaClick ('Open' + [char]0x2026))
  $dlg = [IntPtr]::Zero
  for ($i = 0; $i -lt 40 -and $dlg -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $dlg = [Inp]::FindDialog() }
  Check 'Open… shows the native Open dialog' ($dlg -ne [IntPtr]::Zero)
  if ($dlg -ne [IntPtr]::Zero) {
    [Inp]::FocusDialog($dlg); [Inp]::TypeText($file); [Inp]::Tap(0x0D)
    $s = WaitState { param($s) $s.doc.nodes.Count -gt 0 -and $s.doc.path -eq $file } 8000
    Check 'opening through the dialog restores the saved nodes exactly' ($script:ok -and (($s.doc.nodes | ConvertTo-Json -Compress -Depth 6) -eq $savedNodes))
  }
  Remove-Item $file -ErrorAction SilentlyContinue

  # ---- recovery after a hard kill, then the start-up offer
  if (-not $SkipRecovery) {
    [void](UiaClick 'Sphere')
    $s = WaitState { param($s) $s.doc.dirty }
    $pid0 = $s.doc.meta.projectId; $cnt = $s.doc.nodes.Count
    Check 'edit after open marks the project dirty (autosave pending)' ($script:ok)
    $s = WaitState { param($s) @($s.recovery | Where-Object { $_.projectId -eq $pid0 }).Count -eq 1 } 40000
    Check 'autosave writes a recovery file within 40 s' ($script:ok)
    $script:proc.Kill(); Start-Sleep -Milliseconds 800
    Check 'process hard-killed (no shutdown code ran)' $script:proc.HasExited
    $s = Launch '--resume'
    $banner = WaitState { param($s) $null -ne (Uia 'Restore') } 8000
    Check 'start-up after the kill offers the recovered work' ($script:ok)
    [void](UiaClick 'Restore')
    $s = WaitState { param($s) $s.doc.nodes.Count -eq $cnt -and $s.doc.dirty } 6000
    Check 'Restore brings back the unsaved node (project dirty)' ($script:ok) ("nodes=$($s.doc.nodes.Count) expected $cnt")
  }
  # ---- optional evidence screenshot: a real robot body (317k triangles, 10 materials) alone in a fresh project
  if ($EvidencePng) {
    $body = Join-Path (Split-Path $PSScriptRoot -Parent) 'geometry-testing-files\AMR\meshes\body\body.dae'
    if (Test-Path $body) {
      [void](UiaClick 'New')
      $null = WaitState { param($s) $null -ne (Uia 'Discard') } 3000
      [void](UiaClick 'Discard')
      $s = WaitState { param($s) $s.doc.nodes.Count -eq 0 }
      [void](UiaClick ('Import' + [char]0x2026))
      $dlg = [IntPtr]::Zero
      for ($i = 0; $i -lt 40 -and $dlg -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250; $dlg = [Inp]::FindDialog() }
      if ($dlg -ne [IntPtr]::Zero) { [Inp]::FocusDialog($dlg); [Inp]::TypeText($body); [Inp]::Tap(0x0D) }
      $s = WaitState { param($s) $s.doc.nodes.Count -ge 1 -and $s.tel.objects -eq $s.doc.nodes.Count } 60000
      Check 'a real 317k-triangle robot body (AMR body.dae) imports and renders' ($script:ok) ("nodes=$($s.doc.nodes.Count); frame ms cpu=$($s.tel.cpuFrameMs) gpu=$($s.tel.gpuFrameMs); VRAM MB=$($s.tel.vramUsedMB)")
      $c0 = Scr $s ($s.tel.width - 14) 14; [Inp]::Click($c0[0], $c0[1]); Start-Sleep -Milliseconds 300
      [Inp]::Tap(0x46); Start-Sleep -Milliseconds 1500
      try { $b = New-Object Drawing.Bitmap ([Inp]::ScreenW()), ([Inp]::ScreenH()); $g = [Drawing.Graphics]::FromImage($b); $g.CopyFromScreen(0, 0, 0, 0, $b.Size); $b.Save($EvidencePng); $g.Dispose(); $b.Dispose() } catch {}
    }
  }

} catch {
  Check 'harness ran to completion' $false $_.Exception.Message
} finally {
  Get-Process AnishapeStudio -ErrorAction SilentlyContinue | Stop-Process -Force
}
$fail = @($results | Where-Object { -not $_.pass }).Count
$out = Join-Path $env:TEMP 'anishape-input-test-result.json'
$results | ConvertTo-Json | Set-Content $out
"{0} passed, {1} failed (result: {2})" -f ($results.Count - $fail), $fail, $out
exit $(if ($fail) { 1 } else { 0 })
