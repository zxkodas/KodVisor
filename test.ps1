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
# never end by itself, so it has 10 seconds. "typed" is what the keyboard sends, all at
# once. Also remembers when each line came.
# $printed keeps the lines. If "expectedText" is $null, look at them afterwards.
function Test-Guest($name, $file, $expectedText, $expectedCode, $typed = '') {
    $info = New-Object Diagnostics.ProcessStartInfo "$build\vm.exe", "`"$file`""
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardInput = $true
    $process = [Diagnostics.Process]::Start($info)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $bytes = [Text.Encoding]::ASCII.GetBytes($typed)
    $process.StandardInput.BaseStream.Write($bytes, 0, $bytes.Length)
    $process.StandardInput.BaseStream.Close()
    $script:lineTimes = @{}
    $script:printed = @()
    $lines = @()
    while ($true) {
        $next = $process.StandardOutput.ReadLineAsync()
        if (-not $next.Wait([Math]::Max(0, 10000 - $clock.ElapsedMilliseconds))) {
            $process.Kill()
            Write-Host "FAILED  $name. It was still running after 10 seconds. It printed: $($lines -join "`n")"
            $script:failed = $true
            return
        }
        if ($null -eq $next.Result) { break } # it ended
        $lines += $next.Result
        $script:lineTimes[$next.Result] = $clock.Elapsed.TotalSeconds
    }
    $process.WaitForExit()
    $script:processorTime = $process.TotalProcessorTime.TotalSeconds
    $text = ($lines -join "`n").Trim()
    $script:printed = $lines
    $isRight = $null -eq $expectedText -or $text -eq $expectedText
    if ($isRight -and $process.ExitCode -eq $expectedCode) {
        Write-Host "ok      $name"
    } else {
        Write-Host "FAILED  $name. It ended with code $($process.ExitCode) and printed: $text"
        $script:failed = $true
    }
}

# Checks how much real time passed between two lines of the last guest.
function Test-OneSecond($name, $from, $to) {
    $seconds = $lineTimes[$to] - $lineTimes[$from]
    if ($seconds -gt 0.9 -and $seconds -lt 1.1) {
        Write-Host ('ok      {0}: {1:N3} seconds' -f $name, $seconds)
    } else {
        Write-Host ('FAILED  {0}. 1 second in the guest took {1:N3} real seconds.' -f $name, $seconds)
        $script:failed = $true
    }
}

$sleeping = 'Sleeping for 1 second...'
$working  = 'Working for 1 second...'
$ignoring = 'Ignoring the timer for half a second...'
# "wait" goes first, because PowerShell is slow to read the first lines, and that would
# spoil the times. All the keys come while it waits, so this also checks that none is
# lost while the guest isn't reading.
$hello = "Hello from KodasOS! I run in 64-bit mode.`nType help to see what I can do."
$erase = "`b `b"
$long  = 'x' * 74 # with "echo ", that fills the 79 characters of a line
Test-Guest 'KodasOS obeys' "$build\kodasos.bin" (@(
    $hello, '> wait 1', '> test', $sleeping, $working, $ignoring, 'No tick was lost.',
    "> echo hellp${erase}o  you", 'hello  you',
    "> ab${erase}${erase}echo", '', # one Backspace too many does nothing
    '> ', '> echoes', "I don't know that command. Try help.",
    '> wait', 'Write it like this: wait 3. The maximum is 3600 seconds.',
    '> wait 3601', 'Write it like this: wait 3. The maximum is 3600 seconds.',
    "> echo $long", $long, '> exit', '', '[the guest turned itself off]') -join "`n") 0 (
    "wait 1`rtest`recho hellp`bo  you`rab`b`b`becho`r`rechoes`r`nwait`nwait 3601`recho ${long}yz`rexit`r")
Test-OneSecond 'time while asleep' $sleeping $working
Test-OneSecond 'time while busy' $working $ignoring
# The guest works for 1.5 seconds in total. If our program didn't rest while the
# guest sleeps, it would be more than 2.
if ($processorTime -lt 1.8) {
    Write-Host 'ok      a sleeping guest rests'
} else {
    Write-Host "FAILED  a sleeping guest doesn't rest. The VM used $processorTime seconds of CPU time."
    $failed = $true
}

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

$kernel = Join-Path $PSScriptRoot 'linux\vmlinuz-virt'
if (Test-Path $kernel) {
    # Linux has no disk yet. So the right result for now is that it starts completely,
    # says that, and restarts.
    Test-Guest 'Linux starts and restarts' $kernel $null 0
    $text = $printed -join "`n"
    foreach ($needed in 'Unable to mount root fs', 'is a 16550A', '[the guest restarted]') {
        if (-not $text.Contains($needed)) { Write-Host "FAILED  Linux didn't print: $needed"; $failed = $true }
    }
    foreach ($complaint in 'Unable to calibrate', 'Unable to read current time', 'Marking TSC unstable') {
        if ($text.Contains($complaint)) { Write-Host "FAILED  Linux complains: $complaint"; $failed = $true }
    }
    if ($text -match 'setting system clock to (\S+) UTC') {
        $difference = ([DateTime]::UtcNow - [DateTime]$Matches[1]).TotalSeconds
        if ([Math]::Abs($difference) -lt 10) { Write-Host 'ok      Linux knows the date' }
        else { Write-Host "FAILED  Linux has the wrong date: $($Matches[1])"; $failed = $true }
    } else {
        Write-Host "FAILED  Linux didn't set its date"
        $failed = $true
    }
} else {
    Write-Host 'FAILED  Linux is missing. Run tools\get-linux.ps1 to download it.'
    $failed = $true
}

if ($failed) { Write-Host 'TESTS FAILED'; exit 1 }
Write-Host 'ALL TESTS PASSED'
exit 0
