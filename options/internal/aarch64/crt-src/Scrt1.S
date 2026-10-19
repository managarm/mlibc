#include <internal-config.h>
#include "mlibc-asm/helpers.h"

.section .text
PROC_START(_start)
	.cfi_undefined x30
#if MLIBC_ENTRY_INVERTED_ORDER
	mov x1, sp
	adrp x0, :got:main
	ldr x0, [x0, :got_lo12:main]
#else
	mov x0, sp
	adrp x1, :got:main
	ldr x1, [x1, :got_lo12:main]
#endif

	bl __mlibc_entry
	brk #0
PROC_END(_start)

GNU_STACK_NOTE()
