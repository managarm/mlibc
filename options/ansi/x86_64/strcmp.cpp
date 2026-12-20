#include <internal-config.h>
#include <mlibc/features.hpp>
#include <mlibc/string.hpp>

extern "C" [[gnu::visibility("protected")]]
int __mlibc_strcmp_sse2(const char *s1, const char *s2);
extern "C" [[gnu::visibility("protected")]]
int __mlibc_strcmp_sse4_2(const char *s1, const char *s2);
extern "C" [[gnu::visibility("protected")]]
int __mlibc_strcmp_avx2(const char *s1, const char *s2);

extern "C" [[gnu::visibility("protected")]]
strcmp_signature __mlibc_resolve_strcmp() {
	if (cpu_supports<x86Feature::AVX2>())
		return __mlibc_strcmp_avx2;
	if (cpu_supports<x86Feature::SSE4_2>())
		return __mlibc_strcmp_sse4_2;
	if (cpu_supports<x86Feature::SSE2>())
		return __mlibc_strcmp_sse2;

	return __mlibc_strcmp_default;
}

#if MLIBC_IFUNCS_SUPPORTED
extern "C" int strcmp(const char *a, const char *b) __attribute__((ifunc("__mlibc_resolve_strcmp")));
#endif
