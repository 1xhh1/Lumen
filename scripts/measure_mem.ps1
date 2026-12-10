# Measures total memory of the app plus its WebView2 children.
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File scripts/measure_mem.ps1 [-SettleSeconds 8]

param([int]$SettleSeconds = 8)

$root = Get-Process mangobook -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $root) {
  Write-Output "NO_PROCESS"
  exit 1
}

Start-Sleep -Seconds $SettleSeconds

# Build the descendant tree from WMI parent links.
$all = Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId, Name
$children = @{}
foreach ($proc in $all) {
  if (-not $children.ContainsKey([int]$proc.ParentProcessId)) {
    $children[[int]$proc.ParentProcessId] = @()
  }
  $children[[int]$proc.ParentProcessId] += $proc
}

$ids = New-Object System.Collections.Generic.List[int]
$queue = New-Object System.Collections.Generic.Queue[int]
$queue.Enqueue([int]$root.Id)
while ($queue.Count -gt 0) {
  $current = $queue.Dequeue()
  $ids.Add($current)
  if ($children.ContainsKey($current)) {
    foreach ($child in $children[$current]) { $queue.Enqueue([int]$child.ProcessId) }
  }
}

$rows = foreach ($id in $ids) {
  Get-Process -Id $id -ErrorAction SilentlyContinue
}

$ws = 0; $priv = 0; $count = 0
foreach ($proc in $rows) {
  $ws += $proc.WorkingSet64
  $priv += $proc.PrivateMemorySize64
  $count++
}

$names = ($rows | Group-Object ProcessName | ForEach-Object { "$($_.Name)x$($_.Count)" }) -join ", "
Write-Output ("PROCESSES {0} [{1}]" -f $count, $names)
Write-Output ("WORKINGSET_MB {0}" -f [math]::Round($ws / 1MB, 1))
Write-Output ("PRIVATE_MB {0}" -f [math]::Round($priv / 1MB, 1))
