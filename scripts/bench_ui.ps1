# Measures end-to-end sidebar latency in the real app: click a nav item through
# UI Automation, then poll the accessibility tree until the view actually
# switched, and report elapsed milliseconds.
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File scripts/bench_ui.ps1

Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
namespace Bench { public class M {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint dx, uint dy, uint d, UIntPtr e);
} }
'@

$proc = Get-Process lumen -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $proc) { Write-Output 'NO_PROCESS'; exit 1 }
[void][Bench.M]::SetForegroundWindow($proc.MainWindowHandle)
Start-Sleep -Milliseconds 700
$root = [System.Windows.Automation.AutomationElement]::FromHandle($proc.MainWindowHandle)

function Find-Name($pattern) {
  $all = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
  foreach ($e in $all) {
    $n = [string]$e.Current.Name
    if ($n -and $n -like $pattern) { return $e }
  }
  return $null
}

function Wait-Name($pattern, $timeoutMs) {
  $sw = [System.Diagnostics.Stopwatch]::StartNew()
  while ($sw.ElapsedMilliseconds -lt $timeoutMs) {
    if (Find-Name $pattern) { return $sw.ElapsedMilliseconds }
  }
  return -1
}

# [nav label, text that proves the view switched]
$cases = @(
  @('远程会话', '远程 SSH 会话*'),
  @('全部书签', '*条书签*'),
  @('全部项目', 'VS Code 项目 ·*'),
  @('重复链接', '*重复收藏*'),
  @('全部书签', '*条书签*')
)

$results = @()
foreach ($case in $cases) {
  $navLabel = $case[0]; $probe = $case[1]
  $target = $null
  $all = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
  foreach ($e in $all) {
    $n = [string]$e.Current.Name
    if ($n -and $n -like "$navLabel*") { $target = $e; break }
  }
  if (-not $target) { $results += "$navLabel -> NOT_FOUND"; continue }
  $r = $target.Current.BoundingRectangle
  if ($r.Width -le 0) { $results += "$navLabel -> NO_RECT"; continue }
  $x = [int]($r.X + $r.Width / 2); $y = [int]($r.Y + $r.Height / 2)

  $sw = [System.Diagnostics.Stopwatch]::StartNew()
  [void][Bench.M]::SetCursorPos($x, $y)
  [Bench.M]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
  [Bench.M]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
  $clickMs = $sw.ElapsedMilliseconds

  # Poll the accessibility tree for the marker that proves the view switched.
  $sw2 = [System.Diagnostics.Stopwatch]::StartNew()
  $switched = -1
  while ($sw2.ElapsedMilliseconds -lt 3000) {
    if (Find-Name $probe) { $switched = $sw2.ElapsedMilliseconds; break }
  }
  $results += ("{0,-10} click={1}ms  view-switched={2}ms" -f $navLabel, $clickMs, $switched)
  Start-Sleep -Milliseconds 350
}

[void][Bench.M]::SetCursorPos(1600, 1040)
Write-Output '--- sidebar latency (real window, UI Automation) ---'
$results | ForEach-Object { Write-Output $_ }
