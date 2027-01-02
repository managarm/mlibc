#include <abi-bits/signal.h>
#include <stddef.h>
#include "context-offsets.h"

// offsets into ucontext_t and struct sigcontext as used in signals.S
static_assert(sizeof(siginfo_t) == SIGINFO_SIZE);
static_assert(offsetof(ucontext_t, uc_mcontext) == UCONTEXT_MCONTEXT_OFFSET);

static_assert(offsetof(mcontext_t, gregs[0]) == MCONTEXT_OFFSET_R0);
static_assert(offsetof(mcontext_t, gregs[1]) == MCONTEXT_OFFSET_R1);
static_assert(offsetof(mcontext_t, gregs[2]) == MCONTEXT_OFFSET_R2);
static_assert(offsetof(mcontext_t, gregs[3]) == MCONTEXT_OFFSET_R3);
static_assert(offsetof(mcontext_t, gregs[4]) == MCONTEXT_OFFSET_R4);
static_assert(offsetof(mcontext_t, gregs[5]) == MCONTEXT_OFFSET_R5);
static_assert(offsetof(mcontext_t, gregs[6]) == MCONTEXT_OFFSET_R6);
static_assert(offsetof(mcontext_t, gregs[7]) == MCONTEXT_OFFSET_R7);
static_assert(offsetof(mcontext_t, gregs[8]) == MCONTEXT_OFFSET_R8);
static_assert(offsetof(mcontext_t, gregs[9]) == MCONTEXT_OFFSET_R9);
static_assert(offsetof(mcontext_t, gregs[10]) == MCONTEXT_OFFSET_R10);
static_assert(offsetof(mcontext_t, gregs[11]) == MCONTEXT_OFFSET_R11);
static_assert(offsetof(mcontext_t, gregs[12]) == MCONTEXT_OFFSET_R12);
static_assert(offsetof(mcontext_t, gregs[13]) == MCONTEXT_OFFSET_R13);
static_assert(offsetof(mcontext_t, gregs[14]) == MCONTEXT_OFFSET_R14);
static_assert(offsetof(mcontext_t, gregs[15]) == MCONTEXT_OFFSET_R15);
static_assert(offsetof(mcontext_t, pc) == MCONTEXT_OFFSET_PC);
static_assert(offsetof(mcontext_t, pr) == MCONTEXT_OFFSET_PR);
static_assert(offsetof(mcontext_t, gbr) == MCONTEXT_OFFSET_GBR);
static_assert(offsetof(mcontext_t, mach) == MCONTEXT_OFFSET_MACH);
static_assert(offsetof(mcontext_t, macl) == MCONTEXT_OFFSET_MACL);

static_assert(offsetof(struct sigcontext, sc_regs[0]) == MCONTEXT_OFFSET_R0);
static_assert(offsetof(struct sigcontext, sc_regs[15]) == MCONTEXT_OFFSET_R15);
static_assert(offsetof(struct sigcontext, sc_pc) == MCONTEXT_OFFSET_PC);
static_assert(offsetof(struct sigcontext, sc_pr) == MCONTEXT_OFFSET_PR);
static_assert(offsetof(struct sigcontext, sc_gbr) == MCONTEXT_OFFSET_GBR);
static_assert(offsetof(struct sigcontext, sc_mach) == MCONTEXT_OFFSET_MACH);
static_assert(offsetof(struct sigcontext, sc_macl) == MCONTEXT_OFFSET_MACL);
