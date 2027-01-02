#include <sys/syscall.h>
#include <bits/syscall.h>

using sc_word_t = __sc_word_t;

// The 32-bit PowerPC Linux ABI: the number goes in r0, the arguments in r3-r8 and
// the result comes back in r3. The kernel signals an error by setting CR0.SO and
// returning a positive errno; negate it to get the convention used by mlibc.
#define SC_ASM \
	"sc\n\t" \
	"bns+ 1f\n\t" \
	"neg 3, 3\n" \
	"1:"
#define SC_CLOBBERS "memory", "cr0", "ctr", "r9", "r10", "r11", "r12"

sc_word_t __do_syscall0(long sc) {
	register long r0 asm("r0") = sc;
	register sc_word_t r3 asm("r3");
	asm volatile (SC_ASM : "=r"(r3) : "r"(r0) : SC_CLOBBERS);
	return r3;
}

sc_word_t __do_syscall1(long sc, sc_word_t arg1) {
	register long r0 asm("r0") = sc;
	register sc_word_t r3 asm("r3") = arg1;
	asm volatile (SC_ASM : "+r"(r3) : "r"(r0) : SC_CLOBBERS);
	return r3;
}

sc_word_t __do_syscall2(long sc, sc_word_t arg1, sc_word_t arg2) {
	register long r0 asm("r0") = sc;
	register sc_word_t r3 asm("r3") = arg1;
	register sc_word_t r4 asm("r4") = arg2;
	asm volatile (SC_ASM : "+r"(r3) : "r"(r0), "r"(r4) : SC_CLOBBERS);
	return r3;
}

sc_word_t __do_syscall3(long sc, sc_word_t arg1, sc_word_t arg2, sc_word_t arg3) {
	register long r0 asm("r0") = sc;
	register sc_word_t r3 asm("r3") = arg1;
	register sc_word_t r4 asm("r4") = arg2;
	register sc_word_t r5 asm("r5") = arg3;
	asm volatile (SC_ASM : "+r"(r3) : "r"(r0), "r"(r4), "r"(r5) : SC_CLOBBERS);
	return r3;
}

sc_word_t __do_syscall4(long sc, sc_word_t arg1, sc_word_t arg2, sc_word_t arg3,
		sc_word_t arg4) {
	register long r0 asm("r0") = sc;
	register sc_word_t r3 asm("r3") = arg1;
	register sc_word_t r4 asm("r4") = arg2;
	register sc_word_t r5 asm("r5") = arg3;
	register sc_word_t r6 asm("r6") = arg4;
	asm volatile (SC_ASM : "+r"(r3) : "r"(r0), "r"(r4), "r"(r5), "r"(r6) : SC_CLOBBERS);
	return r3;
}

sc_word_t __do_syscall5(long sc, sc_word_t arg1, sc_word_t arg2, sc_word_t arg3,
		sc_word_t arg4, sc_word_t arg5) {
	register long r0 asm("r0") = sc;
	register sc_word_t r3 asm("r3") = arg1;
	register sc_word_t r4 asm("r4") = arg2;
	register sc_word_t r5 asm("r5") = arg3;
	register sc_word_t r6 asm("r6") = arg4;
	register sc_word_t r7 asm("r7") = arg5;
	asm volatile (SC_ASM : "+r"(r3)
			: "r"(r0), "r"(r4), "r"(r5), "r"(r6), "r"(r7) : SC_CLOBBERS);
	return r3;
}

sc_word_t __do_syscall6(long sc, sc_word_t arg1, sc_word_t arg2, sc_word_t arg3,
		sc_word_t arg4, sc_word_t arg5, sc_word_t arg6) {
	register long r0 asm("r0") = sc;
	register sc_word_t r3 asm("r3") = arg1;
	register sc_word_t r4 asm("r4") = arg2;
	register sc_word_t r5 asm("r5") = arg3;
	register sc_word_t r6 asm("r6") = arg4;
	register sc_word_t r7 asm("r7") = arg5;
	register sc_word_t r8 asm("r8") = arg6;
	asm volatile (SC_ASM : "+r"(r3)
			: "r"(r0), "r"(r4), "r"(r5), "r"(r6), "r"(r7), "r"(r8) : SC_CLOBBERS);
	return r3;
}
