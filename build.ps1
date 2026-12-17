# Compiles everything into the build folder.
$ErrorActionPreference = 'Stop'
$root  = $PSScriptRoot
$build = Join-Path $root 'build'
$log   = Join-Path $build 'log.txt'
New-Item -ItemType Directory -Force $build | Out-Null
Set-Content $log '' -Encoding utf8

# The compiler needs settings from a Microsoft script. Load them once per PowerShell window.
if (-not $env:VSCMD_VER) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'Visual Studio Build Tools with the C++ tools were not found.' }
    $env:PATH += ';' + (Split-Path $vswhere) # Microsoft's script looks for vswhere here
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] }
    }
}

# /W4 /WX: many warnings, and every warning stops the build.
$strict = '/nologo', '/std:c11', '/W4', '/WX', '/utf-8', '/D_CRT_SECURE_NO_WARNINGS'

function Invoke-Compile($name, $sources, $options, $assembly, $linkOptions) {
    $objDir = Join-Path $build "obj-$name"
    New-Item -ItemType Directory -Force $objDir | Out-Null
    $files = @($sources | ForEach-Object { Join-Path $root $_ })
    $out = @()
    $failed = $false
    if ($assembly) { # the C compiler can't read assembly, so another tool goes first
        $asmObj = Join-Path $objDir 'assembly.obj'
        $out += & ml64.exe /nologo /c /W3 /WX "/Fo$asmObj" (Join-Path $root $assembly)
        $failed = $LASTEXITCODE -ne 0
        $files += $asmObj
    }
    foreach ($file in @($files -like '*.rc')) { # things that aren't code, such as the icon
        $resource = Join-Path $objDir 'resource.res'
        $out += & rc.exe /nologo "/fo$resource" $file
        $failed = $failed -or $LASTEXITCODE -ne 0
        $files = @($files -ne $file) + $resource
    }
    if (-not $failed) {
        if ($linkOptions) { $linkOptions = @('/link') + $linkOptions }
        $out += & cl.exe $strict $options "/Fo$objDir\" "/Fd$objDir\" "/Fe$build\$name.exe" $files $linkOptions
        $failed = $LASTEXITCODE -ne 0
    }
    Add-Content $log "== $name", $out -Encoding utf8
    if ($failed) {
        Write-Host "FAILED  $name"
        $out | Select-String 'error|warning' | Select-Object -First 15 | ForEach-Object { Write-Host "  $($_.Line)" }
        exit 1
    }
    Write-Host "ok      $name.exe"
}

Invoke-Compile 'lc3' @('lc3\main.c', 'lc3\lc3.c') @('/O2')
# The tests also use AddressSanitizer, which stops the program on memory mistakes.
Invoke-Compile 'lc3-tests' @('lc3\tests.c', 'lc3\lc3.c') @('/Od', '/Zi', '/fsanitize=address')
Invoke-Compile 'check-hypervisor' @('tools\check-hypervisor.c') @('/O2')
Invoke-Compile 'vm' @('vm\main.c', 'vm\vm.rc', 'vm\machine.c', 'vm\bus.c', 'vm\disk.c', 'vm\disk_file.c', 'vm\keyboard_chip.c', 'vm\hypervisor.c', 'vm\hypervisor_emulator.c', 'vm\vga.c', 'vm\vga_modes.c', 'vm\window.c', 'vm\settings.c', 'vm\bios.c', 'vm\boot.c', 'vm\linux.c', 'vm\serial.c', 'vm\pic.c', 'vm\pit.c', 'vm\rtc.c', 'vm\netcard.c', 'vm\network.c', 'vm\dhcp.c', 'vm\tcp.c', 'vm\nat.c', 'vm\nat_tcp.c', 'vm\alarm.c', 'vm\keyboard.c') @('/O2')
Invoke-Compile 'vm-tests' @('vm\tests.c', 'vm\tests_devices.c', 'vm\tests_bios.c', 'vm\settings.c', 'vm\tests_disk.c', 'vm\disk.c', 'vm\disk_file.c', 'vm\tests_keyboard.c', 'vm\keyboard_chip.c', 'vm\tests_vga.c', 'vm\tests_vga_modes.c', 'vm\vga.c', 'vm\vga_modes.c', 'vm\tests_network.c', 'vm\tests_nat.c', 'vm\tests_guest.c', 'vm\tests_tcp.c', 'vm\tests_nat_tcp.c', 'vm\boot.c', 'vm\linux.c', 'vm\serial.c', 'vm\pic.c', 'vm\pit.c', 'vm\rtc.c', 'vm\netcard.c', 'vm\network.c', 'vm\dhcp.c', 'vm\tcp.c', 'vm\nat.c', 'vm\nat_tcp.c') @('/Od', '/Zi', '/fsanitize=address')

# A separate program, because it needs a console of its own.
Invoke-Compile 'vm-tests-console' @('vm\tests_console.c') @('/Od', '/Zi')
# And this one gets a desktop of its own.
Invoke-Compile 'vm-tests-window' @('vm\tests_window.c', 'vm\tests_screen.c', 'vm\window.c') @('/Od', '/Zi')
Invoke-Compile 'vm-tests-dos' @('vm\tests_dos.c', 'vm\tests_screen.c') @('/Od', '/Zi')
Invoke-Compile 'vm-tests-kolibri' @('vm\tests_kolibri.c', 'vm\tests_screen.c') @('/Od', '/Zi')

# KodasOS runs without Windows. /GS- and /Zl leave out the parts of C that need
# Windows or the C library. /BASE is the address where the VM loads it.
Invoke-Compile 'kodasos' @('kodasos\kernel.c', 'kodasos\terminal.c', 'kodasos\time.c', 'kodasos\interrupts.c') @('/O2', '/GS-', '/Zl') 'kodasos\entry.asm' @(
    '/WX', '/NODEFAULTLIB', '/SUBSYSTEM:NATIVE', '/ENTRY:start', '/FIXED', '/DYNAMICBASE:NO', '/BASE:0x100000',
    '/IGNORE:4281') # a warning that such a low address is unusual for Windows
& (Join-Path $root 'tools\exe2bin.ps1') (Join-Path $build 'kodasos.exe') (Join-Path $build 'kodasos.bin')
Write-Host 'ok      kodasos.bin'

& (Join-Path $root 'tools\hex2obj.ps1') (Join-Path $root 'lc3\programs\hello.hex') (Join-Path $build 'hello.obj')
Write-Host 'ok      hello.obj'

$linux = Join-Path $root 'linux'
if ((Test-Path (Join-Path $linux 'neofetch')) -and (Test-Path (Join-Path $linux 'initramfs-virt'))) { # tools\get-linux.ps1 downloads it
    & (Join-Path $root 'tools\make-initramfs.ps1') $linux (Join-Path $root 'initramfs') (Join-Path $build 'initramfs.cpio')
    Write-Host 'ok      initramfs.cpio'
}
exit 0
