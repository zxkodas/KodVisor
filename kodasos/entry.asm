; The parts of KodasOS that can't be C. This is assembly: one line is one CPU
; instruction.

EXTERN kernel_main:PROC             ; in kernel.c
EXTERN timer_tick:PROC              ; in time.c
EXTERN key_arrived:PROC             ; in terminal.c

.code

; The first instructions. C needs a working stack before it can start.
start PROC
    and  rsp, -16                   ; C expects the stack address to be a multiple of 16,
    sub  rsp, 32                    ; with 32 free bytes for the function it calls
    call kernel_main

    ; kernel_main returned, so there is nothing left to do: turn off.
off:
    cli                             ; ignore devices from now on,
    hlt                             ; and sleep. Nothing can wake us
    jmp  off
start ENDP

; The CPU jumps here when a device interrupts. It can happen between any two
; instructions, and the interrupted code doesn't know about it. So every register
; must end as it began. The CPU itself only saves the ones it needs to come back.
; C functions restore some registers, but may change these ones. xmm0 to xmm5 are
; the SSE registers, for fast math. C also uses them to copy memory.
;
; This is a macro: a text that the assembler pastes wherever we write INTERRUPT.
INTERRUPT MACRO name, c_function
name PROC
    push rax
    push rcx
    push rdx
    push r8
    push r9
    push r10
    push r11
    sub  rsp, 128                   ; 32 bytes for c_function, and 6 registers of 16
    movaps [rsp + 32], xmm0
    movaps [rsp + 48], xmm1
    movaps [rsp + 64], xmm2
    movaps [rsp + 80], xmm3
    movaps [rsp + 96], xmm4
    movaps [rsp + 112], xmm5
    cld                             ; C expects memory to be copied forwards
    call c_function
    movaps xmm5, [rsp + 112]
    movaps xmm4, [rsp + 96]
    movaps xmm3, [rsp + 80]
    movaps xmm2, [rsp + 64]
    movaps xmm1, [rsp + 48]
    movaps xmm0, [rsp + 32]
    add  rsp, 128
    pop  r11
    pop  r10
    pop  r9
    pop  r8
    pop  rdx
    pop  rcx
    pop  rax
    iretq                           ; go back to the interrupted code
name ENDP
ENDM

INTERRUPT timer_interrupt, timer_tick
INTERRUPT key_interrupt, key_arrived

; Enables interrupts and sleeps until one comes. After sti, the CPU waits for one more
; instruction before it accepts an interrupt. So none can come before hlt, when it
; would be too early to wake us.
sleep_until_interrupt PROC
    sti
    hlt
    ret
sleep_until_interrupt ENDP

END
