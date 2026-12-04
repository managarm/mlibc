#include "mlibc-asm/helpers.h"

.section .text

.hidden __mlibc_do_cancel

.global __mlibc_syscall_begin
.global __mlibc_syscall_end
PROC_START(__mlibc_do_asm_cp_syscall)
    mov r4, r3
    mov r5, r4
    mov r6, r5
    mov r7, r6
    mov.l @sp, r7
    mov.l @(8, sp), r1

    stc gbr, r2
    add #-0x24, r2 // Tcb::cancelBits. See asserts in tcb.hpp.
__mlibc_syscall_begin:
    mov.l @r2, r0
	// tcbCancelEnableBit && tcbCancelTriggerBit
	and #5, r0
	cmp/eq #5, r0
	bt LABEL(cancel)
	mov.l @(4, sp), r0
	trapa #31
__mlibc_syscall_end:
	or r0,r0; or r0,r0; or r0,r0; or r0,r0; or r0,r0
    rts
    nop

LABEL(cancel):
    mov.l .Lcandel_delta, r0
    braf r0
    nop
.Lcancel_return:
    .short 0x0000
PROC_END(__mlibc_do_asm_cp_syscall)

    .balign 4
.Lcandel_delta:
    .long   __mlibc_do_cancel - .Lcancel_return

GNU_STACK_NOTE()
