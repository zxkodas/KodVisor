# Builds everything, then runs every test.
$ErrorActionPreference = 'Stop'
$build = Join-Path $PSScriptRoot 'build'

& (Join-Path $PSScriptRoot 'build.ps1')
if ($LASTEXITCODE -ne 0) { exit 1 }

& "$build\lc3-tests.exe"
$failed = $LASTEXITCODE -ne 0

# Run a real program from a file, the same way a user would.
$text = (& "$build\lc3.exe" "$build\hello.obj") -join "`n"
if ($LASTEXITCODE -eq 0 -and $text.StartsWith("Hello from LC-3!`n54321")) {
    Write-Host 'ok      hello program'
} else {
    Write-Host "FAILED  hello program. It printed: $text"
    $failed = $true
}

$text = (& "$build\check-hypervisor.exe") -join "`n"
if ($LASTEXITCODE -eq 0) {
    Write-Host 'ok      hypervisor check'
} else {
    Write-Host "FAILED  hypervisor check. It printed: $text"
    $failed = $true
}

& "$build\vm-tests.exe"
if ($LASTEXITCODE -ne 0) { $failed = $true }

# Runs a guest and compares everything it printed. A guest that gets stuck would
# never end by itself, so it has 10 seconds.
function Test-Guest($name, $file, $expectedText, $expectedCode) {
    $info = New-Object Diagnostics.ProcessStartInfo "$build\vm.exe", "`"$file`""
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $process = [Diagnostics.Process]::Start($info)
    $output = $process.StandardOutput.ReadToEndAsync()
    if (-not $process.WaitForExit(10000)) {
        $process.Kill()
        Write-Host "FAILED  $name. It was still running after 10 seconds."
        $script:failed = $true
        return
    }
    $text = $output.Result.Replace("`r", '').Trim()
    if ($text -eq $expectedText -and $process.ExitCode -eq $expectedCode) {
        Write-Host "ok      $name"
    } else {
        Write-Host "FAILED  $name. It ended with code $($process.ExitCode) and printed: $text"
        $script:failed = $true
    }
}

Test-Guest 'mini OS prints' "$build\minios.bin" `
    "Hello from the mini OS!`nI run in 64-bit mode.`n`n[the guest turned itself off]" 0

# ud2 is an instruction that always fails. This guest can't handle that, so it crashes.
[IO.File]::WriteAllBytes("$build\crash.bin", [byte[]](0x90, 0x0F, 0x0B)) # nop, ud2
Test-Guest 'crash is explained' "$build\crash.bin" '[the guest crashed near address 0x100001]' 1

Test-Guest 'missing file' "$build\missing.bin" "Can't open $build\missing.bin" 2

# 1 byte more than fits: 64 MiB of memory, minus the first 1 MiB.
$big = [IO.File]::Create("$build\big.bin")
$big.SetLength(63MB + 1)
$big.Close()
Test-Guest 'too big file' "$build\big.bin" "$build\big.bin is too big for the guest's memory" 2
Remove-Item "$build\big.bin"

if ($failed) { Write-Host 'TESTS FAILED'; exit 1 }
Write-Host 'ALL TESTS PASSED'
exit 0
