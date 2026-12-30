# [DEPRECATED 2026-12-27] 本脚本用 Windows 自带 simsun/msyh/simhei 渲染位图，微软字体许可不允许再分发派生位图。
# 0.1.22 起 font_cjk.bin 改用 GNU Unifont 18.0.02 由 tools/genfont_open.py 生成；请勿再用本脚本产出发布字库。
#
# genfont.ps1 - Generate the embedded 8x16 ASCII + 16x16 GB2312 font blob.
#
# Run from Windows PowerShell 5.1:
#   powershell -NoProfile -ExecutionPolicy Bypass -File D:\wjzos\tools\genfont.ps1
#
# Output: <repo>\WJZKernel\font_cjk.bin
#
# Blob layout (little-endian):
#   'W','J','Z','F'  magic
#   u16 version = 1
#   u16 ascii_count = 95
#   u32 cjk_count
#   95 * 16 bytes ASCII (0x20..0x7E)
#   cjk_count * { u32 codepoint; u8 bitmap[32] }
#

$ErrorActionPreference = 'Stop'

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoDir   = Split-Path -Parent $ScriptDir
$OutFile   = Join-Path $RepoDir 'WJZKernel\font_cjk.bin'

if (-not (Test-Path -LiteralPath (Split-Path -Parent $OutFile))) {
    throw "Output directory does not exist: $(Split-Path -Parent $OutFile)"
}

# ---------------------------------------------------------------------------
# CRISP 1BPP RENDERING
# ---------------------------------------------------------------------------

# Render one glyph into Width x Height 1bpp rows (MSB = leftmost pixel).
# TextRenderer (GDI) uses the font's embedded bitmap strikes, which is what
# makes 16px SimSun look like a proper CJK bitmap font.  The Graphics object
# still gets SingleBitPerPixelGridFit so no anti-aliasing is involved.
function Get-GlyphBitmap {
    param(
        [System.Drawing.Font]$Font,
        [string]$Text,
        [int]$Width,
        [int]$Height
    )

    $bmp = New-Object System.Drawing.Bitmap($Width, $Height, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    try {
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        try {
            $g.Clear([System.Drawing.Color]::Black)
            $g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::SingleBitPerPixelGridFit
            $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::None
            $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::None
            $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::NearestNeighbor

            $rect = New-Object System.Drawing.Rectangle(0, 0, $Width, $Height)
            $flags = [System.Windows.Forms.TextFormatFlags]::NoPadding -bor
                     [System.Windows.Forms.TextFormatFlags]::SingleLine -bor
                     [System.Windows.Forms.TextFormatFlags]::NoPrefix -bor
                     [System.Windows.Forms.TextFormatFlags]::Top -bor
                     [System.Windows.Forms.TextFormatFlags]::Left

            [System.Windows.Forms.TextRenderer]::DrawText(
                $g, $Text, $Font, $rect,
                [System.Drawing.Color]::White, [System.Drawing.Color]::Black, $flags)
        }
        finally {
            $g.Dispose()
        }

        $lockRect = New-Object System.Drawing.Rectangle(0, 0, $Width, $Height)
        $locked = $bmp.LockBits($lockRect,
                                [System.Drawing.Imaging.ImageLockMode]::ReadOnly,
                                [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        try {
            $stride = $locked.Stride
            $pixels = New-Object byte[] ($stride * $Height)
            [System.Runtime.InteropServices.Marshal]::Copy($locked.Scan0, $pixels, 0, $pixels.Length)
        }
        finally {
            $bmp.UnlockBits($locked)
        }
    }
    finally {
        $bmp.Dispose()
    }

    $bytesPerRow = ($Width + 7) -shr 3
    $glyph = New-Object byte[] ($bytesPerRow * $Height)
    for ($y = 0; $y -lt $Height; $y++) {
        $rowBase = $y * $stride
        for ($x = 0; $x -lt $Width; $x++) {
            $i = $rowBase + ($x * 4)
            # 32bppArgb memory order is B,G,R,A; any bright channel means ink.
            if ($pixels[$i] -gt 127 -or $pixels[$i + 1] -gt 127 -or $pixels[$i + 2] -gt 127) {
                $glyph[$y * $bytesPerRow + ($x -shr 3)] =
                    $glyph[$y * $bytesPerRow + ($x -shr 3)] -bor (0x80 -shr ($x -band 7))
            }
        }
    }
    return ,$glyph
}

function Test-GlyphBitmap {
    param([byte[]]$Bitmap)
    foreach ($b in $Bitmap) {
        if ($b -ne 0) { return $true }
    }
    return $false
}

function New-FontCandidate {
    param([string]$Path, [int]$Size)

    $pfc = New-Object System.Drawing.Text.PrivateFontCollection
    try {
        $pfc.AddFontFile($Path)
    }
    catch {
        $pfc.Dispose()
        return $null
    }
    if ($pfc.Families.Count -eq 0) {
        $pfc.Dispose()
        return $null
    }

    $family = $pfc.Families[0]
    try {
        $font = New-Object System.Drawing.Font(
            $family, $Size,
            [System.Drawing.FontStyle]::Regular,
            [System.Drawing.GraphicsUnit]::Pixel)
    }
    catch {
        $pfc.Dispose()
        return $null
    }

    return [pscustomobject]@{
        Font       = $font
        Family     = $family.Name
        Path       = $Path
        Collection = $pfc
    }
}

$ProbeChar = [string][char]0x6C49   # U+6C49 HAN

$chosen = $null
$candidateFiles = @(
    'C:\Windows\Fonts\simsun.ttc',
    'C:\Windows\Fonts\msyh.ttc',
    'C:\Windows\Fonts\msyhbd.ttc',
    'C:\Windows\Fonts\simhei.ttf'
)

foreach ($path in $candidateFiles) {
    if (-not (Test-Path -LiteralPath $path)) { continue }
    $candidate = New-FontCandidate -Path $path -Size 16
    if ($null -eq $candidate) { continue }

    $probe = Get-GlyphBitmap -Font $candidate.Font -Text $ProbeChar -Width 16 -Height 16
    if (Test-GlyphBitmap $probe) {
        $chosen = $candidate
        break
    }
    $candidate.Font.Dispose()
    $candidate.Collection.Dispose()
}

if ($null -eq $chosen) {
    # Last resort: any installed family that can draw the probe character.
    $installed = New-Object System.Drawing.Text.InstalledFontCollection
    foreach ($family in $installed.Families) {
        try {
            $font = New-Object System.Drawing.Font(
                $family, 16,
                [System.Drawing.FontStyle]::Regular,
                [System.Drawing.GraphicsUnit]::Pixel)
        }
        catch {
            continue
        }
        $probe = Get-GlyphBitmap -Font $font -Text $ProbeChar -Width 16 -Height 16
        if (Test-GlyphBitmap $probe) {
            $chosen = [pscustomobject]@{
                Font       = $font
                Family     = $family.Name
                Path       = '(installed font)'
                Collection = $installed
            }
            break
        }
        $font.Dispose()
    }
}

if ($null -eq $chosen) {
    throw 'No font capable of rendering U+6C49 was found.'
}

$font = $chosen.Font
Write-Host ("Font: {0} ({1})" -f $chosen.Family, $chosen.Path)

# ---------------------------------------------------------------------------
# ASCII 0x20..0x7E -> 95 glyphs of 8x16
# ---------------------------------------------------------------------------

$AsciiCount = 95
$asciiGlyphs = New-Object 'System.Collections.Generic.List[byte[]]'
for ($code = 0x20; $code -le 0x7E; $code++) {
    $text = [string][char]$code
    $glyph = Get-GlyphBitmap -Font $font -Text $text -Width 8 -Height 16
    if ($glyph.Length -ne 16) { throw "Internal error: ASCII glyph $code is $($glyph.Length) bytes" }
    $asciiGlyphs.Add($glyph)
}
Write-Host ("ASCII glyphs: {0}" -f $asciiGlyphs.Count)

# ---------------------------------------------------------------------------
# GB2312 0xA1..0xF7 / 0xA1..0xFE -> 16x16 glyphs, keyed by Unicode codepoint
#
# Starting at 0xA1 (not 0xB0) is deliberate: rows A1-A9 carry the symbols
# Chinese text actually uses - CJK punctuation (，。！？：；""''）、fullwidth
# ASCII, box drawing, etc.  Skipping them made every comma and full stop
# render as '?'.
#
# CP936 (the Windows superset of GB2312) is used for decoding, so a handful
# of pairs that are not in GB2312 still produce valid characters; the sort at
# the end keeps the binary-search lookup valid regardless of source order.
# ---------------------------------------------------------------------------

$gbEnc = [System.Text.Encoding]::GetEncoding(936)
$cjkMap = @{}
$failedPairs = New-Object 'System.Collections.Generic.List[string]'
$skippedGlyphs = New-Object 'System.Collections.Generic.List[uint32]'
$duplicateCount = 0
$pairTotal = 0

for ($lead = 0xA1; $lead -le 0xF7; $lead++) {
    for ($trail = 0xA1; $trail -le 0xFE; $trail++) {
        $pairTotal++
        $pairText = '{0:X2}{1:X2}' -f $lead, $trail

        # CP936 is the Windows superset of GB2312.
        $decoded = $gbEnc.GetString([byte[]]@([byte]$lead, [byte]$trail))
        if ($decoded.Length -ne 1) {
            $failedPairs.Add($pairText)
            continue
        }

        $cp = [uint32][int][char]$decoded[0]
        if ($cp -eq 0x003F -or $cp -eq 0xFFFD -or $cp -lt 0x0020) {
            $failedPairs.Add($pairText)
            continue
        }
        if ($cjkMap.ContainsKey($cp)) {
            $duplicateCount++
            continue
        }

        $glyph = Get-GlyphBitmap -Font $font -Text $decoded -Width 16 -Height 16
        if ($glyph.Length -ne 32) { throw "Internal error: CJK glyph $pairText is $($glyph.Length) bytes" }
        if (-not (Test-GlyphBitmap $glyph)) {
            $skippedGlyphs.Add($cp)
            continue
        }
        $cjkMap[$cp] = $glyph
    }

    if ((($lead - 0xB0) % 8) -eq 7) {
        Write-Host ("  ... 0x{0:X2} done, {1} unique codepoints" -f $lead, $cjkMap.Count)
    }
}

# Sort by Unicode codepoint ascending (required by the binary-search lookup).
$codepoints = New-Object 'System.Collections.Generic.List[uint32]'
foreach ($cp in $cjkMap.Keys) { $codepoints.Add([uint32]$cp) }
$codepoints.Sort()

Write-Host ("GB2312 pairs scanned: {0}" -f $pairTotal)
Write-Host ("Pairs that failed to decode: {0}" -f $failedPairs.Count)
if ($failedPairs.Count -gt 0) {
    Write-Host ("  " + ($failedPairs -join ' '))
}
Write-Host ("Blank/skipped glyphs: {0}" -f $skippedGlyphs.Count)
if ($skippedGlyphs.Count -gt 0) {
    Write-Host ("  " + (($skippedGlyphs | ForEach-Object { 'U+{0:X4}' -f $_ }) -join ' '))
}
Write-Host ("Duplicate codepoints ignored: {0}" -f $duplicateCount)
Write-Host ("CJK glyphs: {0}" -f $codepoints.Count)

# ---------------------------------------------------------------------------
# WRITE BLOB
# ---------------------------------------------------------------------------

$ms = New-Object System.IO.MemoryStream
$bw = New-Object System.IO.BinaryWriter($ms)
try {
    $bw.Write([byte[]]@(0x57, 0x4A, 0x5A, 0x46))   # 'WJZF'
    $bw.Write([uint16]1)                            # version
    $bw.Write([uint16]$AsciiCount)                  # ascii_count
    $bw.Write([uint32]$codepoints.Count)            # cjk_count

    foreach ($glyph in $asciiGlyphs) {
        $bw.Write([byte[]]$glyph)
    }

    foreach ($cp in $codepoints) {
        $bw.Write([uint32]$cp)
        $bw.Write([byte[]]$cjkMap[$cp])
    }

    $bw.Flush()
    $bytes = $ms.ToArray()
}
finally {
    $bw.Dispose()
    $ms.Dispose()
}

[System.IO.File]::WriteAllBytes($OutFile, $bytes)
Write-Host ("Wrote: {0}" -f $OutFile)
Write-Host ("File size: {0} bytes" -f $bytes.Length)

if ($null -ne $chosen.Collection) { $chosen.Collection.Dispose() }
$font.Dispose()
