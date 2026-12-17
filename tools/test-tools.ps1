# The tools of test.ps1: they run guests and say what went well. It loads them into itself, so
# $build and $failed are the ones of test.ps1.

function Write-Result($name, $passed, $problem) {
    if ($passed) { Write-Host "ok      $name"; return }
    Write-Host "FAILED  $name. $problem"
    $script:failed = $true
}

# Runs one of our test programs. It prints its own results.
function Invoke-TestProgram($name) {
    & "$build\$name.exe" @args
    if ($LASTEXITCODE -ne 0) { $script:failed = $true }
}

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
    Write-Result ('{0}: {1:N3} seconds' -f $name, $seconds) ($seconds -gt 0.9 -and $seconds -lt 1.1) 'It should be 1'
}

# Nobody types for 2 seconds, so the VM should use almost no CPU. For the steps of Test-Steps.
function Test-Rest {
    $before = $guest.Process.TotalProcessorTime.TotalSeconds
    Start-Sleep 2
    $guest.Process.Refresh()
    $used = $guest.Process.TotalProcessorTime.TotalSeconds - $before
    if ($used -gt 0.2) { throw "It doesn't rest: it used $used seconds of CPU in 2 seconds" }
}

# Makes a BIOS of 256 KiB. "parts" are positions in its last 64 KiB, and the bytes there.
function New-Bios($path, $parts) {
    $bios = New-Object byte[] 256KB
    $start = $bios.Length - 64KB
    ([byte[]](0xE9, 0x0D, 0xFF)).CopyTo($bios, $start + 0xFFF0) # the CPU starts here: jump to 0xFF00
    foreach ($position in $parts.Keys) { ([byte[]]$parts[$position]).CopyTo($bios, $start + $position) }
    [IO.File]::WriteAllBytes($path, $bios)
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
