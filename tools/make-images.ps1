# Draws the icon and the banner of the project. You only need this after changing the drawing,
# because the pictures are in Git.
# The icon is a computer inside a computer. The colors are those of old graphics cards, and the
# letters come from the font of our VM's screen, which tools\get-pc.ps1 downloads.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$root = Split-Path $PSScriptRoot
$images = Join-Path $root 'docs\images'
New-Item -ItemType Directory -Force $images | Out-Null

$colors = @{
    black = '#000000'; blue = '#0000AA'; gray = '#AAAAAA'; dark = '#555555'
    white = '#FFFFFF'; yellow = '#FFFF55'; green = '#55FF55'
}
$brushes = @{}
foreach ($name in $colors.Keys) {
    $brushes[$name] = New-Object Drawing.SolidBrush ([Drawing.ColorTranslator]::FromHtml($colors[$name]))
}

# Each line is a rectangle: color, left, top, width, height. Later ones cover earlier ones.
$drawing32 = @'
black 1 1 30 24
gray 2 2 28 22
white 2 2 28 1
white 2 2 1 22
dark 3 23 27 1
dark 29 3 1 21
black 4 4 24 17
blue 5 5 22 15
black 9 7 14 9
gray 10 8 12 7
white 10 8 12 1
black 11 9 10 5
yellow 12 10 1 1
yellow 13 11 1 1
yellow 12 12 1 1
white 15 12 3 1
black 14 16 4 1
gray 11 17 10 1
green 25 22 2 1
black 11 25 10 2
dark 12 25 8 2
black 5 27 22 4
gray 6 28 20 2
white 6 28 20 1
dark 8 29 16 1
'@
# At 16 pixels, the big one would turn to mush. So this one has less detail.
$drawing16 = @'
black 0 0 16 13
gray 1 1 14 11
black 2 2 12 9
blue 3 3 10 7
gray 5 4 6 4
black 6 5 4 2
yellow 6 5 1 1
gray 6 9 4 1
black 5 13 6 1
black 2 14 12 2
gray 3 14 10 1
'@

# "scale" is how many pixels each square of the drawing gets.
function Draw-Icon($graphics, $drawing, $scale, $left = 0, $top = 0) {
    foreach ($line in $drawing.Trim() -split "`r?`n") {
        $color, $x, $y, $width, $height = $line -split ' '
        $graphics.FillRectangle($brushes[$color], $left + $scale * [int]$x, $top + $scale * [int]$y,
                                $scale * [int]$width, $scale * [int]$height)
    }
}

# Returns the bytes of a PNG picture.
function New-Picture($width, $height, $draw) {
    $bitmap = New-Object Drawing.Bitmap $width, $height
    $graphics = [Drawing.Graphics]::FromImage($bitmap)
    & $draw $graphics
    $stream = New-Object IO.MemoryStream
    $bitmap.Save($stream, [Drawing.Imaging.ImageFormat]::Png)
    $graphics.Dispose()
    $bitmap.Dispose()
    return , $stream.ToArray()
}

[IO.File]::WriteAllBytes("$images\icon.png", (New-Picture 512 512 { param($g) Draw-Icon $g $drawing32 16 }))

# The start screen of the guest's BIOS draws the same rectangles itself, so it gets them as C.
$pieces = foreach ($line in $drawing32.Trim() -split "`r?`n") {
    $color, $numbers = $line -split ' '
    "    {$($numbers -join ', '), 0x$($colors[$color].TrimStart('#'))},"
}
$header = @"
// Made by tools/make-images.ps1. Change the drawing there.
#ifndef LOGO_H
#define LOGO_H

// Where the logo is on the start screen, and how big each square of the drawing is.
#define LOGO_SCALE 6
#define LOGO_LEFT 264
#define LOGO_TOP 52

typedef struct {
    int left, top, width, height, color;
} LogoPiece;

// Later rectangles cover earlier ones.
static const LogoPiece logo[] = {
$($pieces -join "`n")
};

#endif

"@
[IO.File]::WriteAllText("$root\setup\logo.h", $header.Replace("`r`n", "`n"))

# An .ico file has the same picture in several sizes: a header of 6 bytes, then 16 bytes about
# each picture, and then the pictures.
$sizes = 16, 32, 48, 64, 256
$pictures = foreach ($size in $sizes) {
    $drawing, $scale = if ($size % 32) { $drawing16, ($size / 16) } else { $drawing32, ($size / 32) }
    , (New-Picture $size $size { param($g) Draw-Icon $g $drawing $scale })
}
$file = New-Object IO.MemoryStream
$writer = New-Object IO.BinaryWriter $file
foreach ($number in 0, 1, $sizes.Count) { $writer.Write([uint16]$number) }
$position = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $side = [byte]($sizes[$i] % 256) # 0 means 256
    foreach ($number in $side, $side, 0, 0) { $writer.Write([byte]$number) }
    foreach ($number in 1, 32) { $writer.Write([uint16]$number) } # 32 bits for each pixel
    foreach ($number in $pictures[$i].Length, $position) { $writer.Write([uint32]$number) }
    $position += $pictures[$i].Length
}
foreach ($picture in $pictures) { $writer.Write([byte[]]$picture) }
[IO.File]::WriteAllBytes("$root\vm\vm.ico", $file.ToArray())

# The font is somewhere inside the graphics card's program. We find it by the shape of the A.
$program = [IO.File]::ReadAllBytes("$root\pc\vgabios-stdvga.bin")
$hex = [BitConverter]::ToString($program)
$font = $hex.IndexOf('00-00-10-38-6C-C6-C6-FE-C6-C6-C6-C6-00-00-00-00') / 3 - 65 * 16
if ($font -lt 0) { throw 'The font was not found in vgabios-stdvga.bin' }

function Draw-Text($graphics, $text, $color, $scale, $left, $top) {
    foreach ($letter in [int[]][char[]]$text) {
        for ($y = 0; $y -lt 16; $y++) {
            $shape = $program[$font + $letter * 16 + $y]
            for ($x = 0; $x -lt 8; $x++) {
                if ($shape -band (0x80 -shr $x)) {
                    $graphics.FillRectangle($brushes[$color], $left + $x * $scale, $top + $y * $scale, $scale, $scale)
                }
            }
        }
        $left += 9 * $scale
    }
}

[IO.File]::WriteAllBytes("$images\banner.png", (New-Picture 1280 420 {
    param($g)
    $g.Clear([Drawing.ColorTranslator]::FromHtml($colors.blue))
    $g.FillRectangle($brushes.gray, 0, 0, 1280, 32)
    Draw-Text $g 'Press ESC for boot menu.' 'black' 2 16 0
    Draw-Icon $g $drawing32 9 56 80
    Draw-Text $g 'KodVisor' 'black' 10 406 98
    Draw-Text $g 'KodVisor' 'white' 10 396 88
    Draw-Text $g 'A PC inside your PC, built piece' 'white' 2 404 260
    Draw-Text $g 'by piece to learn how computers work.' 'white' 2 404 296
    Draw-Text $g 'C:\>' 'gray' 2 404 350
    $g.FillRectangle($brushes.yellow, 404 + 4 * 18, 376, 16, 6) # the cursor
}))
Write-Host 'ok      icon.png, banner.png, vm.ico, logo.h'
