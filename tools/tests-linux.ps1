# Linux, its network, and the keys in a console.
# test.ps1 starts it, after the build. It can also run alone.
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot
$build = Join-Path $root 'build'
$failed = $false
. (Join-Path $PSScriptRoot 'test-tools.ps1')

$kernel = Join-Path $root 'linux\vmlinuz-virt'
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

        Test-Rest

        Send-Text "poweroff`r"
        Wait-Text '[the guest turned itself off]'
        Wait-End 0
        if ($guest.Text.Contains("`nnot stopped")) { throw "Ctrl+C didn't stop everything" }
    }
    $listener.Stop()
    Test-OneSecond 'time in Linux' 'before' 'after'

    # This guest is only "jump to yourself", so it's busy forever.
    [IO.File]::WriteAllBytes("$build\stuck.bin", [byte[]](0xEB, 0xFE))
    $info = New-Object Diagnostics.ProcessStartInfo "$build\vm-tests-console.exe", "`"$build\vm.exe`" `"$build\stuck.bin`" `"$kernel`" `"$initramfs`" `"$build\kodasos.bin`""
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true # it gets its own console, which nobody sees
    $info.RedirectStandardOutput = $true
    $process = [Diagnostics.Process]::Start($info)
    Write-Host $process.StandardOutput.ReadToEnd().Trim()
    $process.WaitForExit()
    if ($process.ExitCode -ne 0) { $failed = $true }
} else {
    Write-Result 'Linux' $false 'It is missing. Run tools\get-linux.ps1 to download it, and build again.'
}

if ($failed) { exit 1 }
exit 0
