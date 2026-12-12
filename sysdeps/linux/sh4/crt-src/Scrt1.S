.type _start, %function
.type main, %function
.type __mlibc_entry, %function
.global _start
.cfi_startproc
_start:
    mov #0, r14

	mova .Lgot, r0
	mov.l .Lgot, r12
	add r0, r12

	mov.l .Lmain, r0
	mov.l @(r0, r12), r5

	mov.l .Lentry, r1
	bsrf r1
	mov r15, r4
.Lafter_entry:
	.short 0x0000
.cfi_endproc

	.balign 4
.Lgot:   .long _GLOBAL_OFFSET_TABLE_
.Lmain:  .long main@GOT
.Lentry: .long __mlibc_entry@PLT + (. - .Lafter_entry)

.section .note.GNU-stack,"",%progbits
