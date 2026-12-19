#include "mlibc-asm/helpers.h"

/* sc_word_t __mlibc_do_asm_cp_syscall(int sc, a1, a2, a3, a4, a5, a6)
 *                                       r3    r4  r5  r6  r7  r8  r9
 * The kernel wants the number in r0 and the arguments in r3-r8. */

.section .text
/* Reached with whatever r30 the C++ caller had, so it must be a direct branch: a PLT stub
 * would read its slot relative to r30 (the GOT pointer) and jump through a bad address. */
.hidden __mlibc_do_cancel
.global __mlibc_syscall_begin
.global __mlibc_syscall_end
PROC_START(__mlibc_do_asm_cp_syscall)
	/* cancelBits is at r2 - 0x702C (r2 is 0x7000 past the end of the TCB). */
	lwz 10, -0x702C(2)
	mr 0, 3
	mr 3, 4
	mr 4, 5
	mr 5, 6
	mr 6, 7
	mr 7, 8
	mr 8, 9
__mlibc_syscall_begin:
	/* tcbCancelEnableBit && tcbCancelTriggerBit */
	andi. 11, 10, 5
	cmpwi 11, 5
	beq LABEL(cancel)
	sc
__mlibc_syscall_end:
	bnslr+
	neg 3, 3
	blr

LABEL(cancel):
	b __mlibc_do_cancel
	trap
PROC_END(__mlibc_do_asm_cp_syscall)

GNU_STACK_NOTE()
