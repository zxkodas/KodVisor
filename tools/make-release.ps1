# Makes the zip that other people download, and tries it as they would: unpacked into an empty
# folder. It needs tools\get-pc.ps1. No guest system goes into the zip.
param($version = '0.1.0-beta')
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot
$build = Join-Path $root 'build'
$pc    = Join-Path $root 'pc'
$tar   = "$env:SystemRoot\System32\tar.exe" # makes and opens zips. Part of Windows

& (Join-Path $root 'build.ps1')
if ($LASTEXITCODE -ne 0) { exit 1 }

# The name in the zip, and where the file comes from.
$files = [ordered]@{
    'KodVisor.exe'               = "$build\KodVisor.exe"
    'vm.exe'                     = "$build\vm.exe"
    'setup.rom'                  = "$build\setup.rom"
    'bios-256k.bin'              = "$pc\bios-256k.bin"
    'vgabios-stdvga.bin'         = "$pc\vgabios-stdvga.bin"
    'uefi.fd'                    = "$pc\uefi.fd"
    'uefi-licenses.txt'          = "$pc\uefi-licenses.txt"
    'README.txt'                 = "$root\docs\release\README.txt"
    'LICENSE.txt'                = "$root\LICENSE"
    'seabios-COPYING.txt'        = "$pc\seabios-COPYING.txt"
    'seabios-COPYING.LESSER.txt' = "$pc\seabios-COPYING.LESSER.txt"
}
$name = "KodVisor-$version"
$folder = "$build\release\$name"
$zip = "$build\$name.zip"
if (Test-Path "$build\release") { Remove-Item "$build\release" -Recurse -Force }
if (Test-Path $zip) { Remove-Item $zip }
New-Item -ItemType Directory -Force $folder | Out-Null
foreach ($file in $files.Keys) { Copy-Item $files[$file] "$folder\$file" }
& $tar -a -cf $zip -C "$build\release" $name
if ($LASTEXITCODE -ne 0) { throw "Can't make $zip" }

# The test. Outside the project, the launcher can't find anything in pc, only what the zip has.
$try = Join-Path $env:TEMP "kodvisor-release-$PID"
New-Item -ItemType Directory $try | Out-Null
try {
    & $tar -xf $zip -C $try
    if ($LASTEXITCODE -ne 0) { throw "Can't open $zip" }
    & $tar -xf "$pc\FD14-LiteUSB.zip" -C $try FD14LITE.img # a clean FreeDOS to start
    if ($LASTEXITCODE -ne 0) { throw "Can't open FD14-LiteUSB.zip" }
    $unpacked = "$try\$name"
    & "$build\launcher-tests-window.exe" "$unpacked\KodVisor.exe" "$unpacked\vgabios-stdvga.bin" `
        "$try\machines" "$try\FD14LITE.img"
    if ($LASTEXITCODE -ne 0) { throw 'The unpacked KodVisor failed its test' }
} finally {
    # A VM that just ended may hold its files a moment longer.
    Start-Sleep 1
    Remove-Item $try -Recurse -Force -ErrorAction SilentlyContinue
}
Write-Host ('ok      {0} ({1:N0} KB)' -f $zip, ((Get-Item $zip).Length / 1KB))
