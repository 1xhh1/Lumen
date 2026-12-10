# Launches the release build, captures the window bitmap, then closes it.
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File scripts/smoke_capture.ps1 -ExePath <path> -OutFile <bmp>

param(
  [Parameter(Mandatory = $true)][string]$ExePath,
  [Parameter(Mandatory = $true)][string]$OutFile,
  [int]$SettleSeconds = 6
)

Add-Type -AssemblyName System.Drawing

Add-Type @"
using System;
using System.Runtime.InteropServices;
public struct RECT { public int Left, Top, Right, Bottom; }
public class Win32 {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
}
"@

$proc = Start-Process -FilePath $ExePath -PassThru
Start-Sleep -Seconds $SettleSeconds

$proc.Refresh()
if ($proc.HasExited) {
  Write-Output "EXITED_EARLY code=$($proc.ExitCode)"
  exit 1
}

$handle = $proc.MainWindowHandle
if ($handle -eq [IntPtr]::Zero) {
  Write-Output "NO_WINDOW"
  Stop-Process -Id $proc.Id -Force
  exit 2
}

[void][Win32]::SetForegroundWindow($handle)
Start-Sleep -Milliseconds 900

$rect = New-Object RECT
[void][Win32]::GetWindowRect($handle, [ref]$rect)
$width = $rect.Right - $rect.Left
$height = $rect.Bottom - $rect.Top

$bitmap = New-Object System.Drawing.Bitmap $width, $height
$graphics = [System.Drawing.Graphics]::FromImage($bitmap)
$graphics.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bitmap.Size)
$graphics.Dispose()
$bitmap.Save($OutFile, [System.Drawing.Imaging.ImageFormat]::Bmp)
$bitmap.Dispose()

Write-Output "CAPTURED $width x $height -> $OutFile"
Write-Output "TITLE $($proc.MainWindowTitle)"

Stop-Process -Id $proc.Id -Force
Write-Output "STOPPED"
