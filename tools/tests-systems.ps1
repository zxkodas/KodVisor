# The systems with a window: FreeDOS, KolibriOS, ReactOS, Windows XP, Alpine, Debian, and the launcher.
# test.ps1 starts it, after the build. It can also run alone.
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot
$build = Join-Path $root 'build'
$failed = $false
. (Join-Path $PSScriptRoot 'test-tools.ps1')

$bios = Join-Path $root 'pc\bios-256k.bin'
$vgabios = Join-Path $root 'pc\vgabios-stdvga.bin'
# The window, with SeaBIOS in it. This test reads the text from the window, and changes the CD.
if (Test-Path $bios) {
    New-BootCd "$build\tests-window.iso" 'Hello from the CD'
    $windowTest = Start-TestProgram 'vm-tests-window' "$build\vm.exe" $bios $vgabios "$build\tests-window.iso"
    if ($env:VM_TESTS_VISIBLE) { $windowTest.WaitForExit() }
}

# The user installs these two once, as the lessons show. The tests work on copies, because closing
# the VM is like pulling the plug, and the disks in the pc folder are the user's. Both take about
# a minute to start, so they run at the same time as each other and as FreeDOS and KolibriOS. With
# visible windows that isn't possible, because each test would find the windows of the others.
$running = @()
foreach ($system in @{ Name = 'ReactOS'; Test = 'reactos'; Disk = 'reactos.img'; Lesson = '12-reactos.md' },
                    @{ Name = 'Windows XP'; Test = 'xp'; Disk = 'windows.img'; Lesson = '13-windows-xp.md' }) {
    $installed = Join-Path $root "pc\$($system.Disk)"
    if (-not ((Test-Path $bios) -and (Test-Path $installed))) {
        Write-Result $system.Name $false "It is missing. Install it as docs\lessons\$($system.Lesson) shows."
        continue
    }
    $copy = "$build\tests-$($system.Test).img"
    Copy-Item $installed $copy
    $test = Start-TestProgram "vm-tests-$($system.Test)" "$build\vm.exe" $bios $vgabios $copy
    if ($env:VM_TESTS_VISIBLE) { $test.WaitForExit() }
    $running += @{ Test = $test; Copy = $copy }
}

$bad = "$build\tests-bad.bin" # a file that is nothing useful
[IO.File]::WriteAllBytes($bad, [byte[]](1, 2, 3))
$dosZip = Join-Path $root 'pc\FD14-LiteUSB.zip'
if ((Test-Path $bios) -and (Test-Path $dosZip)) {
    # Always a clean disk, because the test writes on it. The one in the pc folder is the user's.
    & "$env:SystemRoot\System32\tar.exe" -xf $dosZip -C $build FD14LITE.img
    $disk = "$build\FD14LITE.img"
    Test-Guest 'a file that is not the memory of a PC' @('--pc-memory', $bad, '--bios', $bios) `
        "Can't use ${bad}: this isn't the memory of a PC's clock" 2
    Test-Guest 'a file that is not a start screen' @('--setup', $bad, '--screen', $vgabios, '--bios', $bios) `
        "Can't use ${bad}: this isn't a program for the BIOS" 2
    $setupDisk = "$build\tests-setup.img"
    $launcherDisk = "$build\tests-launcher.img"
    New-BootCd "$build\tests-setup.iso" 'Hello from the CD'
    # Clean ones, because the next test writes on the other. If it fails, these two still can pass.
    Copy-Item $disk $setupDisk
    Copy-Item $disk $launcherDisk
    # More than 504 MB, because bigger disks need other numbers for their cylinders and heads.
    $empty = "$build\tests-empty.img"
    if (Test-Path $empty) { Remove-Item $empty }
    Test-Guest 'an empty disk is made' @('--new-disk', $empty, 1000) "$empty is now an empty disk of 1000 MB" 0
    Test-Guest 'a disk is never replaced' @('--new-disk', $empty, 1) "Can't make ${empty}: that file already exists" 2
    Invoke-TestProgram 'vm-tests-dos' "$build\vm.exe" $bios $vgabios $disk $empty
    Remove-Item $empty
    # These two also start FreeDOS. They run at the same time as KolibriOS below, which saves time.
    # With visible windows that isn't possible, because each test would find the others' windows.
    $launcherTest = Start-TestProgram 'launcher-tests-window' "$build\KodVisor.exe" $vgabios "$build\tests-launcher" $launcherDisk
    if ($env:VM_TESTS_VISIBLE) { $launcherTest.WaitForExit() }
    $setupTest = Start-TestProgram 'vm-tests-setup' "$build\vm.exe" $bios $vgabios "$build\setup.rom" $setupDisk "$build\tests-setup.iso" "$build\tests-setup.bin"
    if ($env:VM_TESTS_VISIBLE) { $setupTest.WaitForExit() }
} else {
    Write-Result 'FreeDOS' $false 'It is missing. Run tools\get-pc.ps1 to download it.'
}

$floppy = Join-Path $root 'pc\kolibri.img'
if ((Test-Path $bios) -and (Test-Path $floppy)) {
    Invoke-TestProgram 'vm-tests-kolibri' "$build\vm.exe" $bios $vgabios $floppy
} else {
    Write-Result 'KolibriOS' $false 'It is missing. Run tools\get-pc.ps1 to download it.'
}

# Debian needs a minute to start, so it runs at the same time as the next ones. It works on the disk
# itself, because copying 10 GB takes too long. The test turns the PC off as a user does.
$debian = Join-Path $root 'pc\debian.img'
$debianSettings = Join-Path $root 'pc\debian-uefi.bin'
$uefi = Join-Path $root 'pc\uefi.fd'
if ((Test-Path $uefi) -and (Test-Path $debian) -and (Test-Path $debianSettings)) {
    $debianTest = Start-TestProgram 'vm-tests-debian' "$build\vm.exe" $uefi $vgabios $debian $debianSettings "$build\tests-debian.log"
    if ($env:VM_TESTS_VISIBLE) { $debianTest.WaitForExit() }
} else {
    Write-Result 'Debian' $false 'It is missing. Install it as docs\lessons\20-debian.md shows.'
}

# It runs from the CD and never writes on it, so this one needs no copy.
$alpine = Join-Path $root 'pc\alpine.iso'
if ((Test-Path $bios) -and (Test-Path $alpine)) {
    Invoke-TestProgram 'vm-tests-alpine' "$build\vm.exe" $bios $vgabios $alpine "$build\tests-alpine.log"
    if (Test-Path $uefi) {
        $settings = "$build\tests-uefi-settings.bin"
        $uefiDisk = "$build\tests-uefi.img"
        foreach ($old in $settings, $uefiDisk) { if (Test-Path $old) { Remove-Item $old } }
        Test-Guest 'a disk for the UEFI is made' @('--new-disk', $uefiDisk, 64) "$uefiDisk is now an empty disk of 64 MB" 0
        Invoke-TestProgram 'vm-tests-alpine' "$build\vm.exe" $uefi $vgabios $alpine "$build\tests-uefi.log" $settings $uefiDisk
        foreach ($old in $settings, $uefiDisk) { if (Test-Path $old) { Remove-Item $old } }
    } else {
        Write-Result 'UEFI' $false 'It is missing. Run tools\get-pc.ps1 to download it.'
    }
} else {
    Write-Result 'Alpine' $false 'It is missing. Run tools\get-pc.ps1 to download it.'
}
if ($launcherTest) {
    Complete-TestProgram $launcherTest
    Complete-TestProgram $setupTest
    Remove-Item $disk, $setupDisk, $launcherDisk, "$build\tests-setup.iso"
}

foreach ($one in $running) {
    Complete-TestProgram $one.Test
    Remove-Item $one.Copy
}

if ($debianTest) { Complete-TestProgram $debianTest }

if ($windowTest) {
    Complete-TestProgram $windowTest
    Remove-Item "$build\tests-window.iso"
}

if ($failed) { exit 1 }
exit 0
