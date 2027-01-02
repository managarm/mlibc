#include "mlibc-asm/helpers.h"

.section .text
/* The child has no valid r30 (the GOT pointer of secure-PLT code), so the call to
 * __mlibc_enter_thread below must not go through a PLT stub. Hidden makes it a direct bl. */
.hidden __mlibc_enter_thread

/* int __mlibc_spawn_thread(int flags, void *stack, void *pid_out, void *child_tid, void *tcb);
 *                               r3          r4            r5              r6              r7
 * clone(flags, stack, parent_tid, tls, child_tid) wants the last two the other way round.
 * PrepareStack left the entry point and its argument on top of the new stack. */

PROC_START(__mlibc_spawn_thread)
	mr 0, 6
	mr 6, 7
	mr 7, 0
	li 0, 120 /* __NR_clone */
	sc
	bns+ 1f
	neg 3, 3
1:
	cmpwi 3, 0
	bnelr+

	/* Child: we are on the new thread's stack, there is no caller to unwind to. */
	.cfi_undefined 65 /* link register */
	lwz 3, 0(1)
	lwz 4, 4(1)
	addi 1, 1, 8
	clrrwi 1, 1, 4
	li 0, 0
	stwu 0, -16(1) /* a null back chain ends stack walks */
	bl __mlibc_enter_thread
	trap
PROC_END(__mlibc_spawn_thread)

GNU_STACK_NOTE()
