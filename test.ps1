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

if ($failed) { Write-Host 'TESTS FAILED'; exit 1 }
Write-Host 'ALL TESTS PASSED'
exit 0
