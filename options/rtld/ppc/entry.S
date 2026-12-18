#include <mlibc-asm/helpers.h>

PROC_START_NOCFI(_start)
	mr 31, 1
	stwu 1, -16(1)
	bl relocateSelf
	mr 3, 31
	bl interpreterMain
	mtctr 3
	mr 1, 31
	bctr
PROC_END_NOCFI(_start)

GNU_STACK_NOTE()
