#include <internal-config.h>
#include "mlibc-asm/helpers.h"

.section .text
PROC_START(_start)
	.cfi_undefined x30
#if MLIBC_ENTRY_INVERTED_ORDER
	mov x1, sp
	adrp x0, main
	add x0, x0, :lo12:main
#else
	mov x0, sp
	adrp x1, main
	add x1, x1, :lo12:main
#endif
	bl __mlibc_entry
	brk #0
PROC_END(_start)

GNU_STACK_NOTE()
