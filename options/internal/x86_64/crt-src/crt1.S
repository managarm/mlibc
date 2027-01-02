#include <internal-config.h>
#include "mlibc-asm/helpers.h"

.section .text
PROC_START(_start)
	.cfi_undefined rip
#if MLIBC_ENTRY_INVERTED_ORDER
	// See generic/entry.cpp
	lea main(%rip), %rdi
	mov %rsp, %rsi
#else
	mov %rsp, %rdi
	lea main(%rip), %rsi
#endif
	call __mlibc_entry
	ud2
PROC_END(_start)

GNU_STACK_NOTE()
