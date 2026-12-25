#ifndef MLIBC_ARCH_DEFS_HPP
#define MLIBC_ARCH_DEFS_HPP

#include <stddef.h>

namespace mlibc {

// Fallback only: the real page size comes from AT_PAGESZ.
inline constexpr size_t default_page_size = 0x1000;

} // namespace mlibc

#endif // MLIBC_ARCH_DEFS_HPP
