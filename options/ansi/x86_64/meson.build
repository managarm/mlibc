string_impl_sources += files(
	'strcmp-simd.cpp',
	'strlen-avx2.S',
	'strlen-sse2.S',
)

ansi_sources += files(
	'strcmp.cpp',
	'strlen.cpp',
)

arch_defines = [
	'-DMLIBC_ARCH_HAS_STRCMP=1',
	'-DMLIBC_ARCH_HAS_STRLEN=1',
]

ansi_sources += string_impl_sources

libc_cpp_args += arch_defines
static_cpp_args += arch_defines
