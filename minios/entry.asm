; The first instructions of the mini OS. This is assembly: one line is one CPU
; instruction. C needs a working stack before it can start, so this part can't be C.

EXTERN kernel_main:PROC             ; in kernel.c

.code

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

END
