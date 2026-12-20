#include <string.h>

#include "../common.hpp"

using strlen_func = size_t (*)(const char *);

extern "C" {
#if defined(__x86_64__)
size_t __mlibc_strlen_sse2(const char *s);
size_t __mlibc_strlen_avx2(const char *s);
#endif
}

static char buf[bench::bufferSize];

static void run(benchmark::State &state, strlen_func fn, size_t length) {
	memset(buf, 'a', sizeof(buf));
	char *s = buf + bench::misalignment;
	s[length] = '\0';

	benchmark::DoNotOptimize(fn);
	for (auto _ : state) {
		size_t ret = fn(s);
		benchmark::DoNotOptimize(ret);
		benchmark::ClobberMemory();
	}
}

[[maybe_unused]] static bool registered = [] {
	__builtin_cpu_init();
	return bench::registerVariants<strlen_func>("strlen", {
		{"host", strlen},
#if defined(__x86_64__)
		{"mlibc-sse2", __mlibc_strlen_sse2},
		{"mlibc-avx2", __mlibc_strlen_avx2,
			__builtin_cpu_supports("avx2") && __builtin_cpu_supports("bmi2")},
#endif
	}, run);
}();
