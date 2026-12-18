#include <mlibc-asm/helpers.h>

.hidden __mlibc_enter_thread

    .section .text
PROC_START(__mlibc_spawn_thread)
    // __mlibc_spawn_thread(flags, stack, pid_out, child_tid, tls)
    //                         r4,     r5,     r6,        r7,  @sp
    //           syscall(NR_clone, flags, stack, ptid, ctid, tls)
    //                         r3,    r4,    r5,   r6,  r7,   r0

    mov.l @sp, r0
    mov #120, r3 // NR_clone
    
    trapa #31
    or r0,r0; or r0,r0; or r0,r0; or r0,r0; or r0,r0

    tst r0, r0
    bt 1f

    rts
    nop

1:
	.cfi_undefined pr
	.cfi_undefined r14
    mov.l @r15+, r4	! entry
	mov.l @r15+, r5	! user_arg
    mov.l .Lentry_delta, r0
    bsrf r0
    nop
.Lentry_return:
    .short 0x0000
PROC_END(__mlibc_spawn_thread)

    .balign 4
.Lentry_delta:
    .long   __mlibc_enter_thread - .Lentry_return

GNU_STACK_NOTE()
