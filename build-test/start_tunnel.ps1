# Start a public HTTPS tunnel for the WJZOS account portal (localhost.run free SSH tunnel).
# Usage: powershell -ExecutionPolicy Bypass -File E:\wjzos\build-test\start_tunnel.ps1
# Notes: free URL rotates/expires when the SSH session ends; rerun this script to get a fresh URL.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$ssh = 'C:\Windows\System32\OpenSSH\ssh.exe'
$log = Join-Path $root 'lhr-out.log'
$err = Join-Path $root 'lhr-err.log'
$urlFile = Join-Path $root 'tunnel-url.txt'
$emptyIn = Join-Path $root 'empty-in.txt'

# Stop old tunnel SSH processes so only one public entry remains.
Get-CimInstance Win32_Process -Filter "Name='ssh.exe'" |
    Where-Object { $_.CommandLine -match 'serveo\.net|localhost\.run|pinggy|srv\.us' } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
Get-CimInstance Win32_Process -Filter "Name='cmd.exe'" |
    Where-Object { $_.CommandLine -match 'localhost\.run' } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }

Remove-Item $log, $err -Force -ErrorAction SilentlyContinue
Set-Content -Path $emptyIn -Value '' -NoNewline
$inner = 'type "' + $emptyIn + '" | "' + $ssh + '" -o StrictHostKeyChecking=accept-new -o ServerAliveInterval=30 -o ServerAliveCountMax=3 -o ExitOnForwardFailure=yes -o ConnectTimeout=15 -R 80:127.0.0.1:80 nokey@localhost.run > "' + $log + '" 2> "' + $err + '"'
$p = Start-Process -FilePath 'cmd.exe' -ArgumentList '/c', $inner -WindowStyle Hidden -PassThru

$url = $null
for ($i = 0; $i -lt 30; $i++) {
    Start-Sleep -Seconds 1
    if (Test-Path $log) {
        $raw = Get-Content $log -Raw -ErrorAction SilentlyContinue
        if ($raw) {
            $m = [regex]::Match($raw, 'https://[A-Za-z0-9\.\-]+\.lhr\.life')
            if ($m.Success) { $url = $m.Value; break }
        }
    }
}
if (-not $url) {
    Write-Host 'Tunnel did not return a public URL. Error log:'
    if (Test-Path $err) { Get-Content $err -Tail 20 }
    exit 1
}
Set-Content -Path $urlFile -Value $url -Encoding ASCII
Write-Host "Tunnel started (cmd PID $($p.Id))"
Write-Host "Site:     $url/"
Write-Host "Register: $url/register.html"
Write-Host "Login:    $url/account.html"
Write-Host 'Free URL rotates/expires when the SSH session ends; rerun this script for a fresh link.'