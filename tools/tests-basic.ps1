# The small guests: tiny ones of a few bytes, our own BIOSes, and SeaBIOS in the terminal.
# test.ps1 starts it, after the build. It can also run alone.
$ErrorActionPreference = 'Stop'
$root  = Split-Path $PSScriptRoot
$build = Join-Path $root 'build'
$failed = $false
. (Join-Path $PSScriptRoot 'test-tools.ps1')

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
New-Bios "$build\tiny-bios.bin" @{
    0xFF80 = ([Text.Encoding]::ASCII.GetBytes('Hello'))
    0xFF00 = (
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
}
Test-Guest 'our own BIOS starts' @('--bios', "$build\tiny-bios.bin") "HelloQEMU`n[the guest turned itself off]" 0
Test-Guest 'a file that is not a BIOS' @('--bios', "$build\crash.bin") "Can't start $build\crash.bin: this isn't a BIOS" 2

# A BIOS that counts in the memory of the RTC, which must survive a restart, and looks at a byte
# of RAM, which must be 0 again. The first time, it restarts with the keyboard chip. The second
# time, it crashes: without a table of functions for interrupts, the CPU can't go on.
New-Bios "$build\tiny-restart.bin" @{
    0xFF00 = (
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
}
Test-Guest 'a PC restarts' @('--bios', "$build\tiny-restart.bin") (@('10', '[the guest restarts]', '20',
    '[the guest crashed near address 0xFFFFFF30, so the PC restarts]', '30',
    '[the guest turned itself off]') -join "`n") 0

# A BIOS that lets the timer interrupt it 200 times. It always uses a port right after "sti", the
# instruction that turns interrupts on. At that place, the CPU takes none until the next
# instruction is over, and Windows refuses an interrupt that comes too early.
New-Bios "$build\tiny-timer.bin" @{
    0xFF00 = (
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
    0xFFA0 = (
        0x50, 0xFE, 0x06, 0x00, 0x50,       # push ax; inc byte [0x5000]
        0xB0, 0x20, 0xE6, 0x20, 0x58, 0xCF) # mov al, 0x20; out 0x20, al; pop ax; iret
}
Test-Guest 'interrupts right after sti' @('--bios', "$build\tiny-timer.bin") "K`n[the guest turned itself off]" 0

# A BIOS that asks the CPU what it can do. "Machine check" must not be there: Windows XP would use
# it, and the hypervisor refuses that. It prints K if both of its bits are off. Then it writes and
# reads CPU register 0x17, which the hypervisor doesn't know. That must give 0, and not crash.
New-Bios "$build\tiny-cpuid.bin" @{
    0xFF00 = (
        0x66, 0xB8, 1, 0, 0, 0, 0x0F, 0xA2, # mov eax, 1; cpuid
        0xF7, 0xC2, 0x80, 0x40,             # test dx, 0x4080
        0xB0, 0x4B, 0x74, 2, 0xB0, 0x58,    # mov al, 'K'; jz print; mov al, 'X'
        0xBA, 0xF8, 0x03, 0xEE,             # print: mov dx, 0x3F8; out dx, al
        0x66, 0xB9, 0x17, 0, 0, 0,          # mov ecx, 0x17
        0x0F, 0x30, 0x0F, 0x32,             # wrmsr; rdmsr
        0x09, 0xD0,                         # or ax, dx
        0xB0, 0x30, 0x74, 2, 0xB0, 0x58,    # mov al, '0'; jz print; mov al, 'X'
        0xBA, 0xF8, 0x03, 0xEE, 0xF4)       # print: mov dx, 0x3F8; out dx, al; hlt
}
Test-Guest 'questions about the CPU' @('--bios', "$build\tiny-cpuid.bin") "K0`n[the guest turned itself off]" 0

# A BIOS that turns the PC off with the power chip. First it gives the chip its ports, in the PCI
# table. If the PC were still on after the order, it would print an X.
New-Bios "$build\tiny-power.bin" @{
    0xFF00 = (
        0x66, 0xB8, 0x40, 0x0B, 0, 0x80,    # mov eax, 0x80000B40: slot 1, function 3, position 0x40
        0xBA, 0xF8, 0x0C, 0x66, 0xEF,       # mov dx, 0xCF8; out dx, eax
        0x66, 0xB8, 0x01, 0x06, 0, 0,       # mov eax, 0x601: the ports start at 0x600
        0xB2, 0xFC, 0x66, 0xEF,             # mov dl, 0xFC; out dx, eax
        0x66, 0xB8, 0x80, 0x0B, 0, 0x80,    # mov eax, 0x80000B80: position 0x80
        0xB2, 0xF8, 0x66, 0xEF,             # mov dl, 0xF8; out dx, eax
        0xB0, 1, 0xB2, 0xFC, 0xEE,          # mov al, 1; mov dl, 0xFC; out dx, al: turn them on
        0xBA, 0xF8, 0x03, 0xB0, 0x4B, 0xEE, # mov dx, 0x3F8; mov al, 'K'; out dx, al
        0xB8, 0, 0x20, 0xBA, 0x04, 0x06, 0xEF, # mov ax, 0x2000; mov dx, 0x604; out dx, ax: off
        0xBA, 0xF8, 0x03, 0xB0, 0x58, 0xEE, # mov dx, 0x3F8; mov al, 'X'; out dx, al
        0xF4)                               # hlt
}
Test-Guest 'the power chip turns the PC off' @('--bios', "$build\tiny-power.bin") "K`n[the guest turned itself off]" 0

$bios = Join-Path $root 'pc\bios-256k.bin'
$vgabios = Join-Path $root 'pc\vgabios-stdvga.bin'
if (Test-Path $bios) {
    Test-Steps 'SeaBIOS starts, and rests' @('--bios', $bios) {
        Wait-Text 'SeaBIOS (version rel-1.17.0'
        Wait-Text 'No bootable device.'
        Test-Rest
        if ($guest.Process.HasExited) { throw 'It ended' }
        $guest.Process.Kill() # it waits for a disk forever
        $guest.Process.WaitForExit()
    }
    Test-Steps 'a PC with 2048 MB of memory' @('--memory', '2048', '--bios', $bios) {
        Wait-Text 'No bootable device.'
        $guest.Process.Kill()
        $guest.Process.WaitForExit()
    }
    Test-Guest 'a file that is not a graphics card' @('--screen', "$build\crash.bin", '--bios', $bios) `
        "Can't use $build\crash.bin: this isn't the program of a graphics card" 2
    New-BootCd "$build\boot.iso" 'Hello from the CD'
    Test-Guest 'a disk that is missing' @('--disk', "$build\missing.img", '--bios', $bios) `
        "Can't use $build\missing.img: can't open it" 2
    Test-Guest 'a file that is not a disk' @('--disk', "$build\crash.bin", '--bios', $bios) `
        "Can't use $build\crash.bin: this isn't a disk" 2
    Test-Guest 'a file that is not a CD' @('--cd', "$build\crash.bin", '--bios', $bios) `
        "Can't use $build\crash.bin: this isn't a CD image" 2
    # SeaBIOS finds the CD drive, reads its catalog and starts the program on it. With a hard
    # disk that is empty, the BIOS finds nothing to start there and goes on to the CD.
    Test-Steps 'a CD starts' @('--cd', "$build\boot.iso", '--bios', $bios) {
        Wait-Text 'Hello from the CD'
        Wait-End 0
    }
    $empty = "$build\tests-cd-empty.img"
    if (Test-Path $empty) { Remove-Item $empty }
    & "$build\vm.exe" --new-disk $empty 10 | Out-Null
    Test-Steps 'a CD starts after an empty disk' @('--disk', $empty, '--cd', "$build\boot.iso", '--bios', $bios) {
        Wait-Text 'Hello from the CD'
        Wait-End 0
    }
    Remove-Item $empty, "$build\boot.iso"
    Test-Guest 'a file that is not a floppy disk' @('--floppy', "$build\crash.bin", '--bios', $bios) `
        "Can't use $build\crash.bin: this isn't a floppy disk" 2
} else {
    Write-Result 'SeaBIOS' $false 'It is missing. Run tools\get-pc.ps1 to download it.'
}

if ($failed) { exit 1 }
exit 0
