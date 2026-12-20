#pragma once

namespace mlibc::simd {

// Vectors of bytes, with the vector extensions of GCC and Clang and the builtins that their
// <immintrin.h> wraps, as we do not use the headers of the compiler.
typedef char v16qi __attribute__((vector_size(16)));
typedef char v32qi __attribute__((vector_size(32)));

// For unaligned loads, which may alias any other type.
typedef char v16qi_u __attribute__((vector_size(16), aligned(1), may_alias));
typedef char v32qi_u __attribute__((vector_size(32), aligned(1), may_alias));

} // namespace mlibc::simd
