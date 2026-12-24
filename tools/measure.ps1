# Measures how fast and how light the VM is: it starts Windows XP and Debian some times, one after the
# other, and prints the time until they're there, the CPU time, and the most memory that vm.exe had.
# Run build.ps1 first, and close other programs, because they would change the numbers. To compare two
# versions, keep the old vm.exe under another name. They take turns, so both have the same conditions:
#   .\tools\measure.ps1 -Vm build\vm-before.exe, build\vm.exe
#   .\tools\measure.ps1 -Systems xp -Runs 1
param([string[]]$Vm, [string[]]$Systems = @('xp', 'debian'), [int]$Runs = 3)
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot
$build = Join-Path $root 'build'
if (-not $Vm) { $Vm = Join-Path $build 'vm.exe' }
$vgabios = Join-Path $root 'pc\vgabios-stdvga.bin'

# The tests already know how to see that a system is there, so they do the work. They print their
# numbers when this is set.
$env:VM_MEASURE = '1'
function Measure-System($program, $test, $files) {
    $lines = & (Join-Path $build "$test.exe") $program @files
    $name = Split-Path $program -Leaf
    $lines | Where-Object { $_ -match '^(measure|FAILED)' } | ForEach-Object { Write-Host "$name  $_" }
    if ($LASTEXITCODE -ne 0) { Write-Host "$name  The test failed." }
}

try {
    $programs = @($Vm | ForEach-Object { (Resolve-Path $_).Path })
    $copy = Join-Path $build 'measure-xp.img'
    foreach ($run in 1..$Runs) {
        foreach ($program in $programs) {
            if ($Systems -contains 'xp') {
                # A new copy each time, because the test closes XP like pulling the plug.
                Copy-Item (Join-Path $root 'pc\windows.img') $copy
                Measure-System $program 'vm-tests-xp' @((Join-Path $root 'pc\bios-256k.bin'), $vgabios, $copy)
            }
            if ($Systems -contains 'debian') { # on the disk itself, as in the tests. It shuts Debian down
                Measure-System $program 'vm-tests-debian' @((Join-Path $root 'pc\uefi.fd'), $vgabios,
                    (Join-Path $root 'pc\debian.img'), (Join-Path $root 'pc\debian-uefi.bin'),
                    (Join-Path $build 'measure-debian.log'))
            }
        }
    }
} finally {
    Remove-Item Env:\VM_MEASURE
    if ($copy -and (Test-Path $copy)) { Remove-Item $copy }
}
