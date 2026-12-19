#include <string.h>

#include "../common.hpp"

using strcmp_func = int (*)(const char *, const char *);

extern "C" {
#if defined(__x86_64__)
int __mlibc_strcmp_sse2(const char *s1, const char *s2);
int __mlibc_strcmp_sse4_2(const char *s1, const char *s2);
int __mlibc_strcmp_avx2(const char *s1, const char *s2);
#endif
}

static char buf1[bench::bufferSize];
static char buf2[bench::bufferSize];

static void run(benchmark::State &state, strcmp_func fn, size_t length, bool equal) {
	memset(buf1, 'a', sizeof(buf1));
	memset(buf2, 'a', sizeof(buf2));
	char *s1 = buf1 + bench::misalignment;
	char *s2 = buf2 + bench::misalignment;
	s1[length] = '\0';
	s2[length] = '\0';
	if (!equal)
		s2[length - 1] = 'c';

	benchmark::DoNotOptimize(fn);
	for (auto _ : state) {
		int ret = fn(s1, s2);
		benchmark::DoNotOptimize(ret);
		benchmark::ClobberMemory();
	}
}

[[maybe_unused]] static bool registered = [] {
	__builtin_cpu_init();
	std::initializer_list<bench::Variant<strcmp_func>> variants = {
		{"host", strcmp},
#if defined(__x86_64__)
		{"mlibc-sse2", __mlibc_strcmp_sse2},
		{"mlibc-sse4.2", __mlibc_strcmp_sse4_2, __builtin_cpu_supports("sse4.2") != 0},
		{"mlibc-avx2", __mlibc_strcmp_avx2, __builtin_cpu_supports("avx2") != 0},
#endif
	};

	bench::registerVariants("strcmp", variants,
		[](benchmark::State &state, strcmp_func fn, size_t length) {
			run(state, fn, length, true);
		});
	// The strings differ in their last character.
	bench::registerVariants("strcmp-mismatch", variants,
		[](benchmark::State &state, strcmp_func fn, size_t length) {
			run(state, fn, length, false);
		});
	return true;
}();
