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
# /MP: compiles several files at once, one on each CPU thread.
$strict = '/nologo', '/MP', '/std:c11', '/W4', '/WX', '/utf-8', '/D_CRT_SECURE_NO_WARNINGS'

# "-For32Bit" uses the compiler and the assembler for 32-bit programs.
function Invoke-Compile($name, $sources, $options, $assembly, $linkOptions, [switch]$For32Bit) {
    $compiler, $assembler = 'cl.exe', 'ml64.exe'
    if ($For32Bit) {
        $folder = Join-Path $env:VCToolsInstallDir 'bin\Hostx64\x86'
        $compiler, $assembler = "$folder\cl.exe", "$folder\ml.exe"
    }
    $objDir = Join-Path $build "obj-$name"
    New-Item -ItemType Directory -Force $objDir | Out-Null
    $files = @($sources | ForEach-Object { Join-Path $root $_ })
    $out = @()
    $failed = $false
    if ($assembly) { # the C compiler can't read assembly, so another tool goes first
        $asmObj = Join-Path $objDir 'assembly.obj'
        $out += & $assembler /nologo /c /W3 /WX "/Fo$asmObj" (Join-Path $root $assembly)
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
        $out += & $compiler $strict $options "/Fo$objDir\" "/Fd$objDir\" "/Fe$build\$name.exe" $files $linkOptions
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

# New files in the vm folder are found here. The tests only get the parts that work without a
# hypervisor and a window. Some tests are separate programs, which come below.
$all = @(Get-ChildItem (Join-Path $root "vm\*.c") | ForEach-Object { "vm\$($_.Name)" })
$whole = 'main', 'machine', 'bus', 'bios', 'hypervisor', 'hypervisor_cpu', 'hypervisor_emulator', 'window', 'window_input', 'window_frame', 'window_size', 'window_tools', 'alarm', 'keyboard', 'console'
$separate = 'tests_console', 'tests_window', 'tests_toolbar', 'tests_size', 'tests_screen', 'tests_web', 'tests_dos', 'tests_kolibri', 'tests_reactos', 'tests_xp', 'tests_alpine', 'tests_debian', 'tests_setup'
$notInTests = @($whole + $separate | ForEach-Object { "vm\$_.c" })
$ui = 'ui\draw.c', 'ui\button.c', 'ui\picture.c'
Invoke-Compile 'vm' (@($all -notlike 'vm\tests*') + $ui + 'vm\vm.rc') @('/O2')
Invoke-Compile 'vm-tests' @($all | Where-Object { $notInTests -notcontains $_ }) @('/Od', '/Zi', '/fsanitize=address')

# A separate program, because it needs a console of its own.
Invoke-Compile 'vm-tests-console' @('vm\tests_console.c') @('/Od', '/Zi')
# And this one gets a desktop of its own.
Invoke-Compile 'vm-tests-window' (@('vm\tests_window.c', 'vm\tests_toolbar.c', 'vm\tests_size.c', 'vm\tests_screen.c', 'vm\window.c', 'vm\window_input.c', 'vm\window_frame.c', 'vm\window_size.c', 'vm\window_tools.c') + $ui) @('/Od', '/Zi')
Invoke-Compile 'vm-tests-dos' @('vm\tests_dos.c', 'vm\tests_screen.c', 'ui\picture.c') @('/Od', '/Zi')
Invoke-Compile 'vm-tests-setup' @('vm\tests_setup.c', 'vm\tests_screen.c', 'ui\picture.c') @('/Od', '/Zi')
Invoke-Compile 'vm-tests-kolibri' @('vm\tests_kolibri.c', 'vm\tests_screen.c', 'ui\picture.c') @('/Od', '/Zi')
Invoke-Compile 'vm-tests-reactos' @('vm\tests_reactos.c', 'vm\tests_screen.c', 'vm\tests_web.c', 'ui\picture.c') @('/Od', '/Zi')
Invoke-Compile 'vm-tests-xp' @('vm\tests_xp.c', 'vm\tests_screen.c', 'vm\tests_web.c', 'ui\picture.c') @('/Od', '/Zi')
Invoke-Compile 'vm-tests-alpine' @('vm\tests_alpine.c', 'vm\tests_screen.c', 'vm\tests_web.c', 'ui\picture.c') @('/Od', '/Zi')
Invoke-Compile 'vm-tests-debian' @('vm\tests_debian.c', 'vm\tests_screen.c', 'vm\tests_web.c', 'ui\picture.c') @('/Od', '/Zi')

# The launcher. "/SUBSYSTEM:WINDOWS" means that it gets no console.
$launcher = 'launcher\machines.c', 'launcher\start.c', 'launcher\form.c', 'launcher\remove.c', 'vm\disk_file.c', 'launcher\launcher.rc'
Invoke-Compile 'KodVisor' ($ui + $launcher + 'launcher\view.c', 'launcher\view_form.c', 'launcher\fields.c', 'launcher\actions.c', 'launcher\main.c') @('/O2') $null @('/SUBSYSTEM:WINDOWS')
Invoke-Compile 'launcher-tests' ($launcher + 'ui\picture.c' + 'launcher\tests.c') @('/Od', '/Zi', '/fsanitize=address')
Invoke-Compile 'launcher-tests-window' @('launcher\tests_window.c', 'launcher\machines.c', 'ui\picture.c', 'vm\tests_screen.c') @('/Od', '/Zi')

# KodasOS runs without Windows. /GS- and /Zl leave out the parts of C that need
# Windows or the C library. /BASE is the address where the VM loads it.
Invoke-Compile 'kodasos' @('kodasos\kernel.c', 'kodasos\terminal.c', 'kodasos\time.c', 'kodasos\interrupts.c') @('/O2', '/GS-', '/Zl') 'kodasos\entry.asm' @(
    '/WX', '/NODEFAULTLIB', '/SUBSYSTEM:NATIVE', '/ENTRY:start', '/FIXED', '/DYNAMICBASE:NO', '/BASE:0x100000',
    '/IGNORE:4281') # a warning that such a low address is unusual for Windows
& (Join-Path $root 'tools\exe2bin.ps1') (Join-Path $build 'kodasos.exe') (Join-Path $build 'kodasos.bin')
Write-Host 'ok      kodasos.bin'

# The start screen and the setup of the guest's BIOS. It has 32 bits, and also runs without Windows. /arch:IA32
# leaves out the SSE registers, which nobody has turned on there.
Invoke-Compile 'setup' @(Get-ChildItem (Join-Path $root 'setup\*.c') | ForEach-Object { "setup\$($_.Name)" }) @('/O2', '/GS-', '/Zl', '/arch:IA32') 'setup\entry.asm' @(
    '/WX', '/NODEFAULTLIB', '/SUBSYSTEM:NATIVE', '/ENTRY:setup_start', '/FIXED', '/DYNAMICBASE:NO', '/BASE:0x20000',
    '/SAFESEH:NO', '/IGNORE:4281') -For32Bit
& (Join-Path $root 'tools\exe2bin.ps1') (Join-Path $build 'setup.exe') (Join-Path $build 'setup.rom') -Rom
Write-Host 'ok      setup.rom'

& (Join-Path $root 'tools\hex2obj.ps1') (Join-Path $root 'lc3\programs\hello.hex') (Join-Path $build 'hello.obj')
Write-Host 'ok      hello.obj'

$linux = Join-Path $root 'linux'
if (Test-Path (Join-Path $linux 'neofetch')) { # the last file that tools\get-linux.ps1 downloads
    & (Join-Path $root 'tools\make-initramfs.ps1') $linux (Join-Path $root 'initramfs') (Join-Path $build 'initramfs.cpio')
    Write-Host 'ok      initramfs.cpio'
}
exit 0
