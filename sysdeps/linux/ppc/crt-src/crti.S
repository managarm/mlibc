.section .init
.global _init
.type _init, @function
_init:
	stwu 1, -16(1)
	mflr 0
	stw 0, 20(1)

.section .fini
.global _fini
.type _fini, @function
_fini:
	stwu 1, -16(1)
	mflr 0
	stw 0, 20(1)

.section .note.GNU-stack,"",%progbits
