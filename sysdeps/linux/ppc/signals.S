#include "mlibc-asm/helpers.h"
#include "syscallnos.h"

.section .text

/* The kernel sets the link register to its own trampoline on 32-bit PowerPC, so
 * these restorers are only used if a kernel honours SA_RESTORER. */

PROC_START_NOCFI(__mlibc_signal_restore)
	li 0, __NR_sigreturn
	sc
	trap
PROC_END_NOCFI(__mlibc_signal_restore)

PROC_START_NOCFI(__mlibc_signal_restore_rt)
	li 0, __NR_rt_sigreturn
	sc
	trap
PROC_END_NOCFI(__mlibc_signal_restore_rt)

GNU_STACK_NOTE()
