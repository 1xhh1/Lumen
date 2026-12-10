# Lists every tab open in Microsoft Edge via UI Automation, plus the URL of the
# active tab (read from the address bar). URLs of background tabs are not exposed
# by Chromium, so the Rust side fills them in from the history database.
# The caller passes the output path through MANGOBOOK_PAGE_OUT because
# -EncodedCommand cannot carry script arguments.

$ErrorActionPreference = 'Stop'

$OutPath = $env:MANGOBOOK_PAGE_OUT
if ([string]::IsNullOrWhiteSpace($OutPath)) { exit 1 }

function Write-Result($obj) {
  $json = $obj | ConvertTo-Json -Compress -Depth 6
  [System.IO.File]::WriteAllText($OutPath, $json, (New-Object System.Text.UTF8Encoding($false)))
}

function Get-UrlFromEdits($elements, $addressLabels) {
  $plain = $null
  $scheme = $null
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
    if ($value -match '^(https?|file|edge)://') { if (-not $scheme) { $scheme = $value } }
    elseif (-not $plain) { $plain = $value }
  }
  if ($scheme) { return $scheme }
  return $plain
}

try {
  Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
  Add-Type -Namespace MangoBook -Name Native -MemberDefinition @'
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
'@

  $windows = @(Get-Process msedge -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 })
  if ($windows.Count -eq 0) {
    Write-Result @{ ok = $false; reason = 'no-edge-window' }
    exit 0
  }

  $foreground = [MangoBook.Native]::GetForegroundWindow()
  $payload = @()
  $profileLabel = ''

  foreach ($window in $windows) {
    try {
      $root = [System.Windows.Automation.AutomationElement]::FromHandle($window.MainWindowHandle)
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

      $activeUrl = Get-UrlFromEdits $all @('地址和搜索栏', 'Address and search bar')
      $windowTitle = [string]$window.MainWindowTitle
      if (-not $profileLabel -and $windowTitle -match ' - ([^-]+) - Microsoft') {
        $profileLabel = $matches[1].Trim()
      }

      $payload += @{
        title = $windowTitle
        tabs = $tabs
        activeUrl = $activeUrl
        foreground = ($window.MainWindowHandle -eq $foreground)
      }
    }
    catch {
      # A window can disappear mid-enumeration; keep the other windows.
    }
  }

  if ($payload.Count -eq 0) {
    Write-Result @{ ok = $false; reason = 'no-tabs' }
    exit 0
  }

  Write-Result @{ ok = $true; windows = $payload; profileLabel = $profileLabel }
}
catch {
  Write-Result @{ ok = $false; reason = 'error'; message = $_.Exception.Message }
}
