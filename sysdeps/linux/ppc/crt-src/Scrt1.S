#include "mlibc-asm/helpers.h"

.section .text

.type main, %function
.type __mlibc_entry, %function

PROC_START(_start)
	.cfi_undefined 65 /* link register */
	mr 3, 1
	clrrwi 1, 1, 4
	li 0, 0
	stwu 0, -16(1)
	/* r30 = _GLOBAL_OFFSET_TABLE_. A PLT call without an addend expects exactly that;
	 * the +32768 form would mean r30 = .got2 + 0x8000 instead. */
	bcl 20, 31, 2f
1:	.long _GLOBAL_OFFSET_TABLE_ - 1b
2:	mflr 30
	lwz 0, 0(30)
	add 30, 0, 30
	lwz 4, main@got(30)
	bl __mlibc_entry@plt
	trap
PROC_END(_start)

GNU_STACK_NOTE()
