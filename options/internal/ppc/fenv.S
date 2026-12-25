#include <mlibc-asm/helpers.h>
#include <bits/ansi/fenv.h>

// FPSCR occupies the low word of the double returned by mffs. On this
// big-endian target that is the second word of the aligned stack scratch.
.macro read_fpscr
	stwu 1, -16(1)
	mffs 0
	stfd 0, 8(1)
	lwz 4, 12(1)
.endm
.macro write_fpscr
	li 0, 0
	stw 0, 8(1)
	stw 4, 12(1)
	lfd 0, 8(1)
	mtfsf 255, 0
.endm
.macro return_zero
	addi 1, 1, 16
	li 3, 0
	blr
.endm

PROC_START_NOCFI(feclearexcept)
	read_fpscr
	lis 5, 0x3e00
	and 3, 3, 5
	// VX is a summary; clearing it requires clearing every invalid cause.
	andis. 0, 3, 0x2000
	beq .Lclear
	lis 5, 0x01f8
	ori 5, 5, 0x0700
	or 3, 3, 5
.Lclear:
	andc 4, 4, 3
	write_fpscr
	return_zero
PROC_END_NOCFI(feclearexcept)

PROC_START_NOCFI(feraiseexcept)
	read_fpscr
	lis 5, 0x3e00
	and 3, 3, 5
	andis. 0, 3, 0x2000
	beq .Lraise
	// Set the software-invalid cause, which produces the VX summary.
	ori 3, 3, 0x0400
.Lraise:
	cmpwi 3, 0
	beq .Lraise_done
	oris 3, 3, 0x8000
.Lraise_done:
	or 4, 4, 3
	write_fpscr
	return_zero
PROC_END_NOCFI(feraiseexcept)

PROC_START_NOCFI(fetestexcept)
	read_fpscr
	lis 5, 0x3e00
	and 3, 3, 5
	and 3, 3, 4
	addi 1, 1, 16
	blr
PROC_END_NOCFI(fetestexcept)

PROC_START_NOCFI(fegetround)
	read_fpscr
	andi. 3, 4, 3
	addi 1, 1, 16
	blr
PROC_END_NOCFI(fegetround)

.hidden __fesetround
PROC_START_NOCFI(__fesetround)
	read_fpscr
	rlwinm 4, 4, 0, 0, 29
	andi. 3, 3, 3
	or 4, 4, 3
	write_fpscr
	return_zero
PROC_END_NOCFI(__fesetround)

PROC_START_NOCFI(fegetenv)
	mffs 0
	stfd 0, 0(3)
	li 3, 0
	blr
PROC_END_NOCFI(fegetenv)

PROC_START_NOCFI(fesetenv)
	cmpwi 3, -1
	beq .Ldefault_environment
	lfd 0, 0(3)
	mtfsf 255, 0
	li 3, 0
	blr
.Ldefault_environment:
	stwu 1, -16(1)
	li 4, 0
	write_fpscr
	return_zero
PROC_END_NOCFI(fesetenv)

GNU_STACK_NOTE()
