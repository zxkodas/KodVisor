# Builds everything, then runs every test.
$ErrorActionPreference = 'Stop'
$build = Join-Path $PSScriptRoot 'build'
$failed = $false
. (Join-Path $PSScriptRoot 'tools\test-tools.ps1')

& (Join-Path $PSScriptRoot 'build.ps1')
if ($LASTEXITCODE -ne 0) { exit 1 }

Invoke-TestProgram 'lc3-tests'

# Run a real program from a file, the same way a user would.
$text = (& "$build\lc3.exe" "$build\hello.obj") -join "`n"
Write-Result 'hello program' ($LASTEXITCODE -eq 0 -and $text.StartsWith("Hello from LC-3!`n54321")) "It printed: $text"

Invoke-TestProgram 'vm-tests'
Invoke-TestProgram 'launcher-tests' "$build\vm.exe"

& (Join-Path $PSScriptRoot 'tools\tests-time.ps1') # first, because the others would disturb it
if ($LASTEXITCODE -ne 0) { $failed = $true }

# The systems with a window need the most time, and nothing of the rest. So they run at the same
# time, in another PowerShell. With visible windows they go alone, because you want to watch.
$log = "$build\tests-systems.txt"
$systems = Start-Process powershell.exe "-NoProfile -File `"$PSScriptRoot\tools\tests-systems.ps1`"" -NoNewWindow -PassThru -RedirectStandardOutput $log
$null = $systems.Handle # without this, PowerShell forgets the exit code
if ($env:VM_TESTS_VISIBLE) { $systems.WaitForExit() }
foreach ($part in 'tests-basic', 'tests-linux') {
    & (Join-Path $PSScriptRoot "tools\$part.ps1")
    if ($LASTEXITCODE -ne 0) { $failed = $true }
}
$systems.WaitForExit()
Get-Content $log | ForEach-Object { Write-Host $_ }
if ($systems.ExitCode -ne 0) { $failed = $true }

if ($failed) { Write-Host 'TESTS FAILED'; exit 1 }
Write-Host 'ALL TESTS PASSED'
exit 0
