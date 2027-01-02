#include <internal-config.h>
#include "mlibc-asm/helpers.h"

.extern __mlibc_entry@plt

.section .text
PROC_START(_start)
	.cfi_undefined 1 // $ra
#if MLIBC_ENTRY_INVERTED_ORDER
	move $a1, $sp
	la $a0, main
#else
	move $a0, $sp
	la $a1, main
#endif

	/* Align the stack to 16 bytes since elf doesn't guarantee that.
	andi zero extends the immediate on loongarch64 */
	li.d $t0, -16
	and $sp, $sp, $t0

	bl %plt(__mlibc_entry)
	break 0
PROC_END(_start)

GNU_STACK_NOTE()
