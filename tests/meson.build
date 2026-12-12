timeout_sec = 10

all_test_cases = [
	'ansi/alloc',
	'ansi/sscanf',
	'ansi/fscanf',
	'ansi/sprintf',
	'ansi/snprintf',
	'ansi/utf8',
	'ansi/strtol',
	'ansi/strtof',
	'ansi/abs',
	'ansi/longjmp',
	'ansi/mbrtoc32',
	'ansi/strftime',
	'ansi/strchr',
	'ansi/strrchr',
	'ansi/wcsrtombs',
	'ansi/mbsrtowcs',
	'ansi/mbsnrtowcs',
	'ansi/wcsnrtombs',
	'ansi/mblen',
	'ansi/mbrlen',
	'ansi/wmemcmp',
	'ansi/gmtime',
	'ansi/timegm',
	'ansi/tz',
	'ansi/ungetc',
	'ansi/fopen',
	'ansi/init-fini-order',
	'ansi/creal-cimag',
	'ansi/fenv',
	'ansi/qsort',
	'ansi/raise',
	'ansi/freopen',
	'ansi/strxfrm',
	'ansi/calloc',
	'ansi/fgetpos',
	'ansi/fputc',
	'ansi/fputs',
	'ansi/ftell',
	'ansi/fseek-eof',
	'ansi/tmpfile',
	'ansi/mbstowcs',
	'ansi/locale',
	'ansi/asctime',
	'ansi/wcstof',
	'ansi/fputwc',
	'ansi/mbrtowc',
	'ansi/ungetwc',
	'ansi/fgetws',
	'ansi/swscanf',
	'ansi/fwscanf',
	'ansi/swprintf',
	'ansi/wcsftime',
	'ansi/wctype',
	'ansi/wctrans',
	'ansi/nanosleep',
	'ansi/btowc',
	'ansi/wctob',
	'ansi/strcmp',
	'ansi/threads-mtx',
	'ansi/threads-cnd',
	'ansi/threads-once',
	'ansi/threads-tss',
	'ansi/threads-thrd',
	'ansi/string-search',
	'ansi/strlen',
	'bsd/ns_get_put',
	'bsd/reallocarray',
	'bsd/strl',
	'bsd/sbrk',
	'bsd/getloadavg',
	'posix/sched_setscheduler',
	'posix/inet_ntop',
	'posix/inet_pton',
	'posix/access',
	'posix/pthread_barrier',
	'posix/pthread_rwlock',
	'posix/pthread_cond',
	'posix/pthread_create',
	'posix/pthread_cancel',
	'posix/pthread_atfork',
	'posix/pthread_cleanup',
	'posix/pthread_kill',
	'posix/pthread_mutex',
	'posix/pthread_key',
	'posix/pthread_thread_local',
	'posix/cxa_thread_atexit',
	'posix/pthread_attr',
	'posix/pthread_schedparam',
	'posix/pthread_spin',
	'posix/pwd',
	'posix/fdopen',
	'posix/stdio-epipe',
	'posix/dup2-stream',
	'posix/fopencookie',
	'posix/fmemopen',
	'posix/getaddrinfo',
	'posix/getdelim',
	'posix/gethostbyname',
	'posix/getnameinfo',
	'posix/getparam',
	'posix/getservbyname',
	'posix/getservbyport',
	'posix/grp',
	'posix/dprintf',
	'posix/posix_memalign',
	'posix/posix_spawn',
	'posix/index',
	'posix/rindex',
	'posix/search',
	'posix/semaphore',
	'posix/open_memstream',
	'posix/popen',
	'posix/system', # This test should be in the ANSI tests, but it depends on sys/wait.h
	'posix/sigsuspend',
	'posix/sigaltstack',
	'posix/time',
	'posix/realpath',
	'posix/ffs',
	'posix/getcwd',
	'posix/memrchr',
	'posix/wordexp',
	'posix/rlimits',
	'posix/accept4',
	'posix/cmsg',
	'posix/setpriority',
	'posix/nice',
	'posix/alarm',
	'posix/abort', # This test should be in the ANSI tests, but it depends on sigaction
	'posix/timer',
	'posix/vfork',
	'posix/wcwidth',
	'posix/pause',
	'posix/flockfile',
	'posix/basename',
	'posix/regex',
	'posix/regex-highbyte',
	'posix/sigtimedwait',
	'posix/if_indextoname',
	'posix/preadv-pwritev',
	'posix/readv-writev',
	'posix/posix-timer',
	'posix/strdupa',
	'posix/mkstemp',
	'posix/waitid',
	'posix/usershell',
	'posix/sysv_shm',
	'posix/sysv_msg',
	'posix/sysv_sem',
	'posix/swab',
	'posix/select',
	'posix/wcsdup',
	'posix/wcsncasecmp',
	'posix/getsubopt',
	'posix/pthread_rwlock_timedrdlock',
	'posix/pthread_rwlock_timedwrlock',
	'posix/sigsetjmp',
	'posix/locale',
	'posix/jrand48',
	'posix/sigqueue',
	'posix/memccpy',
	'posix/strfmon',
	'posix/sig2str',
	'posix/getlogin_r',
	'posix/inet_aton',
	'posix/pthread_cond_signal',
	'posix/protoent',
	'posix/lfind',
	'posix/lsearch',
	'posix/nftw',
	'posix/wcslcat',
	'posix/wcslcpy',
	'posix/wcpcpy',
	'posix/wcpncpy',
	'posix/getwchar',
	'posix/strcoll_l',
	'posix/strxfrm_l',
	'posix/strtok',
	'posix/wcscoll_l',
	'posix/wcsxfrm_l',
	'posix/aio',
	'posix/if_nameindex',
	'posix/limits-abi',
	'posix/clock_nanosleep',
	'posix/fflush',
	'glibc/getopt',
	'glibc/ffsl-ffsll',
	'glibc/error_message_count',
	'glibc/error_one_per_line',
	'glibc/error_print_progname',
	'glibc/error_expect_fail',
	'glibc/error',
	'glibc/error_at_line',
	'glibc/getgrouplist',
	'glibc/rpmatch',
	'glibc/strverscmp',
	'glibc/memmem',
	'glibc/stdio_ext',
	'glibc/_dl_find_object',
	'glibc/shadow',
	'linux/xattr',
	'linux/pthread_setname_np',
	'linux/pthread_attr',
	'linux/cpuset',
	'linux/malloc-usable-size',
	'linux/getifaddrs',
	'linux/pidfd',
	'linux/timerfd',
	'linux/ppoll',
	'linux/utmp',
	'linux/utmpx',
	'linux/SIOCGSTAMP',
	'linux-wrappers/rt_tgsigqueueinfo',
	'linux-wrappers/rt_sigqueueinfo',
]

if host_machine.system() == 'linux'
	all_test_cases += 'glibc/linux-syscall'
endif

# We only add some tests if the target is the same as the build machine.
if build_machine.cpu_family() == target_machine.cpu_family()
	# process_vm_readv_writev can only run natively beacuse qemu-user doesn't support these syscalls.
	all_test_cases += 'linux/process_vm_readv_writev'
endif

fail_test_cases = [
	'posix/abort',
	'glibc/error_expect_fail',
]

wrapped_test_cases = [
	'ansi/tz',
	'glibc/error',
	'glibc/error_at_line',
]

host_libc_excluded_test_cases = [
	'bsd/strl', # These functions do not exist on Linux.
	'glibc/error', # These tests depend on mlibc error messages.
	'glibc/error_at_line', # These tests depend on mlibc error messages.
	'rtld/search-order', # See rtld/search-order/meson.build.
	'rtld/fail-load', # glibc gives non-deterministic errors
	'rtld/global', # glibc ignores DF_1_GLOBAL
	'rtld/interpose', # glibc ignores DF_1_INTERPOSE
]
host_libc_noasan_test_cases = [
	'posix/pthread_cancel',
	'posix/pthread_attr', # does some stack overflowing to check stack size
	'posix/posix_memalign',
	'posix/search', # requires tdelete (#351)
	'posix/locale', # encounters memory leaks
	'ansi/calloc', # does some overflowing
	'linux/pthread_attr', # encounters memory leaks
	'posix/strcoll_l', # glibc leaks memory internally
	'posix/wcscoll_l', # glibc leaks memory internally
	'posix/strxfrm_l', # glibc leaks memory internally
	'posix/wcsxfrm_l', # glibc leaks memory internally
]

cross_libc_excluded_test_cases = [
	'ansi/fenv',
	'posix/pthread_cancel',
]

if host_machine.cpu_family() == 'sh4'
	cross_libc_excluded_test_cases += [
		'ansi/raise',
		'posix/pthread_kill',
		'posix/sigsuspend',
		'posix/waitid',
	]
endif

extra_cflags_test_cases = {
	'ansi/calloc': ['-Wno-alloc-size-larger-than'],
	'ansi/strcmp': ['-Wno-stringop-overflow'],
}

test_sources = []
test_objects = []
test_link_args = []
test_c_args = ['-D_GNU_SOURCE', '-U__MLIBC_DEBUG', '-U__MLIBC_BUILDING_MLIBC', '-fhosted', '-fno-builtin']
use_pie = false

host_test_c_args = ['-fno-builtin', '-D_GNU_SOURCE', '-pthread', '-D_FILE_OFFSET_BITS=64', '-D_TIME_BITS=64']
cross_test_c_args = ['-fno-builtin', '-D_GNU_SOURCE', '-pthread', '-D_FILE_OFFSET_BITS=64', '-D_TIME_BITS=64']

c_compiler = meson.get_compiler('c')

if c_compiler.get_id() == 'gcc'
	test_c_args += []
	host_test_c_args += []
elif c_compiler.get_id() == 'clang'
	test_c_args += ['-Wno-unknown-warning-option']
	host_test_c_args += ['-Wno-unknown-warning-option']
endif

host_test_locpath = get_option('host_test_locpath')
cross_test_locpath = get_option('cross_test_locpath')

host_env = []
if host_test_locpath != ''
	host_env += ['LOCPATH=' + host_test_locpath]
endif

cross_env = []
if cross_test_locpath != ''
	cross_env += ['LOCPATH=' + cross_test_locpath]
endif

# Our ubsan implementation can't be used by the tests themselves,
# since it is internal to libc.so and ld.so.
test_override_options = ['b_sanitize=none']

if library_type == 'static'
	c_compiler = meson.get_compiler('c')
	searchdirs = run_command(c_compiler.cmd_array(), '-print-search-dirs',
				check: true).stdout()
	searchdirs_arr = searchdirs.split('\n')
	searchline = 'libraries: ='
	searchpaths = ''

	foreach line : searchdirs_arr
		if line.startswith(searchline)
			searchpaths = line.strip(searchline)
			break
		endif
	endforeach

	if searchpaths == ''
		error('could not find compiler-specific library directory')
	endif

	searchpaths_arr = searchpaths.split(':')
	crtpath = ''
	fs = import('fs')
	foreach path : searchpaths_arr
		if fs.exists(path / 'crtbegin.o')
			crtpath = path
			break
		endif
	endforeach

	if crtpath == ''
		error('could not find crtbegin.o/crtend.o')
	endif
	test_objects += [crtpath / 'crtbegin.o', crtpath / 'crtend.o']

	libc_dep = declare_dependency(
		include_directories: libc_include_dirs,
		link_with: libc_static,
		dependencies: [libc_deps, rtlib_deps]
	)
	use_pie = false
	test_c_args += '-no-pie'
	test_link_args += ['-no-pie', '-static']
	test_sources += crt
else
	libc_dep = declare_dependency(
		include_directories: libc_include_dirs,
		link_with: libc_shared,
		dependencies: [libc_deps, rtlib_deps]
	)
	test_link_args += ['-Wl,--dynamic-linker=' + meson.global_build_root() + '/ld.so']

	if host_machine.system() in ['linux']
		use_pie = true
		test_sources += crt_pie
	else
		use_pie = false
		test_sources += crt

		# Meson doesn't set these for us (issue #4651).
		test_c_args += '-no-pie'
		test_link_args += '-no-pie'
	endif

	# Add the rtld tests.
	if posix_option
		subdir('rtld')
	endif
endif

py = import('python').find_installation('python3')

foreach test_name : all_test_cases
	test_subdir = test_name.split('/')[0]
	test_short_name = test_name.split('/')[1]
	test_exec_name = test_name.replace('/', '-')

	if test_subdir == 'bsd' and not bsd_option
		continue
	elif test_subdir == 'glibc' and not glibc_option
		continue
	elif test_subdir == 'posix' and not posix_option
		continue
	elif test_subdir == 'linux' and not linux_option
		continue
	elif test_subdir == 'linux-wrappers' and not linux_wrappers_option
		continue
	endif

	if test_name in extra_cflags_test_cases
		extra_cflags = extra_cflags_test_cases[test_name]
	else
		extra_cflags = []
	endif

	should_fail = fail_test_cases.contains(test_name)
	exec = executable(test_exec_name, [test_name + '.c', test_sources],
		dependencies: libc_dep,
		objects: test_objects,
		build_rpath: meson.global_build_root(),
		override_options: test_override_options,
		c_args: mlibc_c_args + test_c_args + extra_cflags,
		link_args: mlibc_link_args + test_link_args,
		pie: use_pie,
	)

	if wrapped_test_cases.contains(test_name)
		test(test_short_name,
			py,
			suite: test_subdir,
			should_fail: should_fail,
			args: [
				meson.global_source_root() + '/tests/' + test_name + '.py',
				exec
			],
			timeout: timeout_sec,
			env: cross_env,
		)
	else
		test(test_short_name, exec, suite: test_subdir, should_fail: should_fail, timeout: timeout_sec, env: cross_env)
	endif

	if build_tests_host_libc and not host_libc_excluded_test_cases.contains(test_name)
		if test_name in host_libc_noasan_test_cases
			host_libc_sanitize_options = 'b_sanitize=undefined'
		else
			host_libc_sanitize_options = 'b_sanitize=address,undefined'
		endif

		exec = executable('host-libc-' + test_exec_name, test_name + '.c',
			build_rpath: meson.global_build_root(),
			override_options: host_libc_sanitize_options,
			c_args: host_test_c_args + ['-DUSE_HOST_LIBC', extra_cflags],
			link_args: ['-lresolv', '-ldl', '-pthread', '-lm', '-lrt'],
			native: true,
		)

		if wrapped_test_cases.contains(test_name)
			test(test_short_name,
				py,
				suite: ['host-libc', test_subdir],
				should_fail: should_fail,
				args: [
					meson.project_source_root() + '/tests/' + test_name + '.py',
					exec
				],
				timeout: timeout_sec,
				env: host_env,
			)
		else
			test(test_short_name, exec, suite: ['host-libc', test_subdir], should_fail: should_fail, timeout: timeout_sec, env: host_env)
		endif
	endif

	if build_tests_cross_libc and not cross_libc_excluded_test_cases.contains(test_name)
		exec = executable('cross-libc-' + test_exec_name, test_name + '.c',
			build_rpath: meson.global_build_root(),
			override_options: test_override_options,
			c_args: cross_test_c_args + ['-DUSE_CROSS_LIBC', extra_cflags],
			link_args: ['-lresolv', '-ldl', '-pthread', '-lm', '-lrt'],
		)

		# TODO: handle wrapped tests
		if not wrapped_test_cases.contains(test_name)
			test(test_short_name, exec,
				suite: ['cross-libc', test_subdir],
				should_fail: should_fail,
				timeout: timeout_sec,
				env: ['QEMU_LD_PREFIX=' + cross_libc_ld_prefix] + cross_env
			)
		endif
	endif
endforeach
