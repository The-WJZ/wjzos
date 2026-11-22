# Launch a GUI exe, find its largest visible top-level window, capture it to PNG.
param(
  [Parameter(Mandatory = $true)][string]$Exe,
  [Parameter(Mandatory = $true)][string]$Out,
  [int]$Wait = 3
)
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

Add-Type -TypeDefinition @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }

public class Win {
    public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr lParam);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int cmd);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr hWnd, StringBuilder s, int n);

    public static List<IntPtr> WindowsOf(uint pid) {
        var list = new List<IntPtr>();
        EnumWindows(delegate(IntPtr h, IntPtr l) {
            uint p; GetWindowThreadProcessId(h, out p);
            if (p == pid && IsWindowVisible(h)) list.Add(h);
            return true;
        }, IntPtr.Zero);
        return list;
    }
}
"@

$p = Start-Process -FilePath $Exe -PassThru
if ($Wait -gt 0) { Start-Sleep -Seconds $Wait }

$target = [IntPtr]::Zero
$best = 0
for ($i = 0; $i -lt 150; $i++) {
    $p.Refresh()
    if ($p.HasExited) { Write-Output "process exited, code=$($p.ExitCode)"; exit 1 }
    foreach ($h in [Win]::WindowsOf([uint32]$p.Id)) {
        $r = New-Object RECT
        [Win]::GetWindowRect($h, [ref]$r) | Out-Null
        $area = ($r.Right - $r.Left) * ($r.Bottom - $r.Top)
        if ($area -gt $best) { $best = $area; $target = $h }
    }
    if ($target -ne [IntPtr]::Zero -and $best -gt 50000) { break }
    Start-Sleep -Milliseconds 1000
}
if ($target -eq [IntPtr]::Zero) { Write-Output "no window found"; $p.Kill(); exit 1 }

[Win]::ShowWindow($target, 5) | Out-Null
[Win]::SetForegroundWindow($target) | Out-Null
Start-Sleep -Seconds 2

$r = New-Object RECT
[Win]::GetWindowRect($target, [ref]$r) | Out-Null
$w = $r.Right - $r.Left
$hh = $r.Bottom - $r.Top
$sb = New-Object System.Text.StringBuilder 256
[Win]::GetWindowTextW($target, $sb, 256) | Out-Null
Write-Output ("window: {0}x{1} at ({2},{3}) title='{4}'" -f $w, $hh, $r.Left, $r.Top, $sb.ToString())
if ($w -le 0 -or $hh -le 0) { Write-Output "bad size"; $p.Kill(); exit 1 }

$bmp = New-Object System.Drawing.Bitmap($w, $hh)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
Write-Output ("saved: {0} ({1} KB)" -f $Out, [math]::Round((Get-Item $Out).Length / 1KB, 1))
$p.Kill()
