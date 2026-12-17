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

# Starts a guest. Afterwards, $guest has everything about it.
function Start-Guest($files) {
    $info = New-Object Diagnostics.ProcessStartInfo "$build\vm.exe", (($files | ForEach-Object { "`"$_`"" }) -join ' ')
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardInput = $true
    $script:guest = @{
        Process = [Diagnostics.Process]::Start($info)
        Clock   = [Diagnostics.Stopwatch]::StartNew()
        Text    = '' # everything it printed
        Seen    = 0  # how much of that Wait-Text already used
        Times   = @{} # when each line came
        Buffer  = New-Object char[] 4096
        Reading = $null
    }
}

# Reads what the guest prints next. Returns $false if it ended, or if it prints nothing
# until the clock says "deadline", in seconds.
function Read-Guest($deadline) {
    if (-not $guest.Reading) {
        $guest.Reading = $guest.Process.StandardOutput.ReadAsync($guest.Buffer, 0, $guest.Buffer.Length)
    }
    $left = [Math]::Max(0, 1000 * ($deadline - $guest.Clock.Elapsed.TotalSeconds))
    if (-not $guest.Reading.Wait([int]$left)) { return $false } # the next call goes on with it
    $count = $guest.Reading.Result
    $guest.Reading = $null
    if ($count -eq 0) { return $false }
    $lineStart = $guest.Text.LastIndexOf("`n") + 1
    $guest.Text += (New-Object string $guest.Buffer, 0, $count).Replace("`r", '')
    $lines = $guest.Text.Substring($lineStart).Split("`n")
    for ($i = 0; $i -lt $lines.Length - 1; $i++) { # the last one isn't complete yet
        $guest.Times[$lines[$i]] = $guest.Clock.Elapsed.TotalSeconds
    }
    return $true
}

# Waits until the guest prints this, after what the last Wait-Text found.
function Wait-Text($text) {
    $deadline = $guest.Clock.Elapsed.TotalSeconds + 10
    while (($at = $guest.Text.IndexOf($text, $guest.Seen)) -lt 0) {
        if (-not (Read-Guest $deadline)) { throw "It didn't print: $text" }
    }
    $guest.Seen = $at + $text.Length
}

function Send-Text($text) {
    $bytes = [Text.Encoding]::ASCII.GetBytes($text)
    $guest.Process.StandardInput.BaseStream.Write($bytes, 0, $bytes.Length)
    $guest.Process.StandardInput.BaseStream.Flush()
}

# Waits for the guest to end. A guest that gets stuck never would, so it has 10 seconds.
function Wait-End($expectedCode) {
    $deadline = $guest.Clock.Elapsed.TotalSeconds + 10
    while (Read-Guest $deadline) { }
    if ($guest.Reading -or -not $guest.Process.WaitForExit(1000)) { throw 'It was still running after 10 seconds' }
    if ($guest.Process.ExitCode -ne $expectedCode) { throw "It ended with code $($guest.Process.ExitCode)" }
}

# Runs some steps with a guest. They throw an error when something is wrong.
function Test-Steps($name, $files, $steps) {
    Start-Guest $files
    try {
        & $steps
        Write-Host "ok      $name"
    } catch {
        if (-not $guest.Process.HasExited) { $guest.Process.Kill() }
        $end = $guest.Text.Substring([Math]::Max(0, $guest.Text.Length - 2000))
        Write-Host "FAILED  $name. $_. It printed: $end"
        $script:failed = $true
    }
}

# Runs a guest and compares everything it printed. "typed" is what the keyboard sends, all
# at once.
function Test-Guest($name, $file, $expectedText, $expectedCode, $typed = '') {
    Test-Steps $name @($file) {
        Send-Text $typed
        $guest.Process.StandardInput.Close()
        Wait-End $expectedCode
        if ($guest.Text.Trim() -ne $expectedText) { throw 'The text is wrong' }
    }
}

# Checks how much real time passed between two lines of the last guest.
function Test-OneSecond($name, $from, $to) {
    $seconds = $guest.Times[$to] - $guest.Times[$from]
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
if ($processorTime -lt 1.8) {
    Write-Host 'ok      a sleeping guest rests'
} else {
    Write-Host "FAILED  a sleeping guest doesn't rest. The VM used $processorTime seconds of CPU time."
    $failed = $true
}

# ud2 is an instruction that always fails. This guest can't handle that, so it crashes.
[IO.File]::WriteAllBytes("$build\crash.bin", [byte[]](0x90, 0x0F, 0x0B)) # nop, ud2
Test-Guest 'crash is explained' "$build\crash.bin" '[the guest crashed near address 0x100001]' 1

# This guest adds a page to its tables, and writes there. The page leads to 0xE0000000, where
# there is no RAM and no device.
[IO.File]::WriteAllBytes("$build\nowhere.bin", [byte[]](
    0x48, 0xB8, 0x83, 0, 0, 0xE0, 0, 0, 0, 0,    # mov rax, 0xE0000083
    0x48, 0x89, 0x04, 0x25, 0x00, 0x41, 0, 0,    # mov [0x4100], rax
    0x89, 0x04, 0x25, 0, 0, 0, 0x04))            # mov [0x4000000], eax
Test-Guest 'address with nothing is explained' "$build\nowhere.bin" '[the guest used address 0xE0000000, where there is no memory. It was at 0x100012]' 1

Test-Guest 'missing file' "$build\missing.bin" "Can't open $build\missing.bin" 2

# 1 byte more than fits: 64 MiB of memory, minus the first 1 MiB.
$big = [IO.File]::Create("$build\big.bin")
$big.SetLength(63MB + 1)
$big.Close()
Test-Guest 'too big file' "$build\big.bin" "$build\big.bin is too big for the guest's memory" 2
Remove-Item "$build\big.bin"

# A BIOS of 256 KiB with our own 16-bit program at its end. It tries to change the "H" of its
# own text, which must not work. Then it prints the text, reads 4 letters from the settings
# device and prints them too. It does all that with instructions that move a whole block.
$tiny = New-Object byte[] 256KB
# Puts bytes at a position in the last 64 KiB.
function Set-Tiny($position, [byte[]]$bytes) { $bytes.CopyTo($tiny, $tiny.Length - 64KB + $position) }
Set-Tiny 0xFFF0 (0xE9, 0x0D, 0xFF) # the CPU starts here: jump to 0xFF00
Set-Tiny 0xFF80 ([Text.Encoding]::ASCII.GetBytes('Hello'))
Set-Tiny 0xFF00 (
    0x2E, 0xC6, 0x06, 0x80, 0xFF, 0x58, # mov byte cs:[0xFF80], 'X'
    0xFC,                               # cld: blocks go upwards
    0xBE, 0x80, 0xFF, 0xB9, 5, 0,       # mov si, 0xFF80; mov cx, 5
    0xBA, 0xF8, 0x03, 0xF3, 0x2E, 0x6E, # mov dx, 0x3F8; rep outsb from cs:si
    0x31, 0xC0, 0xBA, 0x10, 0x05, 0xEF, # xor ax, ax; mov dx, 0x510; out dx, ax
    0x42, 0x31, 0xFF, 0xB9, 4, 0,       # inc dx; xor di, di; mov cx, 4
    0xF3, 0x6C,                         # rep insb to es:di
    0x31, 0xF6, 0xB9, 4, 0,             # xor si, si; mov cx, 4
    0xBA, 0xF8, 0x03, 0xF3, 0x6E,       # mov dx, 0x3F8; rep outsb from ds:si
    0xF4) # hlt
[IO.File]::WriteAllBytes("$build\tiny-bios.bin", $tiny)
Test-Guest 'our own BIOS starts' @('--bios', "$build\tiny-bios.bin") "HelloQEMU`n[the guest turned itself off]" 0
Test-Guest 'a file that is not a BIOS' @('--bios', "$build\crash.bin") "Can't start $build\crash.bin: this isn't a BIOS" 2

# A BIOS that counts in the memory of the RTC, which must survive a restart, and looks at a byte
# of RAM, which must be 0 again. The first time, it restarts with the keyboard chip. The second
# time, it crashes: without a table of functions for interrupts, the CPU can't go on.
$tiny = New-Object byte[] 256KB
Set-Tiny 0xFFF0 (0xE9, 0x0D, 0xFF)
Set-Tiny 0xFF00 (
    0xB0, 0x40, 0xE6, 0x70, 0xE4, 0x71, # mov al, 0x40; out 0x70, al; in al, 0x71
    0x40, 0x88, 0xC4, 0xE6, 0x71,       # inc ax; mov ah, al; out 0x71, al
    0x04, 0x30, 0xBA, 0xF8, 0x03, 0xEE, # add al, '0'; mov dx, 0x3F8; out dx, al
    0xA0, 0x00, 0x50, 0x04, 0x30, 0xEE, # mov al, [0x5000]; add al, '0'; out dx, al
    0xC6, 0x06, 0x00, 0x50, 7,          # mov byte [0x5000], 7
    0x80, 0xFC, 2, 0x72, 3, 0x74, 7,    # cmp ah, 2; jb restart; je crash
    0xF4,                               # hlt
    0xB0, 0xFE, 0xE6, 0x64, 0xEB, 0xFE, # restart: mov al, 0xFE; out 0x64, al; jmp $
    0x2E, 0x0F, 0x01, 0x1E, 0x80, 0xFF, # crash: lidt cs:[0xFF80]. There are only zeros
    0xCC)                               # int3
[IO.File]::WriteAllBytes("$build\tiny-restart.bin", $tiny)
Test-Guest 'a PC restarts' @('--bios', "$build\tiny-restart.bin") (@('10', '[the guest restarts]', '20',
    '[the guest crashed near address 0xFFFFFF30, so the PC restarts]', '30',
    '[the guest turned itself off]') -join "`n") 0

# A BIOS that lets the timer interrupt it 200 times. It always uses a port right after "sti", the
# instruction that turns interrupts on. At that place, the CPU takes none until the next
# instruction is over, and Windows refuses an interrupt that comes too early.
$tiny = New-Object byte[] 256KB
Set-Tiny 0xFFF0 (0xE9, 0x0D, 0xFF)
Set-Tiny 0xFF00 (
    0x31, 0xC0, 0x8E, 0xD0, 0xBC, 0x00, 0x70, # xor ax, ax; mov ss, ax; mov sp, 0x7000
    0xC7, 0x06, 0x20, 0, 0xA0, 0xFF,    # mov word [0x20], 0xFFA0: our function for the timer
    0xC7, 0x06, 0x22, 0, 0, 0xF0,       # mov word [0x22], 0xF000
    0xB0, 0x11, 0xE6, 0x20,             # mov al, 0x11; out 0x20, al: prepare the PIC
    0xB0, 0x08, 0xE6, 0x21, 0xB0, 0x04, 0xE6, 0x21, 0xB0, 0x01, 0xE6, 0x21,
    0xB0, 0xFE, 0xE6, 0x21,             # listen only to the timer
    0xB0, 0x34, 0xE6, 0x43,             # mov al, 0x34; out 0x43, al: prepare the PIT
    0xB0, 0xA9, 0xE6, 0x40, 0xB0, 0x04, 0xE6, 0x40, # 1000 times per second
    0xFA, 0xE4, 0x21,                   # again: cli; in al, 0x21
    0xFB, 0xE6, 0x80,                   # sti; out 0x80, al
    0x80, 0x3E, 0x00, 0x50, 200,        # cmp byte [0x5000], 200
    0x72, 0xF3,                         # jb again
    0xFA, 0xB0, 0x4B, 0xBA, 0xF8, 0x03, 0xEE, # cli; mov al, 'K'; mov dx, 0x3F8; out dx, al
    0xF4)                               # hlt
Set-Tiny 0xFFA0 (
    0x50, 0xFE, 0x06, 0x00, 0x50,       # push ax; inc byte [0x5000]
    0xB0, 0x20, 0xE6, 0x20, 0x58, 0xCF) # mov al, 0x20; out 0x20, al; pop ax; iret
[IO.File]::WriteAllBytes("$build\tiny-timer.bin", $tiny)
Test-Guest 'interrupts right after sti' @('--bios', "$build\tiny-timer.bin") "K`n[the guest turned itself off]" 0

$bios = Join-Path $PSScriptRoot 'pc\bios-256k.bin'
if (Test-Path $bios) {
    Test-Steps 'SeaBIOS starts, and rests' @('--bios', $bios) {
        Wait-Text 'SeaBIOS (version rel-1.17.0'
        Wait-Text 'No bootable device.'
        $before = $guest.Process.TotalProcessorTime.TotalSeconds
        Start-Sleep 2
        $guest.Process.Refresh()
        $used = $guest.Process.TotalProcessorTime.TotalSeconds - $before
        if ($used -gt 0.2) { throw "It doesn't rest: it used $used seconds of CPU in 2 seconds" }
        if ($guest.Process.HasExited) { throw 'It ended' }
        $guest.Process.Kill() # it waits for a disk forever
        $guest.Process.WaitForExit()
    }
    Test-Guest 'a file that is not a graphics card' @('--screen', "$build\crash.bin", '--bios', $bios) `
        "Can't use $build\crash.bin: this isn't the program of a graphics card" 2
    # The same with a screen. This test reads the text from the window.
    & "$build\vm-tests-window.exe" "$build\vm.exe" $bios (Join-Path $PSScriptRoot 'pc\vgabios.bin')
    if ($LASTEXITCODE -ne 0) { $failed = $true }

    Test-Guest 'a disk that is missing' @('--disk', "$build\missing.img", '--bios', $bios) `
        "Can't use $build\missing.img: can't open it" 2
    Test-Guest 'a file that is not a disk' @('--disk', "$build\crash.bin", '--bios', $bios) `
        "Can't use $build\crash.bin: this isn't a disk" 2
    Test-Guest 'a file that is not a floppy disk' @('--floppy', "$build\crash.bin", '--bios', $bios) `
        "Can't use $build\crash.bin: this isn't a floppy disk" 2
} else {
    Write-Host 'FAILED  SeaBIOS is missing. Run tools\get-pc.ps1 to download it.'
    $failed = $true
}

$dosZip = Join-Path $PSScriptRoot 'pc\FD14-LiteUSB.zip'
if ((Test-Path $bios) -and (Test-Path $dosZip)) {
    # Always a clean disk, because the test writes on it. The one in the pc folder is the user's.
    $disk = "$build\tests-dos.img"
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::OpenRead($dosZip)
    try { [IO.Compression.ZipFileExtensions]::ExtractToFile($zip.GetEntry('FD14LITE.img'), $disk, $true) }
    finally { $zip.Dispose() }
    # More than 504 MB, because bigger disks need other numbers for their cylinders and heads.
    $empty = "$build\tests-empty.img"
    if (Test-Path $empty) { Remove-Item $empty }
    Test-Guest 'an empty disk is made' @('--new-disk', $empty, 1000) "$empty is now an empty disk of 1000 MB" 0
    Test-Guest 'a disk is never replaced' @('--new-disk', $empty, 1) "Can't make ${empty}: that file already exists" 2
    & "$build\vm-tests-dos.exe" "$build\vm.exe" $bios (Join-Path $PSScriptRoot 'pc\vgabios.bin') $disk $empty
    if ($LASTEXITCODE -ne 0) { $failed = $true }
    Remove-Item $disk, $empty
} else {
    Write-Host 'FAILED  FreeDOS is missing. Run tools\get-pc.ps1 to download it.'
    $failed = $true
}

$floppy = Join-Path $PSScriptRoot 'pc\kolibri.img'
if ((Test-Path $bios) -and (Test-Path $floppy)) {
    & "$build\vm-tests-kolibri.exe" "$build\vm.exe" $bios (Join-Path $PSScriptRoot 'pc\vgabios.bin') $floppy
    if ($LASTEXITCODE -ne 0) { $failed = $true }
} else {
    Write-Host 'FAILED  KolibriOS is missing. Run tools\get-pc.ps1 to download it.'
    $failed = $true
}

# Plays a web server: waits for one request and answers it. Returns what the guest sent after
# the header of its request.
function Receive-Request($listener, [byte[]]$answer) {
    $accepting = $listener.AcceptTcpClientAsync()
    if (-not $accepting.Wait(10000)) { throw "The guest didn't connect" }
    $client = $accepting.Result
    try {
        $client.ReceiveTimeout = $client.SendTimeout = 10000
        $stream = $client.GetStream()
        $buffer = New-Object byte[] 65536
        $request = New-Object IO.MemoryStream
        $size = -1 # of the whole request. We know it after the header
        while ($size -lt 0 -or $request.Length -lt $size) {
            $count = $stream.Read($buffer, 0, $buffer.Length)
            if ($count -eq 0) { throw 'The guest closed the connection too early' }
            $request.Write($buffer, 0, $count)
            if ($size -ge 0) { continue }
            $text = [Text.Encoding]::ASCII.GetString($request.ToArray())
            $headerSize = $text.IndexOf("`r`n`r`n") + 4
            if ($headerSize -lt 4) { continue }
            $size = $headerSize
            if ($text -match 'Content-Length: (\d+)') { $size += [int]$Matches[1] }
        }
        $header = "HTTP/1.1 200 OK`r`nContent-Length: $($answer.Length)`r`nConnection: close`r`n`r`n"
        $stream.Write([Text.Encoding]::ASCII.GetBytes($header), 0, $header.Length)
        $stream.Write($answer, 0, $answer.Length)
        return , $request.ToArray()[$headerSize..($size - 1)]
    } finally { $client.Close() }
}

function Get-Hash([byte[]]$bytes) {
    $hasher = [Security.Cryptography.SHA256]::Create()
    return -join ($hasher.ComputeHash($bytes) | ForEach-Object { $_.ToString('x2') })
}

$kernel = Join-Path $PSScriptRoot 'linux\vmlinuz-virt'
$initramfs = "$build\initramfs.cpio"
if ((Test-Path $kernel) -and (Test-Path $initramfs)) {
    # Without an initramfs or a disk, Linux starts completely, says that, and restarts.
    Test-Steps 'Linux starts and restarts' @($kernel) {
        Wait-End 0
        foreach ($needed in 'Unable to mount root fs', 'is a 16550A', '[the guest restarted]') {
            if (-not $guest.Text.Contains($needed)) { throw "It didn't print: $needed" }
        }
        foreach ($complaint in 'Unable to calibrate', 'Unable to read current time', 'Marking TSC unstable') {
            if ($guest.Text.Contains($complaint)) { throw "It complains: $complaint" }
        }
    }

    $prompt = 'vm:~# '
    # A web server on this PC, which only this PC can reach. Port 0 means any free one.
    $listener = New-Object Net.Sockets.TcpListener ([Net.IPAddress]::Loopback), 0
    $listener.Start()
    $port = $listener.LocalEndpoint.Port
    Test-Steps 'a Linux shell works' @('--share-port', $port, $kernel, $initramfs) {
        Wait-Text $prompt
        # Each answer starts after a line end. Otherwise we would find it in what we typed.
        Send-Text "echo Hello from `$((60 + 4)) bits`r"
        Wait-Text "`nHello from 64 bits`n"
        Wait-Text $prompt
        Send-Text "ls -d /init /bin/l[s]`r"
        Wait-Text '/bin/ls'
        Wait-Text $prompt
        Send-Text "uname -sm`r"
        Wait-Text "`nLinux x86_64`n"
        Wait-Text $prompt

        Send-Text "date -u +'Today: %Y-%m-%dT%H:%M:%SZ'`r"
        Wait-Text "`nToday: "
        Wait-Text $prompt
        if ($guest.Text -notmatch "`nToday: (\S+)Z`n") { throw "It doesn't say the date" }
        $difference = ([DateTime]::UtcNow - [DateTime]$Matches[1]).TotalSeconds
        if ([Math]::Abs($difference) -gt 5) { throw "It has the wrong date: $($Matches[1])" }

        Send-Text "echo before; sleep 1; echo after`r"
        Wait-Text "`nafter`n"
        Wait-Text $prompt

        # Ctrl+C has to stop "sleep", and also the "echo" after it.
        Send-Text "echo started; sleep 100; echo not stopped`r"
        Wait-Text "`nstarted`n"
        Send-Text ([string][char]3)
        Wait-Text '^C'
        Wait-Text $prompt

        $start = $guest.Clock.Elapsed.TotalSeconds
        Send-Text "neofetch`r"
        Wait-Text 'Alpine Linux'
        Wait-Text 'Memory'
        Wait-Text $prompt
        $seconds = $guest.Clock.Elapsed.TotalSeconds - $start
        if ($seconds -gt 5) { throw "neofetch is too slow: $seconds seconds" }

        # Windows asks for this name to check its own connection, so its address never changes.
        # This needs internet. If Windows can't find it either, the problem isn't ours.
        $name = 'dns.msftncsi.com'
        try { $address = [string]([Net.Dns]::GetHostAddresses($name) | Where-Object AddressFamily -eq InterNetwork) }
        catch { throw "Windows can't find $name. Is there internet?" }
        Send-Text "ip addr show eth0; cat /etc/resolv.conf; ip route`r"
        Wait-Text 'inet 10.0.2.15/24' # from DHCP. Nothing in our files says it
        Wait-Text "`nnameserver 10.0.2.2`n"
        Wait-Text 'default via 10.0.2.2 '
        Wait-Text $prompt
        Send-Text "nslookup $name`r"
        Wait-Text "`nName:`t$name`nAddress: $address`n"
        Wait-Text $prompt
        # Names that don't exist also get an answer, at once.
        Send-Text "nslookup this-does-not-exist.invalid`r"
        Wait-Text 'NXDOMAIN'
        Wait-Text $prompt

        # 10.0.2.2 is our program. The second line sends 1000 packets of almost the longest
        # size, as fast as it can. Nobody has the address 10.0.2.99.
        Send-Text "ping -c 2 10.0.2.2`r"
        Wait-Text '2 packets received, 0% packet loss'
        Wait-Text $prompt
        Send-Text "ping -q -A -c 1000 -s 1400 10.0.2.2`r"
        Wait-Text '1000 packets received, 0% packet loss'
        Wait-Text $prompt
        Send-Text "ping -c 1 -W 1 10.0.2.99`r"
        Wait-Text '100% packet loss'
        Wait-Text $prompt

        # TCP: 20 MB of random bytes to the guest, and then 5 MB of text back. wget sends a file
        # only up to its first 0, so the bytes become text with base64.
        $bytes = New-Object byte[] 20MB
        (New-Object Random 1).NextBytes($bytes)
        $start = $guest.Clock.Elapsed.TotalSeconds
        Send-Text "wget -q -O /tmp/big http://10.0.2.2:$port/ && sha256sum /tmp/big`r"
        $null = Receive-Request $listener $bytes
        Wait-Text "`n$(Get-Hash $bytes)  /tmp/big`n"
        Wait-Text $prompt
        $seconds = $guest.Clock.Elapsed.TotalSeconds - $start
        if ($seconds -gt 5) { throw "TCP is too slow: 20 MB took $seconds seconds" }
        Send-Text "head -c 3750000 /tmp/big | base64 -w 0 > /tmp/part; wget -q -O - --post-file /tmp/part http://10.0.2.2:$port/`r"
        $received = Receive-Request $listener ([Text.Encoding]::ASCII.GetBytes("thanks`n"))
        Wait-Text "`nthanks`n"
        Wait-Text $prompt
        $expected = [Convert]::ToBase64String($bytes, 0, 3750000)
        if ([Text.Encoding]::ASCII.GetString($received) -ne $expected) { throw "The guest sent other bytes: $($received.Length) of them" }
        # The port after it isn't shared. The guest must know at once, without waiting.
        Send-Text "wget -T 5 http://10.0.2.2:$($port + 1)/`r"
        Wait-Text 'Connection refused'
        Wait-Text $prompt
        Send-Text "ssh -V`r"
        Wait-Text "`nOpenSSH_"
        Wait-Text $prompt

        # Nobody types for 2 seconds, so the VM should use almost no CPU.
        $before = $guest.Process.TotalProcessorTime.TotalSeconds
        Start-Sleep 2
        $guest.Process.Refresh()
        $used = $guest.Process.TotalProcessorTime.TotalSeconds - $before
        if ($used -gt 0.2) { throw "It doesn't rest: it used $used seconds of CPU in 2 seconds" }

        Send-Text "poweroff`r"
        Wait-Text '[the guest turned itself off]'
        Wait-End 0
        if ($guest.Text.Contains("`nnot stopped")) { throw "Ctrl+C didn't stop everything" }
    }
    $listener.Stop()
    Test-OneSecond 'time in Linux' 'before' 'after'

    # This guest is only "jump to yourself", so it's busy forever.
    [IO.File]::WriteAllBytes("$build\stuck.bin", [byte[]](0xEB, 0xFE))
    $info = New-Object Diagnostics.ProcessStartInfo "$build\vm-tests-console.exe", "`"$build\vm.exe`" `"$build\stuck.bin`" `"$kernel`" `"$initramfs`""
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true # it gets its own console, which nobody sees
    $info.RedirectStandardOutput = $true
    $process = [Diagnostics.Process]::Start($info)
    Write-Host $process.StandardOutput.ReadToEnd().Trim()
    $process.WaitForExit()
    if ($process.ExitCode -ne 0) { $failed = $true }
} else {
    Write-Host 'FAILED  Linux is missing. Run tools\get-linux.ps1 to download it, and build again.'
    $failed = $true
}

if ($failed) { Write-Host 'TESTS FAILED'; exit 1 }
Write-Host 'ALL TESTS PASSED'
exit 0
