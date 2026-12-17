# Packs BusyBox and our own files into an initramfs: a small set of files that Linux
# unpacks into memory when it starts. With it, Linux doesn't need a disk.
param([Parameter(Mandatory)][string]$Package, [Parameter(Mandatory)][string]$Files,
      [Parameter(Mandatory)][string]$Out)
$ErrorActionPreference = 'Stop'

# The kind of each file and what its owner, its group and the others can do with it.
# Linux keeps both in one number, usually written in octal.
$folder  = [Convert]::ToInt32('040755', 8)
$program = [Convert]::ToInt32('100755', 8)
$text    = [Convert]::ToInt32('100644', 8)
$link    = [Convert]::ToInt32('120777', 8) # its content is the path of another file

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

function Add-Text($name, $mode) {
    # Git on Windows may end lines with \r\n. Linux would take the \r as part of the line.
    $content = [IO.File]::ReadAllText((Join-Path $Files $name)).Replace("`r`n", "`n")
    Add-File $name $mode ([Text.Encoding]::UTF8.GetBytes($content))
}

# Alpine's package is a .tar.gz file with another name, and Windows can open those.
$temporary = "$Out.files"
New-Item -ItemType Directory -Force $temporary | Out-Null
& "$env:SystemRoot\System32\tar.exe" -xf $Package -C $temporary bin/busybox.static
if ($LASTEXITCODE -ne 0) { throw "Can't open $Package" }
$busybox = [IO.File]::ReadAllBytes((Join-Path $temporary 'bin\busybox.static'))
Remove-Item -Recurse $temporary

foreach ($name in 'bin', 'dev', 'etc', 'proc', 'root', 'sys', 'tmp') { Add-File $name $folder }
Add-File 'bin/busybox' $program $busybox
Add-File 'bin/sh' $link ([Text.Encoding]::ASCII.GetBytes('busybox')) # init needs a shell to start
Add-Text 'init' $program
Add-Text 'etc/inittab' $text
Add-Text 'etc/passwd' $text
Add-Text 'etc/group' $text
Add-File 'TRAILER!!!' 0 # this name marks the end
[IO.File]::WriteAllBytes($Out, $archive.ToArray())
