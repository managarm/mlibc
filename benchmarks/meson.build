if meson.is_cross_build()
	subdir_done()
endif

benchmark_dep = subproject('google-benchmark', default_options: ['tests=disabled', 'default_library=static'], required: true).get_variable('google_benchmark_main_dep')

# Each benchmark is a program for the host libc, with one function each. They link only the objects
# of mlibc that hold the implementations (as __mlibc_* symbols), so that the results compare the
# function of the host libc with the variants of mlibc, in the same run.
all_benchmarks = [
	'ansi/strcmp',
	'ansi/strlen',
]

string_impl_objects = libc_static.extract_objects(string_impl_sources)

foreach name : all_benchmarks
	subdir = name.split('/')[0]
	short_name = name.split('/')[1]

	exec = executable(name.replace('/', '-'), files(name + '.cpp'),
		objects: string_impl_objects,
		dependencies: benchmark_dep,
		cpp_args: ['-fno-builtin'],
		override_options: ['b_sanitize=none'],
		build_by_default: false,
	)

	benchmark(short_name, exec, suite: subdir, timeout: 180)
endforeach
