#include "mlibc-asm/helpers.h"
#include "mlibc-asm/jmp_buf.h"

.section .text
.hidden __setjmp
PROC_START(__setjmp)
    mov.l r8, @(0, r4)
    mov.l r9, @(4, r4)
    mov.l r10, @(8, r4)
    mov.l r11, @(12, r4)
    mov.l r12, @(16, r4)
    mov.l r13, @(20, r4)
    mov.l r14, @(24, r4)
    mov.l r15, @(28, r4)
    sts pr, r0
    mov.l r0, @(32, r4)
    stc gbr, r0
    mov.l r0, @(36, r4)

#ifdef __SH_FPU_ANY__
    sts fpscr, r0
    mov.l r0, @(40, r4)
    mov r4, r1
    add #60, r1
    fmov.s fr15, @-r1
    fmov.s fr14, @-r1
    fmov.s fr13, @-r1
    fmov.s fr12, @-r1
#endif

    tst r5, r5
    bf 1f

    mov.l r5, @(JMP_BUF_SAVESIGS_OFFSET, r4)
    rts
    mov #0, r0
1:
	mov.l .Lsigsetjmp_delta, r0
	braf r0
	nop
.Lsigsetjmp_base:
PROC_END(__setjmp)

.global setjmp
.type setjmp, "function"
.global _setjmp
.type _setjmp, "function"
setjmp:
_setjmp:
	bra __setjmp
	mov #0, r5

.global sigsetjmp
.type sigsetjmp, "function"
sigsetjmp:
    bra __setjmp
    nop

.global longjmp
.type longjmp, "function"
.global _longjmp
.type _longjmp, "function"
longjmp:
_longjmp:
    mov.l @(0, r4), r8
    mov.l @(4, r4), r9
    mov.l @(8, r4), r10
    mov.l @(12, r4), r11
    mov.l @(16, r4), r12
    mov.l @(20, r4), r13
    mov.l @(24, r4), r14
    mov.l @(28, r4), r15
    mov.l @(32, r4), r0
    lds r0, pr
    mov.l @(36, r4), r0
    ldc r0, gbr
#ifdef __SH_FPU_ANY__
    mov.l @(40, r4), r0
    lds r0, fpscr
    add #44, r4
    fmov.s @r4+, fr12
    fmov.s @r4+, fr13
    fmov.s @r4+, fr14
    fmov.s @r4+, fr15
#endif

    tst r5, r5
    bf 1f

    mov #1, r5
1:
    rts
    mov r5, r0    


	.balign 4
.Lsigsetjmp_delta:
	.long __sigsetjmp - .Lsigsetjmp_base

GNU_STACK_NOTE()
