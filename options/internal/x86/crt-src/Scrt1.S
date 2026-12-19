#include <internal-config.h>
#include "mlibc-asm/helpers.h"

.section .text

.type __stack_chk_fail_local, %function
.weak __stack_chk_fail_local
.cfi_startproc
__stack_chk_fail_local:
	push %ebx
	.cfi_def_cfa_offset 8
	.cfi_rel_offset ebx, 0

	/* Calls through the PIC PLT require %ebx to point to the GOT. */
	call 1f
1:
	.cfi_def_cfa_offset 12
	pop %ebx
	.cfi_def_cfa_offset 8
	addl $_GLOBAL_OFFSET_TABLE_+[.-1b], %ebx

	sub $8, %esp
	.cfi_def_cfa_offset 16
	call __stack_chk_fail@plt
	ud2
.cfi_endproc
.size __stack_chk_fail_local, . - __stack_chk_fail_local

.type main, %function
.type __mlibc_entry, %function

PROC_START(_start)
	.cfi_undefined eip
	xor %ebp, %ebp
	mov %esp, %edi

	and $-16, %esp

	call 1f
1:
	pop %ebx
	addl $_GLOBAL_OFFSET_TABLE_+[.-1b], %ebx

	lea -8(%esp), %esp
#if MLIBC_ENTRY_INVERTED_ORDER
	push %edi
	push main@GOT(%ebx)
#else
	push main@GOT(%ebx)
	push %edi
#endif
	call __mlibc_entry@plt
	ud2
PROC_END(_start)

GNU_STACK_NOTE()
