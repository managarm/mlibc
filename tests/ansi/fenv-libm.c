#include <assert.h>
#include <fenv.h>
#include <float.h>
#include <math.h>

/* qemu-m68k < version 9.1.0 cannot run the test due to missing FPU logic. */
#ifdef __m68k__
int main() {
	return 0;
}
#else
#define EXPECT_FLAGS(expr, flags) do { \
		feclearexcept(FE_ALL_EXCEPT); \
		volatile long double r = (expr); \
		(void)r; \
		assert(fetestexcept(flags) == (flags)); \
	} while (0)

int main() {
	volatile double zero = 0.0;
	volatile float zerof = 0.0f;
	volatile long double one = 1.0L;

	// The result is subnormal, so underflow and inexact must be raised.
	EXPECT_FLAGS(nexttoward(zero, one), FE_UNDERFLOW | FE_INEXACT);
	EXPECT_FLAGS(nexttowardf(zerof, one), FE_UNDERFLOW | FE_INEXACT);

	// These underflow to zero.
	EXPECT_FLAGS(erfc(30.0), FE_UNDERFLOW | FE_INEXACT);
#if LDBL_MANT_DIG != 113
	// Binary128 long double arithmetic is done in software, and
	// freestanding-lgrt, which is linked when libgcc is not, raises no exceptions.
	EXPECT_FLAGS(exp2l(-20000.0L), FE_UNDERFLOW | FE_INEXACT);
#endif

	return 0;
}
#endif
