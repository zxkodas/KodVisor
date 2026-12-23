# Draws the icon, the banner and the logo of the BIOS's start screen. You only need this after
# changing the drawing, because the pictures are in Git.
# The mark is a K. Its arm is one orange shape, the color of the main button in our windows.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$root = Split-Path $PSScriptRoot
$images = Join-Path $root 'docs\images'
New-Item -ItemType Directory -Force $images | Out-Null

# The colors of ui\theme.h.
$ground = '#0E0E10'; $orange = '#F0A030'; $white = '#F4F4F5'; $quiet = '#B4B4BB'
function Get-Color($hex) { [Drawing.ColorTranslator]::FromHtml($hex) }
function New-Brush($hex) { New-Object Drawing.SolidBrush (Get-Color $hex) }

function New-RoundPath($x, $y, $width, $height, $radius) {
    $path = New-Object Drawing.Drawing2D.GraphicsPath
    $d = 2 * $radius
    $path.AddArc($x, $y, $d, $d, 180, 90)
    $path.AddArc($x + $width - $d, $y, $d, $d, 270, 90)
    $path.AddArc($x + $width - $d, $y + $height - $d, $d, $d, 0, 90)
    $path.AddArc($x, $y + $height - $d, $d, $d, 90, 90)
    $path.CloseFigure()
    return $path
}

# The K on a square of 256 units, drawn with "size" pixels on each side.
function Draw-Mark($graphics, $left, $top, $size, [switch]$Tile) {
    $state = $graphics.Save()
    $graphics.TranslateTransform($left, $top)
    $graphics.ScaleTransform($size / 256, $size / 256)
    if ($Tile) { $graphics.FillPath((New-Brush $ground), (New-RoundPath 8 8 240 240 52)) }
    $graphics.FillPath((New-Brush $white), (New-RoundPath 66 56 34 144 8))
    $arm = 114, 128, 194, 56, 194, 100, 162, 128, 194, 156, 194, 200
    $points = for ($i = 0; $i -lt $arm.Count; $i += 2) { New-Object Drawing.PointF $arm[$i], $arm[$i + 1] }
    $graphics.FillPolygon((New-Brush $orange), [Drawing.PointF[]]$points)
    $graphics.Restore($state)
}

function New-Bitmap($width, $height, $draw) {
    $bitmap = New-Object Drawing.Bitmap $width, $height
    $graphics = [Drawing.Graphics]::FromImage($bitmap)
    $graphics.SmoothingMode = 'AntiAlias' # soft edges instead of steps
    $graphics.PixelOffsetMode = 'HighQuality'
    $graphics.TextRenderingHint = 'AntiAliasGridFit'
    & $draw $graphics
    $graphics.Dispose()
    return $bitmap
}

# Returns the bytes of a PNG picture.
function New-Picture($width, $height, $draw) {
    $bitmap = New-Bitmap $width $height $draw
    $stream = New-Object IO.MemoryStream
    $bitmap.Save($stream, [Drawing.Imaging.ImageFormat]::Png)
    $bitmap.Dispose()
    return , $stream.ToArray()
}

[IO.File]::WriteAllBytes("$images\icon.png", (New-Picture 512 512 { param($g) Draw-Mark $g 0 0 512 -Tile }))

# The banner shows the real app: two pictures of its windows, which are in docs\images, over a big
# arm of the K.
function Draw-Window($graphics, $name, $left, $top, $width) {
    $picture = [Drawing.Image]::FromFile("$images\$name")
    $height = [int]($width * $picture.Height / $picture.Width)
    for ($i = 14; $i -gt 0; $i -= 2) { # a soft shadow, so that the window stands out on the orange
        $shade = New-Object Drawing.SolidBrush ([Drawing.Color]::FromArgb(22, 0, 0, 0))
        $graphics.FillPath($shade, (New-RoundPath ($left - $i) ($top - $i + 10) ($width + 2 * $i) ($height + 2 * $i) (8 + $i)))
    }
    $graphics.DrawImage($picture, $left, $top, $width, $height)
    $picture.Dispose()
}

[IO.File]::WriteAllBytes("$images\banner.png", (New-Picture 1280 560 {
    param($g)
    $g.Clear((Get-Color $ground))
    $g.InterpolationMode = 'HighQualityBicubic'
    $arm = 800, 0, 1280, 0, 1280, 560, 800, 560, 540, 280
    $points = for ($i = 0; $i -lt $arm.Count; $i += 2) { New-Object Drawing.PointF $arm[$i], $arm[$i + 1] }
    $g.FillPolygon((New-Brush $orange), [Drawing.PointF[]]$points)
    Draw-Window $g 'launcher.png' 668 44 566
    Draw-Window $g 'vm-window.png' 590 240 336

    $pixels = [Drawing.GraphicsUnit]::Pixel
    $bold = [Drawing.FontStyle]::Bold
    $plain = [Drawing.FontStyle]::Regular
    Draw-Mark $g 40 50 150
    $g.DrawString('KodVisor', (New-Object Drawing.Font 'Bahnschrift', 102, $bold, $pixels), (New-Brush $white), 56, 200)
    $line = New-Object Drawing.Font 'Bahnschrift', 40, $plain, $pixels
    $g.DrawString('A whole PC', $line, (New-Brush $white), 66, 336)
    $g.DrawString('in a window.', $line, (New-Brush $orange), 66, 384)
    $small = New-Object Drawing.Font 'Segoe UI', 21, $plain, $pixels
    $g.DrawString('Written from zero in C, for Windows.', $small, (New-Brush $quiet), 68, 462)
}))

# The start screen of the guest's BIOS can only fill rectangles. So the mark becomes a list of
# them: in each row, pixels of the same color side by side are one, and equal rows below grow it.
$side = 192
$bitmap = New-Bitmap $side $side { param($g) $g.Clear((Get-Color $ground)); Draw-Mark $g 0 0 $side }
$empty = (Get-Color $ground).ToArgb()
$pieces = New-Object Collections.ArrayList
$growing = @{} # the rectangles that reach the row above
for ($y = 0; $y -lt $side; $y++) {
    $now = @{}
    for ($x = 0; $x -lt $side; $x += $width) {
        $color = $bitmap.GetPixel($x, $y).ToArgb()
        $width = 1
        while ($x + $width -lt $side -and $bitmap.GetPixel($x + $width, $y).ToArgb() -eq $color) { $width++ }
        if ($color -eq $empty) { continue }
        $key = "$x $width $color"
        $piece = $growing[$key]
        if ($piece) { $piece.height++ }
        else {
            $piece = @{ left = $x; top = $y; width = $width; height = 1; color = $color -band 0xFFFFFF }
            [void]$pieces.Add($piece)
        }
        $now[$key] = $piece
    }
    $growing = $now
}
$bitmap.Dispose()
$lines = foreach ($p in $pieces) {
    '    {{{0}, {1}, {2}, {3}, 0x{4}}},' -f $p.left, $p.top, $p.width, $p.height, $p.color.ToString('X6')
}
$header = @"
// Made by tools/make-images.ps1. Change the drawing there.
#ifndef LOGO_H
#define LOGO_H

// Where the logo is on the start screen, and its width and height.
#define LOGO_LEFT 264
#define LOGO_TOP 52
#define LOGO_SIZE $side

typedef struct {
    short left, top, width, height;
    int color;
} LogoPiece;

static const LogoPiece logo[] = {
$($lines -join "`n")
};

#endif

"@
[IO.File]::WriteAllText("$root\setup\logo.h", $header.Replace("`r`n", "`n"))

# An .ico file has the same picture in several sizes: a header of 6 bytes, then 16 bytes about
# each picture, and then the pictures.
$sizes = 16, 20, 24, 32, 48, 64, 256
$pictures = foreach ($size in $sizes) {
    , (New-Picture $size $size { param($g) Draw-Mark $g 0 0 $size -Tile })
}
$file = New-Object IO.MemoryStream
$writer = New-Object IO.BinaryWriter $file
foreach ($number in 0, 1, $sizes.Count) { $writer.Write([uint16]$number) }
$position = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $length = [byte]($sizes[$i] % 256) # 0 means 256
    foreach ($number in $length, $length, 0, 0) { $writer.Write([byte]$number) }
    foreach ($number in 1, 32) { $writer.Write([uint16]$number) } # 32 bits for each pixel
    foreach ($number in $pictures[$i].Length, $position) { $writer.Write([uint32]$number) }
    $position += $pictures[$i].Length
}
foreach ($picture in $pictures) { $writer.Write([byte[]]$picture) }
[IO.File]::WriteAllBytes("$root\vm\vm.ico", $file.ToArray())
Write-Host "ok      icon.png, banner.png, vm.ico, logo.h ($($pieces.Count) rectangles)"
