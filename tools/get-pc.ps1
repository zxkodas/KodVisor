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
    @{ Name = 'kolibrios-img.7z' # KolibriOS 0.7.7.0+8930, a small system with a desktop. 1.3 MB
       From = 'https://builds.kolibrios.org/en_US/kolibrios-0.7.7.0%2B8930-d50642c-img.7z'
       Hash = 'D90F8FDB574F3AB6BE98F899F96244433BF0E1FF071C58736D4E55FA1AA73F54' }
    @{ Name = '7zr.exe' # 7-Zip 26.06, which opens that file. Windows can't. 0.6 MB
       From = 'https://github.com/ip7z/7zip/releases/download/26.06/7zr.exe'
       Hash = 'E80DB2DAD715A6C5ADABE292D31ED54E11F4E9B99CA349827B50573B175891BC' }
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

# KolibriOS is a floppy disk: every byte of it, in one file.
if (-not (Test-Path (Join-Path $pc 'kolibri.img'))) {
    & (Join-Path $pc '7zr.exe') x "-o$pc" (Join-Path $pc 'kolibrios-img.7z') kolibri.img | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "7zr.exe can't open kolibrios-img.7z" }
}
Write-Host 'ok      kolibri.img'
