param(
    [ValidateSet("WSL","Docker","GitBash")]
    [string]$Mode = "WSL"
)
$ErrorActionPreference = "Stop"
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Definition

Write-Host ""
Write-Host "==========================================" -ForegroundColor Cyan
Write-Host "  WJZOS ISO Builder" -ForegroundColor Cyan
Write-Host "==========================================" -ForegroundColor Cyan
Write-Host ""

function Test-IsAdmin {
    $p = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
    return $p.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Request-AdminRestart {
    param([string]$Action)
    Write-Host "[提示] $Action 需要管理员权限" -ForegroundColor Yellow
    $a = Read-Host "以管理员身份重新运行？(Y/N)"
    if ($a -eq 'Y' -or $a -eq 'y') {
        Start-Process powershell -Verb RunAs -ArgumentList "-ExecutionPolicy Bypass -File `"$PSCommandPath`" -Mode $Mode"
        exit 0
    } else {
        Read-Host "已取消，按回车退出"; exit 1
    }
}

function Get-7ZipPath {
    foreach ($p in @("$env:ProgramFiles\7-Zip\7z.exe", "${env:ProgramFiles(x86)}\7-Zip\7z.exe")) {
        if (Test-Path $p) { return $p }
    }
    $c = Get-Command 7z -ErrorAction SilentlyContinue
    if ($c) { return $c.Source }
    return $null
}

function Ensure-7Zip {
    $sz = Get-7ZipPath
    if ($sz) { return $sz }
    Write-Host "[7-Zip] 需要安装" -ForegroundColor Yellow
    if (Get-Command winget -ErrorAction SilentlyContinue) {
        winget install --id 7zip.7zip --accept-package-agreements --accept-source-agreements 2>&1 | Out-Null
        $sz = Get-7ZipPath; if ($sz) { return $sz }
    }
    Start-Process "https://www.7-zip.org/download.html"
    Read-Host "  安装7-Zip后按回车"
    return (Get-7ZipPath)
}

function Enable-WSLFeatures {
    if (-not (Test-IsAdmin)) { Request-AdminRestart "启用 WSL" }
    $needReboot = $false
    $w = Get-WindowsOptionalFeature -Online -FeatureName Microsoft-Windows-Subsystem-Linux -ErrorAction SilentlyContinue
    $v = Get-WindowsOptionalFeature -Online -FeatureName VirtualMachinePlatform -ErrorAction SilentlyContinue
    if ($w.State -ne "Enabled") {
        Write-Host "  启用 WSL..." -ForegroundColor Yellow
        dism.exe /online /enable-feature /featurename:Microsoft-Windows-Subsystem-Linux /all /norestart 2>&1 | Out-Null
        $needReboot = $true
    }
    if ($v.State -ne "Enabled") {
        Write-Host "  启用虚拟机平台..." -ForegroundColor Yellow
        dism.exe /online /enable-feature /featurename:VirtualMachinePlatform /all /norestart 2>&1 | Out-Null
        $needReboot = $true
    }
    if ($needReboot) {
        Write-Host "  需要重启" -ForegroundColor Red
        $r = Read-Host "  立即重启？(Y/N)"
        if ($r -eq 'Y' -or $r -eq 'y') {
            $arg = "powershell.exe -ExecutionPolicy Bypass -File `"$PSCommandPath`" -Mode $Mode"
            Set-ItemProperty "HKCU:\Software\Microsoft\Windows\CurrentVersion\RunOnce" -Name "WJZOS" -Value $arg
            Restart-Computer -Force
        } else {
            Write-Host "  请手动重启后重新运行" -ForegroundColor Yellow; Read-Host "按回车退出"; exit 0
        }
    }
}

function Install-WSLFromISO {
    param([string]$ISOPath)
    $ISOPath = $ISOPath.Trim('"')
    if (-not (Test-Path $ISOPath)) { Write-Host "[错误] ISO不存在" -ForegroundColor Red; return $false }
    $sz = Ensure-7Zip
    if (-not $sz) { return $false }
    Write-Host "[ISO] 从ISO安装Ubuntu..." -ForegroundColor Yellow
    $tmp = Join-Path $env:TEMP "WJZOS_wsl"
    if (Test-Path $tmp) { Remove-Item $tmp -Recurse -Force }
    New-Item -ItemType Directory $tmp -Force | Out-Null
    try {
        Write-Host "  [1/5] 扫描ISO..." -ForegroundColor Yellow
        $found = & $sz l "$ISOPath" 2>&1 | Select-String "filesystem\.squashfs"
        if (-not $found) { Write-Host "[错误] 未找到squashfs" -ForegroundColor Red; return $false }
        Write-Host "  [2/5] 提取..." -ForegroundColor Yellow
        & $sz x "$ISOPath" -o"$tmp\iso" -y "*filesystem*" 2>&1 | Out-Null
        $sqfs = Get-ChildItem $tmp -Recurse -Filter "filesystem.squashfs" | Select-Object -First 1
        if (-not $sqfs) { Write-Host "[错误] 提取失败" -ForegroundColor Red; return $false }
        Write-Host "  [3/5] 解压squashfs..." -ForegroundColor Yellow
        $rootfs = "$tmp\rootfs"; New-Item -ItemType Directory $rootfs -Force | Out-Null
        & $sz x "$($sqfs.FullName)" -o"$rootfs" -y 2>&1 | Out-Null
        Write-Host "  [4/5] 创建tar..." -ForegroundColor Yellow
        $tar = "$tmp\ubuntu.tar"; Push-Location $rootfs; tar -cf $tar -C . . 2>&1 | Out-Null; Pop-Location
        if (-not (Test-Path $tar)) { Write-Host "[错误] tar失败" -ForegroundColor Red; return $false }
        Write-Host "  [5/5] 导入WSL..." -ForegroundColor Yellow
        wsl -l -q 2>&1 | ForEach-Object { ($_ -replace '[^\x20-\x7E]','').Trim() } | Where-Object { $_ -eq 'Ubuntu' } | ForEach-Object { wsl --unregister Ubuntu 2>&1 | Out-Null }
        $dest = Join-Path $env:LOCALAPPDATA "WJZOS_WSL_Ubuntu"
        if (Test-Path $dest) { Remove-Item $dest -Recurse -Force }
        wsl --import Ubuntu $dest $tar 2>&1
        if ($LASTEXITCODE -eq 0) { Write-Host "[成功]" -ForegroundColor Green; return $true }
        Write-Host "[失败]" -ForegroundColor Red; return $false
    } finally { Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue }
}

function Install-WSLFromFile {
    param([string]$f)
    $f = $f.Trim('"')
    if (-not (Test-Path $f)) { Write-Host "[错误] 文件不存在" -ForegroundColor Red; return $false }
    $ext = [IO.Path]::GetExtension($f).ToLower()
    if ($ext -eq '.iso') { return Install-WSLFromISO $f }
    elseif ($ext -eq '.tar' -or $ext -eq '.tgz') {
        wsl -l -q 2>&1 | ForEach-Object { ($_ -replace '[^\x20-\x7E]','').Trim() } | Where-Object { $_ -eq 'Ubuntu' } | ForEach-Object { wsl --unregister Ubuntu 2>&1 | Out-Null }
        $dest = Join-Path $env:LOCALAPPDATA "WJZOS_WSL_Ubuntu"
        if (Test-Path $dest) { Remove-Item $dest -Recurse -Force }
        wsl --import Ubuntu $dest $f 2>&1
        if ($LASTEXITCODE -eq 0) { Write-Host "  成功" -ForegroundColor Green; return $true }
        return $false
    } else { Write-Host "[错误] 不支持: $ext" -ForegroundColor Red; return $false }
}

function Install-WSL {
    Write-Host "  WSL/Ubuntu安装" -ForegroundColor Yellow
    Enable-WSLFeatures
    Write-Host "  1.Store安装  2.网络下载  3.本地文件  4.下载ISO  5.跳过" -ForegroundColor Cyan
    $c = Read-Host "选择"
    $ok = $false
    switch ($c) {
        '1' { wsl --install -d Ubuntu 2>&1; $ok = ($LASTEXITCODE -eq 0) }
        '2' { wsl --install -d Ubuntu --web-download 2>&1; $ok = ($LASTEXITCODE -eq 0) }
        '3' { $f = Read-Host "输入文件路径"; if (-not [string]::IsNullOrWhiteSpace($f)) { $ok = Install-WSLFromFile $f } }
        '4' { Start-Process "https://releases.ubuntu.com/24.04/"; $f = Read-Host "下载后输入ISO路径"; if (-not [string]::IsNullOrWhiteSpace($f)) { $ok = Install-WSLFromFile $f } }
        '5' { $ok = $true }
    }
    if ($ok -and $c -ne '5') { Write-Host "首次需设用户名密码,完成后输入exit" -ForegroundColor Yellow; Read-Host "按回车"; wsl -d Ubuntu }
    return $ok
}

function Ensure-WSLReady {
    Write-Host "[WSL] 检查..." -ForegroundColor Yellow
    if (-not (Get-Command wsl -ErrorAction SilentlyContinue)) {
        Write-Host "  未安装" -ForegroundColor Red
        $a = Read-Host "安装？(Y/N)"
        if ($a -eq 'Y' -or $a -eq 'y') { $ok = Install-WSL; if (-not $ok) { Read-Host "按回车退出"; exit 1 } }
        else { Read-Host "按回车退出"; exit 1 }
    }
    $d = wsl -l -q 2>&1 | ForEach-Object { ($_ -replace '[^\x20-\x7E]','').Trim() } | Where-Object { $_ -ne '' }
    if ($d.Count -eq 0) {
        Write-Host "  无发行版" -ForegroundColor Yellow
        $ok = Install-WSL; if (-not $ok) { Read-Host "按回车退出"; exit 1 }
    }
    wsl --update 2>&1 | Out-Null
    wsl bash -c "echo OK" 2>&1 | Out-Null
    if ($LASTEXITCODE -ne 0) { Write-Host "[错误] WSL异常" -ForegroundColor Red; Read-Host "按回车退出"; exit 1 }
    Write-Host "[WSL] 就绪" -ForegroundColor Green
}

function Install-WSLDependencies {
    Write-Host "[WSL] 安装依赖..." -ForegroundColor Yellow
    wsl bash -c "set -e; sudo apt-get update -qq; sudo apt-get install -y -qq squashfs-tools xorriso grub-pc-bin grub-efi-amd64-bin mtools genisoimage 2>/dev/null || true"
    Write-Host "[WSL] 依赖就绪" -ForegroundColor Green
}

function Install-Docker {
    Write-Host "  安装Docker Desktop" -ForegroundColor Yellow
    if (-not (Test-IsAdmin)) { Request-AdminRestart "安装Docker" }
    $inst = "$env:TEMP\DockerDesktopInstaller.exe"
    if (-not (Test-Path $inst)) {
        try { $ProgressPreference = 'SilentlyContinue'; Invoke-WebRequest -Uri "https://desktop.docker.com/win/main/amd64/Docker%20Desktop%20Installer.exe" -OutFile $inst -UseBasicParsing; $ProgressPreference = 'Continue' }
        catch { Start-Process "https://www.docker.com/products/docker-desktop/"; $p = Read-Host "下载后输入路径"; $inst = $p.Trim('"') }
    }
    Start-Process $inst -ArgumentList "install","--quiet","--accept-license","--backend=wsl-2" -Wait
    $dd = "C:\Program Files\Docker\Docker\Docker Desktop.exe"
    if (Test-Path $dd) { Start-Process $dd; for ($i = 0; $i -lt 24; $i++) { Start-Sleep 5; try { $null = docker info 2>&1; if ($LASTEXITCODE -eq 0) { Write-Host "  就绪" -ForegroundColor Green; return } } catch {} } }
}

function Ensure-DockerReady {
    Write-Host "[Docker] 检查..." -ForegroundColor Yellow
    if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
        Write-Host "  未安装" -ForegroundColor Red
        $a = Read-Host "安装？(Y/N)"
        if ($a -eq 'Y' -or $a -eq 'y') { Install-Docker } else { Read-Host "按回车退出"; exit 1 }
    }
    for ($r = 0; $r -lt 3; $r++) {
        try { $null = docker info 2>&1; if ($LASTEXITCODE -eq 0) { Write-Host "[Docker] 就绪" -ForegroundColor Green; return } } catch {}
        $dd = "C:\Program Files\Docker\Docker\Docker Desktop.exe"
        if (Test-Path $dd) { Start-Process $dd; Start-Sleep 30 } else { Write-Host "[错误] 未找到" -ForegroundColor Red; Read-Host "按回车退出"; exit 1 }
    }
    Write-Host "[错误] 无法启动" -ForegroundColor Red; Read-Host "按回车退出"; exit 1
}

function Get-GitBashPath {
    foreach ($p in @("$env:ProgramFiles\Git\bin\bash.exe", "${env:ProgramFiles(x86)}\Git\bin\bash.exe", "$env:LOCALAPPDATA\Programs\Git\bin\bash.exe")) {
        if (Test-Path $p) { return $p }
    }
    return $null
}

function Get-MSYS2Path {
    foreach ($p in @("C:\msys64", "C:\msys2", "$env:USERPROFILE\msys64")) {
        if (Test-Path "$p\usr\bin\bash.exe") { return $p }
    }
    return $null
}

function Ensure-GitBashReady {
    Write-Host "[GitBash] 检查..." -ForegroundColor Yellow
    $bash = Get-GitBashPath
    if (-not $bash) {
        Write-Host "  Git未安装" -ForegroundColor Red
        if (Get-Command winget -ErrorAction SilentlyContinue) { winget install --id Git.Git --accept-package-agreements --accept-source-agreements 2>&1 | Out-Null }
        else { Start-Process "https://git-scm.com/download/win"; Read-Host "安装后按回车" }
        $env:PATH = [Environment]::GetEnvironmentVariable('PATH','Machine') + ';' + [Environment]::GetEnvironmentVariable('PATH','User')
        $bash = Get-GitBashPath
        if (-not $bash) { Write-Host "[错误] Git安装失败" -ForegroundColor Red; Read-Host "按回车退出"; exit 1 }
    }
    Write-Host "  Git Bash: $bash" -ForegroundColor Green
    $msys = Get-MSYS2Path
    if (-not $msys) {
        Write-Host "  建议安装MSYS2" -ForegroundColor Yellow
        $a = Read-Host "安装MSYS2？(Y/N)"
        if ($a -eq 'Y' -or $a -eq 'y') {
            if (Get-Command winget -ErrorAction SilentlyContinue) { winget install --id MSYS2.MSYS2 --accept-package-agreements --accept-source-agreements 2>&1 | Out-Null }
            else { Start-Process "https://www.msys2.org"; Read-Host "安装后按回车" }
            $env:PATH = [Environment]::GetEnvironmentVariable('PATH','Machine') + ';' + [Environment]::GetEnvironmentVariable('PATH','User')
            $msys = Get-MSYS2Path
        }
    }
    if ($msys) {
        Write-Host "  MSYS2: $msys" -ForegroundColor Green
        Write-Host "  安装依赖..." -ForegroundColor Yellow
        $mb = "$msys\usr\bin\bash.exe"
        $depCmd = 'pacman -Sy --noconfirm --needed msys/squashfs-tools msys/xorriso msys/mtools msys/genisoimage msys/grub msys/dosfstools 2>/dev/null || true'
        & $mb -lc $depCmd 2>&1 | Out-Null
        Write-Host "  依赖就绪" -ForegroundColor Green
    }
    return @{ Bash = $bash; MSYS2 = $msys }
}

switch ($Mode) {
    'WSL' {
        Ensure-WSLReady
        Install-WSLDependencies
        $sh = Join-Path $scriptDir "build-iso.sh"
        if (-not (Test-Path $sh)) { Write-Host "[错误] 无build-iso.sh" -ForegroundColor Red; Read-Host "按回车退出"; exit 1 }
        $wp = wsl wslpath -u "$sh"
        $wd = wsl wslpath -u "$scriptDir"
        Write-Host "[WSL] 开始构建..." -ForegroundColor Green
        Write-Host ""
        $wslCmd = "cd '$wd' && chmod +x '$wp' && bash '$wp'"
        wsl bash -c $wslCmd
        Write-Host ""
        if ($LASTEXITCODE -eq 0) { Write-Host "[完成]" -ForegroundColor Green } else { Write-Host "[失败]" -ForegroundColor Red }
    }
    'Docker' {
        Ensure-DockerReady
        $sh = Join-Path $scriptDir "build-iso.sh"
        if (-not (Test-Path $sh)) { Write-Host "[错误] 无build-iso.sh" -ForegroundColor Red; Read-Host "按回车退出"; exit 1 }
        docker pull ubuntu:22.04
        Write-Host "[Docker] 开始构建..." -ForegroundColor Green
        Write-Host ""
        docker run --rm -v "${scriptDir}:/build" -w /build ubuntu:22.04 bash -c "apt-get update -qq && apt-get install -y -qq squashfs-tools xorriso grub-pc-bin grub-efi-amd64-bin mtools genisoimage && chmod +x build-iso.sh && bash build-iso.sh"
        Write-Host ""
        if ($LASTEXITCODE -eq 0) { Write-Host "[完成]" -ForegroundColor Green } else { Write-Host "[失败]" -ForegroundColor Red }
    }
    'GitBash' {
        $info = Ensure-GitBashReady
        $wrapperSh = Join-Path $scriptDir "build-wrapper.sh"
        if (-not (Test-Path $wrapperSh)) { Write-Host "[错误] 无build-wrapper.sh" -ForegroundColor Red; Read-Host "按回车退出"; exit 1 }
        $msysDir = $scriptDir -replace '^([A-Za-z]):','/$1' -replace '\\','/'
        $msysDir = $msysDir.Substring(0,1).ToLower() + $msysDir.Substring(1)
        $msysWrap = $wrapperSh -replace '^([A-Za-z]):','/$1' -replace '\\','/'
        $msysWrap = $msysWrap.Substring(0,1).ToLower() + $msysWrap.Substring(1)
        Write-Host "[GitBash] 目录: $msysDir" -ForegroundColor Gray
        Write-Host "[GitBash] 脚本: $msysWrap" -ForegroundColor Gray
        Write-Host "[GitBash] 开始构建..." -ForegroundColor Green
        Write-Host ""
                # 优先用 MSYS2 bash (能找到 /usr/bin 和 /mingw64/bin 的工具)
        if ($info.MSYS2) {
            $msysBashPath = Join-Path $info.MSYS2 "usr\bin\bash.exe"
            if (Test-Path $msysBashPath) {
                $bashExe = $msysBashPath
                Write-Host "[GitBash] 使用 MSYS2 bash: $bashExe" -ForegroundColor Gray
            } else {
                $bashExe = $info.Bash
            }
        } else {
            $bashExe = $info.Bash
        }
        $envBak = $env:PATH
        if ($info.MSYS2) { $env:PATH = "$($info.MSYS2)\usr\bin;$($info.MSYS2)\mingw64\bin;" + $env:PATH }
        $runCmd = "cd '$msysDir' && bash '$msysWrap'"
        & $bashExe -lc $runCmd
        $exitCode = $LASTEXITCODE
        $env:PATH = $envBak
        Write-Host ""
        if ($exitCode -eq 0) { Write-Host "[完成]" -ForegroundColor Green }
        else { Write-Host "[失败] (退出码: $exitCode)" -ForegroundColor Red; Write-Host "  可用WSL或Docker模式重试" -ForegroundColor Yellow }
    }
}

Write-Host ""
Read-Host "按回车退出"