$root = 'E:\wjzos\WJZKernel'
$cc = 'E:\toolchain\msys64\mingw64\bin\clang.exe'
$out = 'E:\wjzos\build-test\warn.log'

$srcs = Get-ChildItem -Path $root -Recurse -Include *.c -File | Where-Object { $_.FullName -notmatch 'chewing' }
"files: $($srcs.Count)" | Set-Content $out -Encoding utf8

foreach ($s in $srcs) {
    $rel = $s.FullName.Replace("$root\", '')
    $w = & $cc -fsyntax-only -Wall -Wextra -Wno-unused-parameter -Wno-unused-variable -Wno-unused-function `
        -I $root -target x86_64-unknown-elf -ffreestanding -fno-builtin $s.FullName 2>&1
    $lines = $w | Where-Object { $_ -match 'warning:|error:' }
    if ($lines) {
        "===== $rel" | Add-Content $out -Encoding utf8
        $lines | ForEach-Object { "  $_" } | Add-Content $out -Encoding utf8
    }
}
"done" | Add-Content $out -Encoding utf8
(Get-Content $out).Count
