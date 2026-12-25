#include <mlibc-asm/helpers.h>
#include <mlibc-asm/jmp_buf.h>

// PPC32 System V: r1, r2, r13-r31, f14-f31 and CR2-CR4 survive calls.
// Save LR at entry so the signal-mask helper can be called with a tail branch.
.hidden __setjmp
PROC_START_NOCFI(__setjmp)
	stw 1, 0(3)
	mflr 0
	stw 0, 4(3)
	mfcr 0
	stw 0, 8(3)
	stw 2, 12(3)
	stmw 13, 16(3)
	stfd 14, 96(3)
	stfd 15, 104(3)
	stfd 16, 112(3)
	stfd 17, 120(3)
	stfd 18, 128(3)
	stfd 19, 136(3)
	stfd 20, 144(3)
	stfd 21, 152(3)
	stfd 22, 160(3)
	stfd 23, 168(3)
	stfd 24, 176(3)
	stfd 25, 184(3)
	stfd 26, 192(3)
	stfd 27, 200(3)
	stfd 28, 208(3)
	stfd 29, 216(3)
	stfd 30, 224(3)
	stfd 31, 232(3)
	cmpwi 5, 0
	bne .Lsave_signals
	li 0, 0
	stw 0, JMP_BUF_SAVESIGS_OFFSET(3)
	li 3, 0
	blr
.Lsave_signals:
	b __sigsetjmp
PROC_END_NOCFI(__setjmp)

PROC_START_NOCFI(setjmp)
	li 4, 0
	li 5, 0
	b __setjmp
PROC_END_NOCFI(setjmp)
PROC_ALIAS(setjmp, _setjmp)

PROC_START_NOCFI(sigsetjmp)
	li 5, 1
	b __setjmp
PROC_END_NOCFI(sigsetjmp)

PROC_START_NOCFI(longjmp)
	lwz 0, 4(3)
	mtlr 0
	lwz 0, 8(3)
	mtcrf 0x38, 0
	lwz 2, 12(3)
	lmw 13, 16(3)
	lfd 14, 96(3)
	lfd 15, 104(3)
	lfd 16, 112(3)
	lfd 17, 120(3)
	lfd 18, 128(3)
	lfd 19, 136(3)
	lfd 20, 144(3)
	lfd 21, 152(3)
	lfd 22, 160(3)
	lfd 23, 168(3)
	lfd 24, 176(3)
	lfd 25, 184(3)
	lfd 26, 192(3)
	lfd 27, 200(3)
	lfd 28, 208(3)
	lfd 29, 216(3)
	lfd 30, 224(3)
	lfd 31, 232(3)
	lwz 1, 0(3)
	cmpwi 4, 0
	bne .Lnonzero
	li 4, 1
.Lnonzero:
	mr 3, 4
	blr
PROC_END_NOCFI(longjmp)
PROC_ALIAS(longjmp, _longjmp)

GNU_STACK_NOTE()
