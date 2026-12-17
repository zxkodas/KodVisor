# Downloads the Linux files that stage 3 uses into the linux folder, about 29 MB.
# They come from Alpine, a small Linux. Files that are already there are kept.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue' # the progress bar makes downloads much slower
[Net.ServicePointManager]::SecurityProtocol = 'Tls12'
$folder = Join-Path (Split-Path $PSScriptRoot) 'linux'
$alpine = 'https://dl-cdn.alpinelinux.org/alpine/v3.25'

# The hash is like a fingerprint of the file. If one byte changes, the hash changes too.
# Alpine replaces these files when it updates. Then the hash won't match, and that's
# good: our tests are made for exactly these versions.
$files = @(
    @{ Name = 'vmlinuz-virt' # the kernel, version 7.3.9
       From = "$alpine/releases/x86_64/netboot-3.25.1/vmlinuz-virt"
       Hash = 'E0D2B6564C86A6979191387635E362B980AE948046DC0E4C85112064245ADEA2' }
    # Alpine's own initramfs. We only take the driver of the network card from it: the part of
    # Linux that knows how to use the card. It only works with exactly this kernel.
    @{ Name = 'initramfs-virt'
       From = "$alpine/releases/x86_64/netboot-3.25.1/initramfs-virt"
       Hash = '229A8C43670FB2BEBCFA8D8970CD91DB64475B96AC00E7B949F6B681FF61C878' }
    @{ Name = 'alpine-minirootfs-3.25.1-x86_64.tar.gz' # a small but complete system
       From = "$alpine/releases/x86_64/alpine-minirootfs-3.25.1-x86_64.tar.gz"
       Hash = 'B1382140C8E6C1B83D2AA7A1E2F1EA96D049110E9E75F79EA64AF63EC0FA5A53' }
    # neofetch shows facts about the computer, with a drawing. Alpine doesn't have it
    # anymore, so it comes from its author. It needs bash, and bash needs the other three.
    @{ Name = 'neofetch'
       From = 'https://raw.githubusercontent.com/dylanaraps/neofetch/7.1.0/neofetch'
       Hash = '3DC33493E54029FB1528251552093A9F9A2894FCF94F9C3A6F809136A42348C7' }
    @{ Name = 'bash-5.3.9-r2.apk'
       From = "$alpine/main/x86_64/bash-5.3.9-r2.apk"
       Hash = '8C82FC6267127E862A54A3217599E00071CAE762035565A425771BDA80BC6E53' }
    @{ Name = 'readline-8.3.3-r1.apk'
       From = "$alpine/main/x86_64/readline-8.3.3-r1.apk"
       Hash = '066658219A8E18F88ABEFFF0DD71D44FABF30B65ACB5ED28DE03D56EDC1D117A' }
    @{ Name = 'libncursesw-6.6_p20261114-r0.apk'
       From = "$alpine/main/x86_64/libncursesw-6.6_p20261114-r0.apk"
       Hash = '8B587A65D09ECBD5D83AD02BEC88EAACF7C7420539BF4A8597B42C541216DCEB' }
    @{ Name = 'ncurses-terminfo-base-6.6_p20261114-r0.apk'
       From = "$alpine/main/x86_64/ncurses-terminfo-base-6.6_p20261114-r0.apk"
       Hash = '6649525D0AB6E6E0654B7A91B06295E72B97E79CD9B875280680F6FC6A687F4B' }
    # ssh: a shell on another computer, through the network. It needs the other two.
    @{ Name = 'openssh-client-default-10.6_p2-r0.apk'
       From = "$alpine/main/x86_64/openssh-client-default-10.6_p2-r0.apk"
       Hash = '63034E35C3486502B58C7355B5E4FBAC11EA55E91A81758233ED9ABF8666C295' }
    @{ Name = 'openssh-client-common-10.6_p2-r0.apk'
       From = "$alpine/main/x86_64/openssh-client-common-10.6_p2-r0.apk"
       Hash = '82D66F008E5317C0BFDEB9EA53444E479CD07E7A84B9DAC3C681DDA95B8BFE92' }
    @{ Name = 'libedit-20260512.3.1-r0.apk'
       From = "$alpine/main/x86_64/libedit-20260512.3.1-r0.apk"
       Hash = 'CD33045F0CFE152DB2A32CA01E3EBBA5416110586B5DA48FEB743B58558CC417' }
)

New-Item -ItemType Directory -Force $folder | Out-Null
foreach ($file in $files) {
    $path = Join-Path $folder $file.Name
    if (-not (Test-Path $path)) {
        Invoke-WebRequest $file.From -OutFile "$path.new" -UseBasicParsing
        $hash = (Get-FileHash "$path.new" -Algorithm SHA256).Hash
        if ($hash -ne $file.Hash) {
            Remove-Item "$path.new"
            throw "$($file.Name) is not the file we expected. Its hash is $hash."
        }
        Move-Item "$path.new" $path
    }
    Write-Host "ok      $($file.Name)"
}
