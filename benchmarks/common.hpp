#pragma once

#include <benchmark/benchmark.h>
#include <stddef.h>
#include <initializer_list>
#include <string>

namespace bench {

// The lengths of the strings and buffers that the functions are run on.
inline constexpr size_t lengths[] = {8, 16, 64, 128, 256, 1024, 4096, 16384};
inline constexpr size_t maxLength = 16384;

// The offset of strings and buffers from an aligned address.
inline constexpr size_t misalignment = 7;

// The size of a buffer that holds a misaligned string of maxLength, with its terminator.
inline constexpr size_t bufferSize = misalignment + maxLength + 1;

template <typename Fn>
struct Variant {
	const char *name;
	Fn fn;
	// Whether the CPU can run this variant.
	bool supported = true;
};

// Registers run(state, fn, length) for each length and supported variant, named
// "<family>/<length>/<variant>", so that the variants are next to each other for each length.
// Callers must have called __builtin_cpu_init() before they computed Variant::supported.
template <typename Fn, typename Run>
bool registerVariants(const char *family, std::initializer_list<Variant<Fn>> variants, Run run) {
	for (size_t length : lengths) {
		for (const auto &variant : variants) {
			if (!variant.supported)
				continue;

			auto name = std::string{family} + "/" + std::to_string(length) + "/" + variant.name;
			benchmark::RegisterBenchmark(name, [fn = variant.fn, length, run](benchmark::State &state) {
				run(state, fn, length);
				state.SetBytesProcessed(state.iterations() * length);
			});
		}
	}
	return true;
}

} // namespace bench
