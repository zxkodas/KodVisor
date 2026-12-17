# Downloads the Linux files that stage 3 uses into the linux folder, about 14 MB.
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
    @{ Name = 'busybox-static-1.38.0-r10.apk' # the shell and its commands
       From = "$alpine/main/x86_64/busybox-static-1.38.0-r10.apk"
       Hash = 'E030143299787ED823D5DA8A8B975BDCB9FB80F49D42A9C9CCF5095DFBEA3242' }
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
