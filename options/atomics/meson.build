if not atomics
	subdir_done()
endif

libc_sources += files(
    'generic/atomics.cpp',
)

if rtld_dso_atomics
    rtld_dso_sources += files(
        'generic/atomics.cpp',
    )
endif