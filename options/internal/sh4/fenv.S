#include "mlibc-asm/helpers.h"

.hidden __fesetround
PROC_START(__fesetround)
#ifdef __SH_FPU_ANY__
	sts fpscr, r1
	mov #-4, r0
	and r0, r1
	or r4, r1
	lds r1, fpscr
#endif
	rts
	mov #0, r0
PROC_END(__fesetround)

PROC_START(fegetround)
#ifdef __SH_FPU_ANY__
    sts fpscr, r0
    rts
    and #0x3, r0
#else
    rts
    mov #0, r0
#endif
PROC_END(fegetround)

PROC_START(fetestexcept)
#ifdef __SH_FPU_ANY__
	sts fpscr, r0
	and #0x7c, r0
	rts
	and r4, r0
#else
	rts
	mov #0, r0
#endif
PROC_END(fetestexcept)

PROC_START(fegetenv)
    mov #0, r0
#ifdef __SH_FPU_ANY__
    sts fpscr, r1
    rts
    mov.l r1, @r4
#else
    rts
    mov.l r0, @r4
#endif
PROC_END(fegetenv)

PROC_START(fesetenv)
#ifdef __SH_FPU_ANY__
	mov #-1, r0
	cmp/eq r0, r4
#ifdef __SH_FPU_DOUBLE__
	mov #8, r1
	shll16 r1	/* 0x00080000 */
#else
	mov #0, r1
#endif
	bt 1f
	mov.l @r4, r1
1:
	lds r1, fpscr
#endif
	rts
	mov #0, r0
PROC_END(fesetenv)

PROC_START(feclearexcept)
#ifdef __SH_FPU_ANY__
	mov #0x7c, r0
	and r4, r0
	not r0, r0
	sts fpscr, r1
	and r0, r1
	lds r1, fpscr
#endif
	rts
	mov #0, r0
PROC_END(feclearexcept)

PROC_START(feraiseexcept)
#ifdef __SH_FPU_ANY__
	mov #0x7c, r0
	and r4, r0
	sts fpscr, r1
	or r0, r1
	lds r1, fpscr
#endif
	rts
	mov #0, r0
PROC_END(feraiseexcept)

GNU_STACK_NOTE()
