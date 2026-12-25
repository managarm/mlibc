.section .init
	lwz 0, 20(1)
	addi 1, 1, 16
	mtlr 0
	blr

.section .fini
	lwz 0, 20(1)
	addi 1, 1, 16
	mtlr 0
	blr

.section .note.GNU-stack,"",%progbits
