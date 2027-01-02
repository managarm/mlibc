#include "mlibc-asm/helpers.h"

.section .text
PROC_START(_start)
	.cfi_undefined pr
    mov #0, r14

	mova .Lgot, r0
	mov.l .Lgot, r12
	add r0, r12

	mov.l .Lmain, r0
	mov.l @(r0, r12), r5

	mov.l .Lentry, r1
	bsrf r1
	mov r15, r4
.Lafter_entry:
	.short 0x0000
PROC_END(_start)

	.balign 4
.Lgot:   .long _GLOBAL_OFFSET_TABLE_
.Lmain:  .long main@GOT
.Lentry: .long __mlibc_entry@PLT + (. - .Lafter_entry)

GNU_STACK_NOTE()
