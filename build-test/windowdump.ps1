param([string]$Exe)
Add-Type -AssemblyName System.Drawing
Add-Type -TypeDefinition @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
public class W2 {
    public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr lParam);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT r);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr hWnd, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassNameW(IntPtr hWnd, StringBuilder s, int n);

    public static List<IntPtr> All(uint pid) {
        var l = new List<IntPtr>();
        EnumWindows(delegate(IntPtr h, IntPtr p) {
            uint q; GetWindowThreadProcessId(h, out q);
            if (q == pid) l.Add(h);
            return true;
        }, IntPtr.Zero);
        return l;
    }
}
"@
$p = Start-Process -FilePath $Exe -PassThru
Start-Sleep -Seconds 20
for ($i = 0; $i -lt 6; $i++) {
    Write-Output "--- t=$($i*5+20)s alive=$(-not $p.HasExited) ---"
    foreach ($h in [W2]::All([uint32]$p.Id)) {
        $r = New-Object RECT
        [W2]::GetWindowRect($h, [ref]$r) | Out-Null
        $t = New-Object System.Text.StringBuilder 256
        [W2]::GetWindowTextW($h, $t, 256) | Out-Null
        $c = New-Object System.Text.StringBuilder 256
        [W2]::GetClassNameW($h, $c, 256) | Out-Null
        $vis = [W2]::IsWindowVisible($h)
        Write-Output ("  hwnd={0} vis={1} {2}x{3} class='{4}' title='{5}'" -f $h, $vis, ($r.Right - $r.Left), ($r.Bottom - $r.Top), $c.ToString(), $t.ToString())
    }
    Start-Sleep -Seconds 5
}
$p.Kill()
