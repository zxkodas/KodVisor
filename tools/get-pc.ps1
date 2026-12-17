# Downloads what stage 4 needs into the pc folder.
# SeaBIOS is free software (LGPL). We use the copy that QEMU, another VM program, has ready.
$files = @(
    @{ Name = 'bios-256k.bin' # SeaBIOS 1.17.0, 256 KB
       From = 'https://raw.githubusercontent.com/qemu/qemu/v11.2.0/pc-bios/bios-256k.bin'
       Hash = 'AE6F6AA973AACCC143F57AA960FB035FD9DE4DAEE4AD0CD713322F8C259E7650' }
)
& (Join-Path $PSScriptRoot 'download.ps1') (Join-Path (Split-Path $PSScriptRoot) 'pc') $files
