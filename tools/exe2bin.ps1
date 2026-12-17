# Turns the mini OS from an .exe into a plain copy of how its memory should look.
# Normally Windows does this when it starts a program. Our VM has no Windows inside,
# so we do it here, and then the VM only has to copy the file into memory.
param([Parameter(Mandatory)][string]$In, [Parameter(Mandatory)][string]$Out)
$ErrorActionPreference = 'Stop'

$guestAddress = 0x100000 # must match BOOT_GUEST_ADDRESS in vm\boot.h

$exe = [IO.File]::ReadAllBytes($In)
function Read-Number16($at) { [BitConverter]::ToUInt16($exe, $at) }
function Read-Number32($at) { [int][BitConverter]::ToUInt32($exe, $at) }

# An .exe starts with headers that describe the rest. These positions come from
# Microsoft's description of the format, which is called PE.
$header   = Read-Number32 0x3C
$sections = Read-Number16 ($header + 6)
$optional = $header + 24
$entry    = Read-Number32 ($optional + 16)
$address  = [BitConverter]::ToUInt64($exe, $optional + 24)
$size     = Read-Number32 ($optional + 56)
if ($address -ne $guestAddress) { throw "$In was linked for another address" }

# A section is a piece of the program, such as its code or its data.
$memory = New-Object byte[] $size
$table = $optional + (Read-Number16 ($header + 20))
for ($i = 0; $i -lt $sections; $i++) {
    $section  = $table + $i * 40
    $used     = Read-Number32 ($section + 8)
    $to       = Read-Number32 ($section + 12)
    $stored   = Read-Number32 ($section + 16)
    $from     = Read-Number32 ($section + 20)
    [Array]::Copy($exe, $from, $memory, $to, [Math]::Min($used, $stored))
}

# The VM starts at the first byte, but the program's first instruction is somewhere
# else. So the first byte is a jump (E9) to it. Jumps count from the next instruction,
# and this one is 5 bytes long.
$memory[0] = 0xE9
[BitConverter]::GetBytes([int]($entry - 5)).CopyTo($memory, 1)

[IO.File]::WriteAllBytes($Out, $memory)
