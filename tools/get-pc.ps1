# Downloads what stages 4, 5 and 6 need into the pc folder.
# SeaBIOS is free software (LGPL). We use the copy that QEMU, another VM program, has ready.
$files = @(
    @{ Name = 'bios-256k.bin' # SeaBIOS 1.17.0, 256 KB
       From = 'https://raw.githubusercontent.com/qemu/qemu/v11.2.0/pc-bios/bios-256k.bin'
       Hash = 'AE6F6AA973AACCC143F57AA960FB035FD9DE4DAEE4AD0CD713322F8C259E7650' }
    @{ Name = 'vgabios-stdvga.bin' # the graphics card's program, also from SeaBIOS, 39 KB. It asks
       # the PCI bus where the card's pixels are
       From = 'https://raw.githubusercontent.com/qemu/qemu/v11.2.0/pc-bios/vgabios-stdvga.bin'
       Hash = 'E8FC9E55790DBE3CB31F019A3DEB57206BA6C54F5E581ADB2AB2677A9D391472' }
    @{ Name = 'FD14-LiteUSB.zip' # FreeDOS 1.4, a free DOS, on a small disk. 17 MB
       From = 'https://www.ibiblio.org/pub/micro/pc-stuff/freedos/files/distributions/1.4/FD14-LiteUSB.zip'
       Hash = '857DCD2EBF9D3D094320154DB5FB5B830ACBA6FB98F981A95A0CA7AB3350338B' }
    @{ Name = 'kolibrios-img.7z' # KolibriOS 0.7.7.0+8930, a small system with a desktop. 1.3 MB
       From = 'https://builds.kolibrios.org/en_US/kolibrios-0.7.7.0%2B8930-d50642c-img.7z'
       Hash = 'D90F8FDB574F3AB6BE98F899F96244433BF0E1FF071C58736D4E55FA1AA73F54' }
    @{ Name = '7zr.exe' # 7-Zip 26.06, which opens that file. Windows can't. 0.6 MB
       From = 'https://github.com/ip7z/7zip/releases/download/26.06/7zr.exe'
       Hash = 'E80DB2DAD715A6C5ADABE292D31ED54E11F4E9B99CA349827B50573B175891BC' }
    @{ Name = 'reactos-bootcd.zip' # ReactOS 0.4.15, a free system like Windows: its install CD. 117 MB
       From = 'https://downloads.sourceforge.net/project/reactos/ReactOS/0.4.15/ReactOS-0.4.15-release-1-gdbb43bbaeb2-x86-iso.zip'
       Hash = '2BE97D87FD43C93185AA841C1742FE9265C58ABA0E517E20122DF19D9ADD1935' }
    @{ Name = 'alpine.iso' # Alpine 3.25.1, a small Linux: its CD for virtual machines. 71 MB
       From = 'https://dl-cdn.alpinelinux.org/alpine/v3.25/releases/x86_64/alpine-virt-3.25.1-x86_64.iso'
       Hash = '898A1DBCA84095F8D154FEB34C190D2E7D0C158057BF4013B41B666212D57352' }
    @{ Name = 'uefi.fd.bz2' # OVMF, a UEFI for virtual machines, also from QEMU. 2.2 MB
       From = 'https://raw.githubusercontent.com/qemu/qemu/v11.2.0/pc-bios/edk2-x86_64-code.fd.bz2'
       Hash = 'D914D82A64328DCC1AE6F775D648E67642ED8A5B3486FD223866A45FA3EB2430' }
    @{ Name = 'uefi-licenses.txt' # the licenses of OVMF and its parts. 43 KB
       From = 'https://raw.githubusercontent.com/qemu/qemu/v11.2.0/pc-bios/edk2-licenses.txt'
       Hash = '1DDEAED2E7D2E9ECB960BDFC1B8EE45387AFF70D056D985D145949AF3951657C' }
    @{ Name = 'seabios-COPYING.txt' # SeaBIOS's license, the LGPL, is in these two texts. The release
       # has SeaBIOS in it, so it needs them. 35 KB and 8 KB
       From = 'https://raw.githubusercontent.com/coreboot/seabios/rel-1.17.0/COPYING'
       Hash = '8CEB4B9EE5ADEDDE47B31E975C1D90C73AD27B6B165A1DCD80C7C545EB65B903' }
    @{ Name = 'seabios-COPYING.LESSER.txt'
       From = 'https://raw.githubusercontent.com/coreboot/seabios/rel-1.17.0/COPYING.LESSER'
       Hash = 'A853C2FFEC17057872340EEE242AE4D96CBF2B520AE27D903E1B2FEF1A5F9D1C' }
)
$pc = Join-Path (Split-Path $PSScriptRoot) 'pc'
& (Join-Path $PSScriptRoot 'download.ps1') $pc $files

# The disk is inside the zip. The VM writes on it, so a copy that is already there is kept.
# To start again with a clean one, delete it and run this script.
$disk = Join-Path $pc 'FD14LITE.img'
if (-not (Test-Path $disk)) {
    & "$env:SystemRoot\System32\tar.exe" -xf (Join-Path $pc 'FD14-LiteUSB.zip') -C $pc FD14LITE.img
    if ($LASTEXITCODE -ne 0) { throw "Can't open FD14-LiteUSB.zip" }
}
Write-Host 'ok      FD14LITE.img'

# The UEFI is packed. Our own unpacker needs a check, too.
$uefi = Join-Path $pc 'uefi.fd'
if (-not (Test-Path $uefi)) {
    & (Join-Path $PSScriptRoot 'unpack-bz2.ps1') "$uefi.bz2" "$uefi.new"
    if ((Get-FileHash "$uefi.new").Hash -ne '3C50FF1F61152D1D859C091714B2EB491FCABA53AEFDB6449714DE12CC31DFAE') {
        throw "uefi.fd wasn't unpacked right"
    }
    Move-Item "$uefi.new" $uefi
}
Write-Host 'ok      uefi.fd'

# KolibriOS is a floppy disk: every byte of it, in one file.
if (-not (Test-Path (Join-Path $pc 'kolibri.img'))) {
    & (Join-Path $pc '7zr.exe') x "-o$pc" (Join-Path $pc 'kolibrios-img.7z') kolibri.img | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "7zr.exe can't open kolibrios-img.7z" }
}
Write-Host 'ok      kolibri.img'

# The CD image is inside the zip. The VM only reads it, but it's big, so it's opened only once.
$iso = 'ReactOS-0.4.15-release-1-gdbb43bbaeb2-x86.iso'
if (-not (Test-Path (Join-Path $pc 'reactos.iso'))) {
    & "$env:SystemRoot\System32\tar.exe" -xf (Join-Path $pc 'reactos-bootcd.zip') -C $pc $iso
    if ($LASTEXITCODE -ne 0) { throw "Can't open reactos-bootcd.zip" }
    Rename-Item (Join-Path $pc $iso) 'reactos.iso'
}
Write-Host 'ok      reactos.iso'
