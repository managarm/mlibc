#include <internal-config.h>
#include "mlibc-asm/helpers.h"

.section .text

.type main, %function
.type __mlibc_entry, %function

PROC_START(_start)
	.cfi_undefined 24 /* return address */
	suba.l %fp, %fp
	move.l %sp, %d0
	lea _GLOBAL_OFFSET_TABLE_@GOTPC (%pc), %a5
#if MLIBC_ENTRY_INVERTED_ORDER
	move.l %d0, -(%sp)
	move.l main@GOT(%a5), -(%sp)
#else
	move.l main@GOT(%a5), -(%sp)
	move.l %d0, -(%sp)
#endif
	jbsr __mlibc_entry@PLTPC
PROC_END(_start)

GNU_STACK_NOTE()
