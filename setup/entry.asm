; The start of setup.rom, and the only part that isn't C. This is assembly: one line is one CPU
; instruction.
;
; A BIOS works in "real mode", the mode of the first PC, with 16-bit numbers. SeaBIOS calls us in
; that mode. But C for our compiler needs "protected mode", with 32-bit numbers. So this file
; switches to it, calls setup_start, and switches back. The functions of the BIOS, such as "is
; there a key?", only work in real mode, so bios_call switches back for a moment, too.
;
; In real mode, an address has two parts: segment * 16 + offset. In protected mode, the first part
; is instead a position in a table, the GDT, which says where that piece of memory starts.
;
; ml.exe can't give 16-bit addresses to the linker. But it can subtract two places in this file,
; so all of them are written as "place - rom_start".

.686p
.model flat

setup_start PROTO C                 ; in main.c

; We copy ourselves to normal memory, because C code has to know its address beforehand, and
; SeaBIOS chooses another one for ROMs. Nobody uses these 64 KiB while the BIOS starts.
; build.ps1 links for this address: 20000h, and then 1000h that Windows wants for a header.
AREA          EQU 2000h             ; the segment of address 20000h. Our stack is at its end
AREA_ADDRESS  EQU 20000h
CODE_ADDRESS  EQU 21000h
CODE_SEGMENT  EQU 2100h
STACK_END     EQU 0FFF0h

; The positions in our GDT, in bytes.
CODE_32       EQU 8
DATA_32       EQU 16
CODE_16       EQU 24
DATA_16       EQU 32

; The linker sorts the parts by what comes after the $, so this one is at the start of the file.
first SEGMENT PARA PUBLIC USE16 'CODE' ALIAS(".text$a")
ASSUME cs:first, ds:nothing, es:nothing, ss:nothing

; The header by which a BIOS knows a program: these two bytes, and its size.
rom_start:
    dw  0AA55h
    db  0                           ; in pieces of 512 bytes. exe2bin.ps1 writes it
    jmp entry                       ; the BIOS always calls position 3
    ORG 18h
    dw  0                           ; for PCI cards. We aren't one
    dw  pnp - rom_start

; SeaBIOS only calls a program early, before it looks for a system to start, if it has this
; second header, "Plug and Play". Almost all of it can be 0.
    ORG 20h
pnp:
    db  '$PnP', 1, 2                ; version 1, and a size of 2 * 16 bytes
    db  3 DUP (0), 0CBh             ; the last one makes the sum of these 32 bytes 0
    db  22 DUP (0)

entry:
    pushfd
    pushad                          ; all the normal registers
    push ds
    push es
    push fs
    push gs
    cld                             ; copy forwards
    push cs
    pop  ds
    xor  si, si
    mov  ax, CODE_SEGMENT
    mov  es, ax
    xor  di, di
    movzx cx, BYTE PTR ds:[2]
    shl  cx, 8                      ; the size in words, of 2 bytes each
    rep  movsw
    ; The copy does the work, so this one can go. With size 0, SeaBIOS gives its memory back.
    mov  DWORD PTR ds:[0], 0
    db   9Ah                        ; call the copy: offset and segment
    dw   copied - rom_start, CODE_SEGMENT
    pop  gs
    pop  fs
    pop  es
    pop  ds
    popad
    popfd
    xor  ax, ax                     ; "we have nothing that can start a system"
    retf

copied:
    mov  ax, cs
    mov  ds, ax
    mov  WORD PTR ds:[old_stack_segment - rom_start], ss
    mov  DWORD PTR ds:[old_stack - rom_start], esp
    sgdt FWORD PTR ds:[old_gdt - rom_start]
    cli                             ; our stack and our mode have no place for interrupts
    mov  ax, AREA
    mov  ss, ax
    mov  esp, STACK_END

; From real mode to protected mode. The stack is the same memory, but its address isn't.
to_protected:
    db   66h                        ; use all 32 bits of the table's address
    lgdt FWORD PTR ds:[gdt_pointer - rom_start]
    mov  eax, cr0
    or   al, 1                      ; this bit is the switch
    mov  cr0, eax
    db   66h, 0EAh                  ; a jump with a 32-bit address, into 32-bit code
    dd   OFFSET FLAT:in_protected
    dw   CODE_32

; From protected mode to real mode: first to 16-bit code, and then the switch. The CPU remembers
; the size of each segment, so they need 16-bit ones before it.
to_real:
    mov  ax, DATA_16
    mov  ds, ax
    mov  es, ax
    mov  fs, ax
    mov  gs, ax
    mov  ss, ax
    mov  eax, cr0
    and  al, 0FEh
    mov  cr0, eax
    db   0EAh
    dw   in_real - rom_start, CODE_SEGMENT
in_real:
    mov  ax, AREA
    mov  ss, ax
    mov  ax, cs
    mov  ds, ax
    cmp  BYTE PTR ds:[number - rom_start], 0
    je   finished

    ; Call the BIOS, with the registers that C wants.
    mov  es, WORD PTR ds:[registers_es - rom_start]
    mov  ax, WORD PTR ds:[registers_ax - rom_start]
    mov  bx, WORD PTR ds:[registers_bx - rom_start]
    mov  cx, WORD PTR ds:[registers_cx - rom_start]
    mov  dx, WORD PTR ds:[registers_dx - rom_start]
    mov  di, WORD PTR ds:[registers_di - rom_start]
    sti
    db   0CDh                       ; "int": call a function of the BIOS. bios_call writes
number:                             ; its number here, into the instruction itself
    db   0
    cli
    mov  WORD PTR cs:[registers_ax - rom_start], ax
    pushf
    pop  ax
    mov  WORD PTR cs:[registers_flags - rom_start], ax
    mov  ax, cs
    mov  ds, ax
    mov  WORD PTR ds:[registers_bx - rom_start], bx
    mov  WORD PTR ds:[registers_cx - rom_start], cx
    mov  WORD PTR ds:[registers_dx - rom_start], dx
    mov  WORD PTR ds:[registers_di - rom_start], di
    mov  WORD PTR ds:[registers_bp - rom_start], bp
    mov  WORD PTR ds:[registers_es - rom_start], es
    jmp  to_protected

; C is done. Give everything back as it was.
finished:
    db   66h
    lgdt FWORD PTR ds:[old_gdt - rom_start]
    mov  ss, WORD PTR ds:[old_stack_segment - rom_start]
    mov  esp, DWORD PTR ds:[old_stack - rom_start]
    retf

    ALIGN 8
gdt:
    dq  0                           ; the CPU wants the first one empty
    dq  000CF9A000000FFFFh          ; 32-bit code: all the memory, from 0
    dq  000CF92000000FFFFh          ; 32-bit data: the same
    dq  000009A021000FFFFh          ; 16-bit code: 64 KiB from CODE_ADDRESS
    dq  0000092000000FFFFh          ; 16-bit data: 64 KiB from 0
gdt_pointer:
    dw  gdt_pointer - gdt - 1
    dd  CODE_ADDRESS + (gdt - rom_start)
old_gdt             dw 3 DUP (0)
    ALIGN 4
old_stack           dd 0
old_stack_segment   dw 0

; "bios_registers" in bios.h, in the same order.
PUBLIC _bios_registers
_bios_registers LABEL WORD
registers_ax        dw 0
registers_bx        dw 0
registers_cx        dw 0
registers_dx        dw 0
registers_di        dw 0
registers_bp        dw 0
registers_es        dw 0
registers_flags     dw 0
first ENDS

.code                               ; from here on, 32-bit code

in_protected:
    mov  ax, DATA_32
    mov  ds, ax
    mov  es, ax
    mov  fs, ax
    mov  gs, ax
    mov  ss, ax
    add  esp, AREA_ADDRESS
    cmp  BYTE PTR ds:[CODE_ADDRESS + (number - rom_start)], 0
    jne  bios_answered
    cld
    call setup_start
    mov  BYTE PTR ds:[CODE_ADDRESS + (number - rom_start)], 0
leave_protected:
    sub  esp, AREA_ADDRESS
    db   0EAh
    dd   to_real - rom_start
    dw   CODE_16

; void bios_call(int number). C needs these four registers back as they were.
PUBLIC _bios_call
_bios_call:
    push ebx
    push esi
    push edi
    push ebp
    mov  eax, [esp + 20]
    mov  BYTE PTR ds:[CODE_ADDRESS + (number - rom_start)], al
    jmp  leave_protected
bios_answered:
    cld
    pop  ebp
    pop  edi
    pop  esi
    pop  ebx
    ret
END
