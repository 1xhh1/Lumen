// Generated copy of src-tauri/scripts/edge_tabs.ps1 for embedding.
static const char* const kEdgeTabsPs1 = R"LUMENPS1(# Lists every tab open in Chromium-family browsers (Edge, Chrome, Brave, ...)
# via UI Automation, plus the URL of each window's active tab.
#
# Two traps this script exists to avoid:
#   1. Get-Process returns ONE MainWindowHandle per process, but Chromium keeps
#      all of its windows inside a single process -- so EnumWindows is required.
#   2. GetClassName/GetWindowText must be marshalled as Unicode, otherwise the
#      class name comes back as a single character and nothing matches.
#
# The caller passes the output path through MANGOBOOK_PAGE_OUT because
# -EncodedCommand cannot carry script arguments.

$ErrorActionPreference = 'Stop'

$OutPath = $env:MANGOBOOK_PAGE_OUT
if ([string]::IsNullOrWhiteSpace($OutPath)) { exit 1 }

# Only real browsers; Electron apps (VS Code, Slack, ...) share the same
# window class and would otherwise show up as "browsers".
$BrowserProcesses = @('msedge', 'chrome', 'brave', 'vivaldi', 'chromium', 'opera', 'thorium')

$BrowserNames = @{
  'msedge' = 'Edge'
  'chrome' = 'Chrome'
  'brave' = 'Brave'
  'vivaldi' = 'Vivaldi'
  'chromium' = 'Chromium'
  'opera' = 'Opera'
  'thorium' = 'Thorium'
}

function Write-Result($obj) {
  $json = $obj | ConvertTo-Json -Compress -Depth 6
  [System.IO.File]::WriteAllText($OutPath, $json, (New-Object System.Text.UTF8Encoding($false)))
}

function Get-ActiveUrl($elements) {
  $plain = $null
  $withScheme = $null
  foreach ($element in $elements) {
    if ($element.Current.ControlType.ProgrammaticName -ne 'ControlType.Edit') { continue }
    $pattern = $null
    if (-not $element.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$pattern)) { continue }
    $value = [string]$pattern.Current.Value
    if ([string]::IsNullOrWhiteSpace($value)) { continue }

    $looksLikeUrl = $value -match '^(https?|file|edge)://' -or
                    $value -match '^[a-zA-Z0-9.-]+\.[a-zA-Z]{2,}(/|$|\?)' -or
                    $value -match '^\d{1,3}(\.\d{1,3}){3}(:\d+)?(/|$)'
    if (-not $looksLikeUrl) { continue }
    if ($value -match '^(https?|file)://') { if (-not $withScheme) { $withScheme = $value } }
    elseif (-not $plain) { $plain = $value }
  }
  if ($withScheme) { return $withScheme }
  return $plain
}

try {
  Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
  # -MemberDefinition forbids using-directives, so declare a real type here.
  Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;

namespace Lumen.BrowserWindows {
  public class Finder {
    public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr param);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "GetClassNameW")]
    public static extern int GetClassName(IntPtr hWnd, StringBuilder text, int count);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint procId);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();

    public static List<IntPtr> ChromiumWindows() {
      var found = new List<IntPtr>();
      EnumWindows((hWnd, param) => {
        if (!IsWindowVisible(hWnd)) return true;
        var cls = new StringBuilder(256);
        GetClassName(hWnd, cls, 256);
        if (cls.ToString().StartsWith("Chrome_WidgetWin_1")) found.Add(hWnd);
        return true;
      }, IntPtr.Zero);
      return found;
    }
  }
}
'@

  $handles = [Lumen.BrowserWindows.Finder]::ChromiumWindows()
  $foreground = [Lumen.BrowserWindows.Finder]::GetForegroundWindow()

  $windows = @()
  $seen = @{}

  foreach ($handle in $handles) {
    $procId = 0
    [void][Lumen.BrowserWindows.Finder]::GetWindowThreadProcessId($handle, [ref]$procId)
    $process = Get-Process -Id $procId -ErrorAction SilentlyContinue
    if (-not $process) { continue }
    $exe = $process.ProcessName.ToLowerInvariant()
    if ($BrowserProcesses -notcontains $exe) { continue }

    # A Chromium process exposes several "Chrome_WidgetWin_1" handles that are
    # not tab strips (popups, devtools). Deduplicate and keep the ones with tabs.
    $key = "$procId/$handle"
    if ($seen.ContainsKey($key)) { continue }
    $seen[$key] = $true

    try {
      $root = [System.Windows.Automation.AutomationElement]::FromHandle($handle)
      if (-not $root) { continue }

      # Chromium builds its accessibility tree lazily; this query warms it up.
      $all = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants,
        [System.Windows.Automation.Condition]::TrueCondition)

      $tabs = @()
      foreach ($element in $all) {
        if ($element.Current.ControlType.ProgrammaticName -ne 'ControlType.TabItem') { continue }
        $selected = $false
        $selection = $null
        if ($element.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$selection)) {
          $selected = [bool]$selection.Current.IsSelected
        }
        $tabs += @{ title = [string]$element.Current.Name; selected = $selected }
      }
      if ($tabs.Count -eq 0) { continue }

      $windows += @{
        handle = [int64]$handle
        browser = $BrowserNames[$exe]
        process = $exe
        tabs = $tabs
        activeUrl = (Get-ActiveUrl $all)
        foreground = ($handle -eq $foreground)
      }
    }
    catch {
      # A window can vanish mid-enumeration; keep the rest.
    }
  }

  if ($windows.Count -eq 0) {
    Write-Result @{ ok = $false; reason = 'no-tabs' }
    exit 0
  }

  Write-Result @{ ok = $true; windows = $windows }
}
catch {
  Write-Result @{ ok = $false; reason = 'error'; message = $_.Exception.Message }
}
)LUMENPS1";
