.type _start, %function
.type main, %function
.type __mlibc_entry, %function
.global _start
.cfi_startproc
_start:
    mov #0, r14

    mov.l .Lmain, r5

    mov.l .Lentry, r1
    jsr @r1
    mov sp, r4

    .short 0x0000
.cfi_endproc

    .balign 4
.Lmain: .long main
.Lentry: .long __mlibc_entry

.section .note.GNU-stack,"",%progbits