# Reads visible text of the running app window through UI Automation.
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File scripts/ui_uia.ps1

Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes

$proc = Get-Process mangobook -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $proc) {
  Write-Output "NO_PROCESS"
  exit 1
}

$root = [System.Windows.Automation.AutomationElement]::FromHandle($proc.MainWindowHandle)
if (-not $root) {
  Write-Output "NO_WINDOW"
  exit 2
}

# Give the web content a moment to expose its accessibility tree.
Start-Sleep -Seconds 2

$condition = [System.Windows.Automation.Condition]::TrueCondition
$elements = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, $condition)

$names = @()
foreach ($element in $elements) {
  $name = $element.Current.Name
  if ($name -and $name.Trim().Length -gt 0) {
    $names += $name.Trim()
  }
}

$unique = $names | Select-Object -Unique
Write-Output ("ELEMENT_TEXT_COUNT " + $unique.Count)
$unique | Select-Object -First 40 | ForEach-Object { Write-Output ("TEXT " + $_) }
