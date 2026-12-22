# Turns KodasOS or setup.rom from an .exe into a plain copy of how its memory should look.
# Normally Windows does this when it starts a program. Our VM has no Windows inside,
# so we do it here, and then the VM only has to copy the file into memory.
# "-Rom" makes a program for the BIOS instead, as setup\entry.asm explains.
param([Parameter(Mandatory)][string]$In, [Parameter(Mandatory)][string]$Out, [switch]$Rom)
$ErrorActionPreference = 'Stop'

# These must match BOOT_GUEST_ADDRESS in vm\boot.h, and AREA_ADDRESS in setup\entry.asm.
$guestAddress = if ($Rom) { 0x20000 } else { 0x100000 }

$exe = [IO.File]::ReadAllBytes($In)
function Read-Number16($at) { [BitConverter]::ToUInt16($exe, $at) }
function Read-Number32($at) { [int][BitConverter]::ToUInt32($exe, $at) }

# An .exe starts with headers that describe the rest. These positions come from
# Microsoft's description of the format, which is called PE.
$header   = Read-Number32 0x3C
$sections = Read-Number16 ($header + 6)
$optional = $header + 24
$entry    = Read-Number32 ($optional + 16)
$address  = if ($Rom) { Read-Number32 ($optional + 28) } else { [BitConverter]::ToUInt64($exe, $optional + 24) }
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

if ($Rom) {
    # The first 4096 bytes are for the header of an .exe, which a ROM doesn't have. Our own header
    # comes after them. The size has to be in pieces of 512 bytes, and SeaBIOS gives ROMs at most
    # 128 KiB, together with the graphics card's. We copy ours to 64 KiB, with room for a stack.
    $bytes = New-Object byte[] ([Math]::Ceiling(($size - 0x1000) / 512) * 512)
    [Array]::Copy($memory, 0x1000, $bytes, 0, $size - 0x1000)
    if ($bytes[0] -ne 0x55 -or $bytes[1] -ne 0xAA) { throw "$In doesn't start with the header of a ROM" }
    if ($bytes.Length -gt 48KB) { throw "$In is too big for a ROM: $($bytes.Length) bytes" }
    $bytes[2] = $bytes.Length / 512
    # The BIOS only takes it if the sum of all bytes ends in 0. So the last byte, which is empty,
    # gets what is missing.
    if ($bytes[-1] -ne 0) { throw "$In has no room for its checksum" }
    $sum = 0
    foreach ($byte in $bytes) { $sum += $byte }
    $bytes[-1] = (256 - $sum % 256) % 256
    [IO.File]::WriteAllBytes($Out, $bytes)
    exit 0
}

# The VM starts at the first byte, but the program's first instruction is somewhere
# else. So the first byte is a jump (E9) to it. Jumps count from the next instruction,
# and this one is 5 bytes long.
$memory[0] = 0xE9
[BitConverter]::GetBytes([int]($entry - 5)).CopyTo($memory, 1)

[IO.File]::WriteAllBytes($Out, $memory)
