# Packs Alpine, neofetch and our own files into an initramfs: a small set of files that Linux
# unpacks into memory when it starts. With it, Linux doesn't need a disk.
param([Parameter(Mandatory)][string]$Linux, [Parameter(Mandatory)][string]$Files,
      [Parameter(Mandatory)][string]$Out)
$ErrorActionPreference = 'Stop'

# The kind of each file and what its owner, its group and the others can do with it.
# Linux keeps both in one number, usually written in octal.
$program = [Convert]::ToInt32('100755', 8)
$text    = [Convert]::ToInt32('100644', 8)
$folder  = [Convert]::ToInt32('40755', 8)

# The format is called cpio. Each file is a header, its name and its content, and then
# comes the next file. The header is text: 13 numbers of 8 hexadecimal digits.
$archive = New-Object IO.MemoryStream
$script:count = 0

function Write-Padded([byte[]]$bytes) {
    $archive.Write($bytes, 0, $bytes.Length)
    while ($archive.Length % 4) { $archive.WriteByte(0) } # every part starts at a multiple of 4
}

function Add-File($name, $mode, [byte[]]$content = @()) {
    $script:count++
    $header = '070701' # says which version of cpio this is
    # Number of the file, mode, owner, group, links, date, size, 4 numbers for devices,
    # length of the name with its final zero, and a checksum that nobody uses.
    foreach ($number in $script:count, $mode, 0, 0, 1, 0, $content.Length, 0, 0, 0, 0, ($name.Length + 1), 0) {
        $header += '{0:X8}' -f $number
    }
    Write-Padded ([Text.Encoding]::ASCII.GetBytes("$header$name`0"))
    Write-Padded $content
}

function Add-Text($path, $name, $mode) {
    # Git on Windows may end lines with \r\n. Linux would take the \r as part of the line.
    $content = [IO.File]::ReadAllText($path).Replace("`r`n", "`n")
    Add-File $name $mode ([Text.Encoding]::UTF8.GetBytes($content))
}

# Alpine's files. Windows can't store Linux's links and permissions, so we don't unpack
# them here. tar can copy from one archive to another, and it knows cpio.
$packages = @(Get-ChildItem $Linux -Filter 'alpine-minirootfs-*.tar.gz') + @(Get-ChildItem $Linux -Filter '*.apk')
$packages = $packages | Where-Object Name -notlike 'busybox-static*' # an older version of this used it
$alpine = "$Out.alpine"
# The files that start with a dot, such as .PKGINFO, only describe the package.
& "$env:SystemRoot\System32\tar.exe" -cf $alpine --format newc --exclude '.[A-Z]*' --exclude '.p*-*' @($packages | ForEach-Object { '@' + $_.FullName })
if ($LASTEXITCODE -ne 0) { throw "Can't pack the files of Alpine" }
$bytes = [IO.File]::ReadAllBytes($alpine)
$archive.Write($bytes, 0, $bytes.Length)
Remove-Item $alpine

# Our files go in a second archive after the first one. Linux unpacks both in order, so
# ours replace Alpine's if the name is the same.
Add-Text (Join-Path $Linux 'neofetch') 'usr/bin/neofetch' $program
Add-Text (Join-Path $Files 'init') 'init' $program
Add-Text (Join-Path $Files 'etc\inittab') 'etc/inittab' $text

# The driver of the network card, and two that it needs. The last one, af_packet, lets a
# program send complete packets, which DHCP needs. Linux calls them modules: pieces of the
# kernel that are loaded later. initramfs/init loads them.
$modules = "$Out.modules"
New-Item -ItemType Directory -Force $modules | Out-Null
$names = 'failover', 'net_failover', 'virtio_net', 'af_packet'
& "$env:SystemRoot\System32\tar.exe" -xf (Join-Path $Linux 'initramfs-virt') -C $modules @($names | ForEach-Object { "*/$_.ko" })
if ($LASTEXITCODE -ne 0) { throw "Can't find the driver of the network card" }
Add-File 'modules' $folder
foreach ($name in $names) {
    $file = Get-ChildItem $modules -Recurse -Filter "$name.ko"
    Add-File "modules/$name.ko" $text ([IO.File]::ReadAllBytes($file.FullName))
}
Remove-Item -Recurse $modules

Add-File 'TRAILER!!!' 0 # this name marks the end
[IO.File]::WriteAllBytes($Out, $archive.ToArray())
