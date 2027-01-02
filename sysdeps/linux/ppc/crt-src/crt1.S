#include "mlibc-asm/helpers.h"

.section .text

.type main, %function
.type __mlibc_entry, %function

/* The kernel enters with r1 pointing at argc. */
PROC_START(_start)
	.cfi_undefined 65 /* link register */
	mr 3, 1
	lis 4, main@ha
	addi 4, 4, main@l
	clrrwi 1, 1, 4
	li 0, 0
	stwu 0, -16(1)
	bl __mlibc_entry
	trap
PROC_END(_start)

GNU_STACK_NOTE()
