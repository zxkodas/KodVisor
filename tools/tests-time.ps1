# KodasOS, and how well it keeps time. test.ps1 starts it alone, before all the others: when they
# need the CPU too, the times are wrong. It can also run alone.
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot
$build = Join-Path $root 'build'
$failed = $false
. (Join-Path $PSScriptRoot 'test-tools.ps1')

$sleeping = 'Sleeping for 1 second...'
$working  = 'Working for 1 second...'
$ignoring = 'Ignoring the timer for half a second...'
# "wait" goes first, because PowerShell is slow to read the first lines, and that would
# spoil the times. All the keys come while it waits, so this also checks that none is
# lost while the guest isn't reading.
$hello = "Hello from KodasOS! I run in 64-bit mode.`nType help to see what I can do."
$erase = "`b `b"
$long  = 'x' * 74 # with "echo ", that fills the 79 characters of a line
$up     = [char]27 + '[A'
$delete = [char]27 + '[3~'
Test-Guest 'KodasOS obeys' "$build\kodasos.bin" (@(
    $hello, '> wait 1', '> test', $sleeping, $working, $ignoring, 'No tick was lost.',
    "> echo hellp${erase}o  you", 'hello  you',
    '> arrows', "I don't know that command. Try help.", # without codes for the special keys
    "> ab${erase}${erase}echo", '', # one Backspace too many does nothing
    '> ', '> echoes', "I don't know that command. Try help.",
    '> wait', 'Write it like this: wait 3. The maximum is 3600 seconds.',
    '> wait 3601', 'Write it like this: wait 3. The maximum is 3600 seconds.',
    "> echo $long", $long, '> exit', '', '[the guest turned itself off]') -join "`n") 0 (
    "wait 1`rtest`recho hellp`bo  you`rarr${up}ow${delete}s`rab`b`b`becho`r`rechoes`r`nwait`nwait 3601`recho ${long}yz`rexit`r")
Test-OneSecond 'time while asleep' $sleeping $working
Test-OneSecond 'time while busy' $working $ignoring
# The guest works for 1.5 seconds in total. If our program didn't rest while the
# guest sleeps, it would be more than 2.
$processorTime = $guest.Process.TotalProcessorTime.TotalSeconds
Write-Result 'a sleeping guest rests' ($processorTime -lt 1.8) "The VM used $processorTime seconds of CPU time."

if ($failed) { exit 1 }
exit 0
