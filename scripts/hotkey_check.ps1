# Verifies the global hotkey: press Ctrl+Alt+Space and check that the Lumen
# window appears, press it again and check that it hides.
# Usage: powershell -NoProfile -ExecutionPolicy Bypass -File scripts/hotkey_check.ps1

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
namespace HotkeyCheck {
  public class Native {
    [DllImport("user32.dll")] public static extern void keybd_event(byte key, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint procId);

    const byte VK_CONTROL = 0x11;
    const byte VK_MENU = 0x12;
    const byte VK_SPACE = 0x20;
    const uint KEYUP = 0x0002;

    public static void Press() {
      keybd_event(VK_CONTROL, 0, 0, UIntPtr.Zero);
      keybd_event(VK_MENU, 0, 0, UIntPtr.Zero);
      keybd_event(VK_SPACE, 0, 0, UIntPtr.Zero);
      keybd_event(VK_SPACE, 0, KEYUP, UIntPtr.Zero);
      keybd_event(VK_MENU, 0, KEYUP, UIntPtr.Zero);
      keybd_event(VK_CONTROL, 0, KEYUP, UIntPtr.Zero);
    }
  }
}
'@

$proc = Get-Process lumen -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $proc) { Write-Output 'NO_PROCESS'; exit 1 }
$hwnd = $proc.MainWindowHandle
if ($hwnd -eq [IntPtr]::Zero) { Write-Output 'NO_WINDOW_HANDLE'; exit 1 }

function Visible { [HotkeyCheck.Native]::IsWindowVisible($hwnd) }
function Focused {
  $fg = [HotkeyCheck.Native]::GetForegroundWindow()
  $procId = 0
  [void][HotkeyCheck.Native]::GetWindowThreadProcessId($fg, [ref]$procId)
  return $procId -eq $proc.Id
}

$startVisible = Visible
$startFocused = Focused
Write-Output ("before:          visible={0} focused={1}" -f $startVisible, $startFocused)

# First press: a focused window hides, an unfocused one comes to the front.
[HotkeyCheck.Native]::Press()
Start-Sleep -Milliseconds 900
$firstVisible = Visible
$firstFocused = Focused
Write-Output ("after 1st press: visible={0} focused={1}" -f $firstVisible, $firstFocused)

[HotkeyCheck.Native]::Press()
Start-Sleep -Milliseconds 900
$secondVisible = Visible
$secondFocused = Focused
Write-Output ("after 2nd press: visible={0} focused={1}" -f $secondVisible, $secondFocused)

if ($startFocused) {
  $firstOk = (-not $firstVisible)
  $secondOk = ($secondVisible -and $secondFocused)
} else {
  # Summoning an existing but unfocused window keeps it visible and focuses it.
  $firstOk = ($firstVisible -and $firstFocused)
  $secondOk = (-not $secondVisible)
}

if ($firstOk -and $secondOk) {
  Write-Output 'HOTKEY_OK'
} else {
  Write-Output 'HOTKEY_FAILED'
}
exit 0
