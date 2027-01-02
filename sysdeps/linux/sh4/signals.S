#include "mlibc-asm/dwarf-helpers.h"
#include "mlibc-asm/helpers.h"
#include "context-offsets.h"
#include "syscallnos.h"

.macro cfi_sigcontext base
	cfi_set_cfa_to_ptr_with_offset DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R15)
	cfi_set_prev_reg_value DWARF_REG_R0, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R0)
	cfi_set_prev_reg_value DWARF_REG_R1, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R1)
	cfi_set_prev_reg_value DWARF_REG_R2, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R2)
	cfi_set_prev_reg_value DWARF_REG_R3, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R3)
	cfi_set_prev_reg_value DWARF_REG_R4, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R4)
	cfi_set_prev_reg_value DWARF_REG_R5, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R5)
	cfi_set_prev_reg_value DWARF_REG_R6, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R6)
	cfi_set_prev_reg_value DWARF_REG_R7, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R7)
	cfi_set_prev_reg_value DWARF_REG_R8, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R8)
	cfi_set_prev_reg_value DWARF_REG_R9, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R9)
	cfi_set_prev_reg_value DWARF_REG_R10, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R10)
	cfi_set_prev_reg_value DWARF_REG_R11, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R11)
	cfi_set_prev_reg_value DWARF_REG_R12, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R12)
	cfi_set_prev_reg_value DWARF_REG_R13, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R13)
	cfi_set_prev_reg_value DWARF_REG_R14, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_R14)
	cfi_set_prev_reg_value DWARF_REG_PC, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_PC)
	cfi_set_prev_reg_value DWARF_REG_PR, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_PR)
	cfi_set_prev_reg_value DWARF_REG_GBR, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_GBR)
	cfi_set_prev_reg_value DWARF_REG_MACH, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_MACH)
	cfi_set_prev_reg_value DWARF_REG_MACL, DWARF_REG_R15, (\base + MCONTEXT_OFFSET_MACL)
.endm

.section .text

.cfi_startproc
.cfi_signal_frame
.cfi_return_column DWARF_REG_PC
	cfi_sigcontext SIGFRAME_SIGCONTEXT_OFFSET
	nop

PROC_START_NOCFI(__mlibc_signal_restore)
	mov #__NR_sigreturn, r3
	trapa #31
	.rept 5
	or r0, r0
	.endr
	.short 0x0000
PROC_END(__mlibc_signal_restore)

.cfi_startproc
.cfi_signal_frame
.cfi_return_column DWARF_REG_PC
	cfi_sigcontext (RT_SIGFRAME_UCONTEXT_OFFSET + UCONTEXT_MCONTEXT_OFFSET)
	nop

PROC_START_NOCFI(__mlibc_signal_restore_rt)
	mov.w 1f, r3
	trapa #31
	.rept 5
	or r0, r0
	.endr
	.short 0x0000
1:
	.short __NR_rt_sigreturn
PROC_END(__mlibc_signal_restore_rt)

GNU_STACK_NOTE()
