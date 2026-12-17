# Downloads what stage 4 needs into the pc folder.
# SeaBIOS is free software (LGPL). We use the copy that QEMU, another VM program, has ready.
$files = @(
    @{ Name = 'bios-256k.bin' # SeaBIOS 1.17.0, 256 KB
       From = 'https://raw.githubusercontent.com/qemu/qemu/v11.2.0/pc-bios/bios-256k.bin'
       Hash = 'AE6F6AA973AACCC143F57AA960FB035FD9DE4DAEE4AD0CD713322F8C259E7650' }
    @{ Name = 'vgabios.bin' # the graphics card's program, also from SeaBIOS, 38 KB
       From = 'https://raw.githubusercontent.com/qemu/qemu/v11.2.0/pc-bios/vgabios.bin'
       Hash = 'A7EA86BB06A58FF969FD0942E73B8EAE00CB58E4C90BCCBD900F6A3A01F54FBB' }
    @{ Name = 'FD14-LiteUSB.zip' # FreeDOS 1.4, a free DOS, on a small disk. 17 MB
       From = 'https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/distributions/1.4/FD14-LiteUSB.zip'
       Hash = '857DCD2EBF9D3D094320154DB5FB5B830ACBA6FB98F981A95A0CA7AB3350338B' }
)
$pc = Join-Path (Split-Path $PSScriptRoot) 'pc'
& (Join-Path $PSScriptRoot 'download.ps1') $pc $files

# The disk is inside the zip. The VM writes on it, so a copy that is already there is kept.
# To start again with a clean one, delete it and run this script.
$disk = Join-Path $pc 'FD14LITE.img'
if (-not (Test-Path $disk)) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::OpenRead((Join-Path $pc 'FD14-LiteUSB.zip'))
    try { [IO.Compression.ZipFileExtensions]::ExtractToFile($zip.GetEntry('FD14LITE.img'), $disk) }
    finally { $zip.Dispose() }
}
Write-Host 'ok      FD14LITE.img'
