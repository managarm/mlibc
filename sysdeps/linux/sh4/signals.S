#include <mlibc-asm/helpers.h>

.section .text

PROC_START(__mlibc_signal_restore)
	mov #119, r3
	trapa #31
	.rept 5
	or r0, r0
	.endr
	.short 0x0000
PROC_END(__mlibc_signal_restore)

PROC_START(__mlibc_signal_restore_rt)
	mov.w 1f, r3
	trapa #31
	.rept 5
	or r0, r0
	.endr
	.short 0x0000
1:
	.short 173
PROC_END(__mlibc_signal_restore_rt)

GNU_STACK_NOTE()
