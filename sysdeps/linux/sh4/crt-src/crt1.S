#include "mlibc-asm/helpers.h"

.section .text
PROC_START(_start)
    .cfi_undefined pr
    mov #0, r14

    mov.l .Lmain, r5

    mov.l .Lentry, r1
    jsr @r1
    mov sp, r4

    .short 0x0000
PROC_END(_start)

    .balign 4
.Lmain: .long main
.Lentry: .long __mlibc_entry

GNU_STACK_NOTE()
