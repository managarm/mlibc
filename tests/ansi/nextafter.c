#include <assert.h>
#include <float.h>
#include <math.h>

int main() {
	volatile long double zero = 0.0L;

	// Stepping from +-LDBL_MIN towards zero gives the largest subnormal.
	long double sub = LDBL_MIN - LDBL_TRUE_MIN;
	assert(nextafterl(LDBL_MIN, zero) == sub);
	assert(nextafterl(-LDBL_MIN, zero) == -sub);
	assert(nexttowardl(-LDBL_MIN, zero) == -sub);
	assert(fpclassify(nextafterl(-LDBL_MIN, zero)) == FP_SUBNORMAL);

	// And back again.
	assert(nextafterl(sub, 1.0L) == LDBL_MIN);
	assert(nextafterl(-sub, -1.0L) == -LDBL_MIN);

	// Same steps for float and double.
	assert(nextafter(-DBL_MIN, 0.0) == -(DBL_MIN - DBL_TRUE_MIN));
	assert(nextafterf(-FLT_MIN, 0.0f) == -(FLT_MIN - FLT_TRUE_MIN));
	assert(nextafter(-(DBL_MIN - DBL_TRUE_MIN), -1.0) == -DBL_MIN);
	assert(nextafterf(-(FLT_MIN - FLT_TRUE_MIN), -1.0f) == -FLT_MIN);

	// Other exponent boundaries are unaffected.
	assert(nextafterl(-1.0L, zero) == -1.0L + LDBL_EPSILON / 2);
	assert(nextafterl(-2.0L * LDBL_MIN, zero) == -2.0L * LDBL_MIN + LDBL_TRUE_MIN);

	return 0;
}
