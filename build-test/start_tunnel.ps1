# Start a temporary public HTTPS tunnel for the WJZOS account portal (serveo.net free SSH tunnel).
# Usage: powershell -ExecutionPolicy Bypass -File E:\wjzos\build-test\start_tunnel.ps1
# Notes: free URL changes after reconnect; serveo passes real client IP via X-Forwarded-For / X-Real-IP.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$ssh = 'C:\Windows\System32\OpenSSH\ssh.exe'
$log = Join-Path $root 'tunnel.log'
$err = Join-Path $root 'tunnel-err.log'
$urlFile = Join-Path $root 'tunnel-url.txt'

# Stop old tunnel SSH processes to keep only one public entry.
Get-CimInstance Win32_Process -Filter "Name='ssh.exe'" |
    Where-Object { $_.CommandLine -match 'serveo\.net|localhost\.run' } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }

Remove-Item $log, $err -Force -ErrorAction SilentlyContinue
$argList = @(
    '-o', 'StrictHostKeyChecking=accept-new',
    '-o', 'ServerAliveInterval=30',
    '-o', 'ServerAliveCountMax=3',
    '-o', 'ExitOnForwardFailure=yes',
    '-o', 'ConnectTimeout=15',
    '-R', '80:127.0.0.1:80',
    'serveo.net'
)
$p = Start-Process -FilePath $ssh -ArgumentList $argList -RedirectStandardOutput $log -RedirectStandardError $err -WindowStyle Hidden -PassThru

$url = $null
for ($i = 0; $i -lt 30; $i++) {
    Start-Sleep -Seconds 1
    if (Test-Path $log) {
        $raw = Get-Content $log -Raw -ErrorAction SilentlyContinue
        if ($raw) {
            $m = [regex]::Match($raw, 'https://[A-Za-z0-9\.\-]+\.serveousercontent\.com')
            if ($m.Success) { $url = $m.Value; break }
        }
    }
    if (-not (Get-Process -Id $p.Id -ErrorAction SilentlyContinue)) { break }
}
if (-not $url) {
    Write-Host 'Tunnel did not return a public URL. Error log:'
    if (Test-Path $err) { Get-Content $err -Tail 20 }
    exit 1
}
Set-Content -Path $urlFile -Value $url -Encoding ASCII
Write-Host "Tunnel started (ssh PID $($p.Id))"
Write-Host "Register: $url/register.html"
Write-Host "Login:    $url/account.html"
Write-Host 'Admin UI stays LAN/local only. Free URL changes after restart.'