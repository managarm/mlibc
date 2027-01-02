#include "mlibc-asm/helpers.h"

PROC_START(_start)
	.cfi_undefined pr
	mov #0, r14

	! Resolve these calls without the GOT, which is not yet relocated.
	mov.l .LrelocateSelf, r0
	bsrf r0
	nop
.LafterRelocateSelf:

	mov.l .LinterpreterMain, r0
	bsrf r0
	mov r15, r4
.LafterInterpreterMain:

	jmp @r0
	nop
PROC_END(_start)

	.balign 4
.LrelocateSelf:
	.long relocateSelf - .LafterRelocateSelf
.LinterpreterMain:
	.long interpreterMain - .LafterInterpreterMain

	.hidden abort
PROC_START(abort)
	! SuperH GCC lowers __builtin_trap() to abort()
	.short 0x0000
PROC_END(abort)

GNU_STACK_NOTE()
