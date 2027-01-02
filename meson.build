project(
	'mlibc',
	version: '7.0.0',
	default_options: [
		'cpp_std=c++23',
		'c_std=gnu11',
		'buildtype=debugoptimized',
		'warning_level=2',
	],
	meson_version: '>=1.3.0',
)

if meson.is_subproject()
	error('mlibc cannot be correctly used as a meson subproject. Instead, bootstrap a compiler, use mlibc headers and mlibc proper to build a correct toolchain.')
endif

fs = import('fs')

rtld_include_dirs = [
	include_directories('options/internal/include'),
	include_directories('options/internal' / host_machine.cpu_family() + '-include'),
	include_directories('options/rtld' / host_machine.cpu_family()),
	include_directories('options/rtld/include'),
]
libc_include_dirs = [
	include_directories('options/internal/include'),
	include_directories('options/elf/include'),
	include_directories('options/lsb/include'),
	include_directories('options/rtld/include'),
	include_directories('options/rtld' / host_machine.cpu_family()),
	include_directories('options/internal' / host_machine.cpu_family() + '-include')
]

rtld_sources = [ ]
rtld_dso_sources = [ ]
libc_sources = [ ]
libc_sublibs = [ ]

libc_deps = [ ]
rtld_deps = [ ]

headers_only = get_option('headers_only')
no_headers = get_option('no_headers')
library_type = get_option('default_library')
build_tests = get_option('build_tests')
build_tests_host_libc = get_option('build_tests_host_libc')
build_tests_cross_libc = get_option('build_tests_cross_libc')
cross_libc_ld_prefix = get_option('cross_libc_ld_prefix')

# Disable cross-libc tests if no multilib is given, or build == host
if cross_libc_ld_prefix == '' or build_machine.cpu_family() == host_machine.cpu_family()
	build_tests_cross_libc = false
endif

ifuncs_supported = false
internal_conf = configuration_data()
mlibc_conf = configuration_data()

if not headers_only
	add_languages('c', 'cpp', native: true, required: false)
	add_languages('c', 'cpp', native: false)
	c_compiler = meson.get_compiler('c')
	cpp_compiler = meson.get_compiler('cpp')

	if cpp_compiler.get_id() == 'gcc' and not cpp_compiler.version().version_compare('>=13.1.0')
		error('GCC version 13 or higher is required; found version ' + cpp_compiler.version())
	endif

	ifunc_check = '''
	static_assert(__has_attribute(ifunc));
	void my_func_impl() {}

	extern "C" void (*resolver())() {
		return my_func_impl;
	}

	void my_func() __attribute__((ifunc("resolver")));

	int main() {
		return 0;
	}
	'''

	ifuncs_supported = cpp_compiler.compiles(ifunc_check, name: 'C++ compiler supports ifunc')

	target_triple = run_command(c_compiler.cmd_array(), '-dumpmachine', check: true).stdout()
	use_freestnd_hdrs = get_option('use_freestnd_hdrs').disable_auto_if(
			target_triple.to_lower().contains('mlibc'))
	libgcc_dependency = get_option('libgcc_dependency').enable_auto_if(
			target_triple.to_lower().contains('mlibc')).enabled()

	freestanding_c_hdrs_dep = dependency(
		'freestanding-c-hdrs',
		required: use_freestnd_hdrs,
		fallback: ['freestanding-c-hdrs', 'freestanding_c_hdrs_dep'],
	)
	libc_deps += freestanding_c_hdrs_dep
	rtld_deps += freestanding_c_hdrs_dep

	freestanding_cxx_hdrs_dep = dependency(
		'freestanding-cxx-hdrs',
		required: use_freestnd_hdrs,
		fallback: ['freestanding-cxx-hdrs', 'freestanding_cxx_hdrs_dep'],
	)
	libc_deps += freestanding_cxx_hdrs_dep
	rtld_deps += freestanding_cxx_hdrs_dep

	# With the freestanding headers, nothing we build for mlibc may see the headers of the
	# compiler or of the system, only ours and the freestanding ones.
	freestanding_hdrs_args = []
	if freestanding_c_hdrs_dep.found() and freestanding_cxx_hdrs_dep.found()
		freestanding_hdrs_args += '-nostdinc'
	endif

	frigg_dep = dependency(
		'frigg',
		default_options: [
                  'frigg_no_install=true',
                  'build_tests=disabled'
                ],
		fallback: ['frigg', 'frigg_dep'],
	)
	libc_deps += frigg_dep
	rtld_deps += frigg_dep

	libsmarter_dep = dependency(
		'libsmarter',
		default_options: ['no_install=true'],
		fallback: ['libsmarter', 'libsmarter_dep'],
	)
	libc_deps += libsmarter_dep
	rtld_deps += libsmarter_dep

	mlibc_c_args = ['-Wno-unused-function', '-D__MLIBC_BUILDING_MLIBC', '-fno-builtin', '-ffreestanding']
	mlibc_c_args += freestanding_hdrs_args
	mlibc_link_args = ['-nostdlib']
	add_project_arguments('-Werror=misleading-indentation', language: ['c', 'cpp'])
	add_project_arguments('-fno-rtti', '-fno-exceptions', language: 'cpp')

	# mlibc uses the priority range reserved for the C library, which GCC warns about.
	add_project_arguments(cpp_compiler.get_supported_arguments('-Wno-prio-ctor-dtor'),
		language: 'cpp')

	if get_option('buildtype').startswith('debug')
		add_project_arguments('-D__MLIBC_DEBUG', language : ['c', 'cpp'])
	endif

	if not freestanding_c_hdrs_dep.found()
		searchdirs = run_command(c_compiler.cmd_array(), '-print-search-dirs',
					check: true).stdout()
		searchdirs_arr = searchdirs.split('\n')
		searchline = 'install: '
		ccdir = ''
		if c_compiler.get_id() == 'clang'
			searchline = 'libraries: ='
		endif

		foreach line : searchdirs_arr
			if line.startswith(searchline)
				ccdir = line.strip(searchline)
				ccdir = ccdir.split(':')[0]
				break
			endif
		endforeach

		if ccdir == ''
			error('could not find compiler-specific header directory')
		endif

		rtld_include_dirs += include_directories(ccdir / 'include')
		libc_include_dirs += include_directories(ccdir / 'include')
	endif

	if not freestanding_cxx_hdrs_dep.found()
		cplusplus_include_path = []

		c_output = run_command(c_compiler.cmd_array(), '-E', '-v', '-x', 'c',
					'/dev/null', '-o', '-',
					capture: true,
					check: true).stderr().split('\n')

		cpp_output = run_command(cpp_compiler.cmd_array(), '-E', '-v', '-x',
					'c++', '/dev/null', '-o', '-',
					capture: true,
					check: true).stderr().split('\n')

		c_relevant_lines = []

		relevantmarker = '#include <...>'
		relevant_started = false

		foreach line : c_output
			if relevant_started
				if not line.startswith(' ')
					break
				endif
				c_relevant_lines += line.strip()
			elif line.startswith(relevantmarker)
				relevant_started = true
			endif
		endforeach

		relevant_started = false

		foreach line : cpp_output
			if relevant_started
				if not line.startswith(' ')
					break
				endif
				debug('maybe relevant', line)
				stripped = line.strip()
				if stripped in c_relevant_lines
					debug('not relevant (is C)', line)
					continue
				endif
				cplusplus_include_path += include_directories(stripped)
			elif line.startswith(relevantmarker)
				relevant_started = true
			endif
		endforeach

		rtld_include_dirs += cplusplus_include_path
		libc_include_dirs += cplusplus_include_path
	endif
endif

default_library_paths = get_option('default_library_paths')
if default_library_paths.length() == 0
	target_word_size = {
		'x86_64': 64,
		'x86': 32,
		'riscv64': 64,
		'riscv32': 32,
		'aarch64': 64,
		'arm': 32,
		'm68k': 32,
		'loongarch64': 64,
	}
	if target_word_size.get(target_machine.cpu_family()) == 64
		default_library_paths = ['/lib', '/lib64', '/usr/lib', '/usr/lib64']
	else
		default_library_paths = ['/lib', '/usr/lib']
	endif
endif

lacks_qword_atomics = host_machine.cpu_family() in [
	'm68k',
]

if get_option('mlibc_abi') == 'next'
	mlibc_abi = 8
else
	mlibc_abi = get_option('mlibc_abi').to_int()
endif

internal_conf.set_quoted('MLIBC_SYSTEM_NAME', host_machine.system())
internal_conf.set_quoted('MLIBC_DEFAULT_LIBRARY_PATHS', '\\n'.join(default_library_paths))
internal_conf.set('MLIBC_NUM_DEFAULT_LIBRARY_PATHS', default_library_paths.length())
internal_conf.set10('MLIBC_MAP_DSO_SEGMENTS', false)
internal_conf.set10('MLIBC_MMAP_ALLOCATE_DSO', false)
internal_conf.set10('MLIBC_MAP_FILE_WINDOWS', false)
internal_conf.set10('MLIBC_DEBUG_ALLOCATOR', get_option('debug_allocator'))
internal_conf.set10('MLIBC_IFUNCS_SUPPORTED', ifuncs_supported)
internal_conf.set10('MLIBC_ENTRY_INVERTED_ORDER', false)

#----------------------------------------------------------------------------------------
# Configuration based on sysdeps.
#----------------------------------------------------------------------------------------

rtld_include_dirs += include_directories('sysdeps/generic-helpers/include')
libc_include_dirs += include_directories('sysdeps/generic-helpers/include')

# Process sysdeps first, as sysdeps might want to disable unsupported options.
provides_bits_syscall_h = false
if host_machine.system() == 'linux'
	provides_bits_syscall_h = true
	rtld_include_dirs += include_directories('sysdeps/linux/include')
	libc_include_dirs += include_directories('sysdeps/linux/include')

	if not headers_only
		if get_option('linux_kernel_headers') == ''
			error('linux_kernel_headers is not set')
		endif

		if not import('fs').is_dir(get_option('linux_kernel_headers'))
			error('linux_kernel_headers is not set to a valid path')
		endif

		rtld_include_dirs += include_directories(get_option('linux_kernel_headers'))
		libc_include_dirs += include_directories(get_option('linux_kernel_headers'))
	endif

	internal_conf.set10('MLIBC_MAP_DSO_SEGMENTS', true)
	internal_conf.set10('MLIBC_MMAP_ALLOCATE_DSO', true)
	internal_conf.set10('MLIBC_MAP_FILE_WINDOWS', true)
	subdir('sysdeps/linux')
elif host_machine.system() == 'managarm'
	# TODO: Adopt the include_directories() commands from the managarm meson.build.
	rtld_include_dirs += include_directories('sysdeps/managarm/include')
	libc_include_dirs += include_directories('sysdeps/managarm/include')
	internal_conf.set10('MLIBC_MAP_DSO_SEGMENTS', true)
	internal_conf.set10('MLIBC_MMAP_ALLOCATE_DSO', true)
	internal_conf.set10('MLIBC_MAP_FILE_WINDOWS', true)
	subdir('sysdeps/managarm')
elif host_machine.system() == 'keyronex'
	rtld_include_dirs += include_directories('sysdeps/keyronex/include')
	libc_include_dirs += include_directories('sysdeps/keyronex/include')
	internal_conf.set10('MLIBC_MAP_DSO_SEGMENTS', true)
	internal_conf.set10('MLIBC_MAP_FILE_WINDOWS', true)
	subdir('sysdeps/keyronex')
elif host_machine.system() == 'astral'
	rtld_include_dirs += include_directories('sysdeps/astral/include')
	libc_include_dirs += include_directories('sysdeps/astral/include')
	internal_conf.set10('MLIBC_MAP_DSO_SEGMENTS', true)
	internal_conf.set10('MLIBC_MAP_FILE_WINDOWS', true)
	internal_conf.set10('MLIBC_MMAP_ALLOCATE_DSO', true)
	subdir('sysdeps/astral')
elif host_machine.system() == 'obos'
	rtld_include_dirs += include_directories('sysdeps/obos/include')
	libc_include_dirs += include_directories('sysdeps/obos/include')
	internal_conf.set10('MLIBC_MAP_DSO_SEGMENTS', true)
	internal_conf.set10('MLIBC_MAP_FILE_WINDOWS', true)
	internal_conf.set10('MLIBC_MMAP_ALLOCATE_DSO', true)
	subdir('sysdeps/obos')
elif host_machine.system() == 'zinnia'
	rtld_include_dirs += include_directories('sysdeps/zinnia/include')
	libc_include_dirs += include_directories('sysdeps/zinnia/include')

	if get_option('zinnia_kernel_headers') != ''
		if not import('fs').is_dir(get_option('zinnia_kernel_headers') / 'zinnia')
			error('zinnia_kernel_headers is not set to a valid path')
		endif

		rtld_include_dirs += include_directories(get_option('zinnia_kernel_headers'))
		libc_include_dirs += include_directories(get_option('zinnia_kernel_headers'))
	endif

	internal_conf.set10('MLIBC_MAP_DSO_SEGMENTS', true)
	internal_conf.set10('MLIBC_MMAP_ALLOCATE_DSO', true)
	internal_conf.set10('MLIBC_MAP_FILE_WINDOWS', true)
	subdir('sysdeps/zinnia')
elif host_machine.system() == 'ethereal'
	rtld_include_dirs += include_directories('sysdeps/ethereal/include')
	libc_include_dirs += include_directories('sysdeps/ethereal/include')
	internal_conf.set10('MLIBC_MAP_DSO_SEGMENTS', true)
	internal_conf.set10('MLIBC_MMAP_ALLOCATE_DSO', false)
	internal_conf.set10('MLIBC_MAP_FILE_WINDOWS', true)
	subdir('sysdeps/ethereal')
elif host_machine.system() == 'cryptix'
	rtld_include_dirs += include_directories('sysdeps/cryptix/include')
	libc_include_dirs += include_directories('sysdeps/cryptix/include')
	internal_conf.set10('MLIBC_MMAP_ALLOCATE_DSO', true)
	subdir('sysdeps/cryptix')
# ANCHOR: demo-sysdeps
elif host_machine.system() == 'demo'
	subdir('sysdeps/demo')
# ANCHOR_END: demo-sysdeps
else
	error('No sysdeps defined for OS: ' + host_machine.system())
endif

#----------------------------------------------------------------------------------------
# Configuration based on enabled options.
#----------------------------------------------------------------------------------------

posix_option = get_option('posix_option').require(sysdep_supported_options.get('posix', false)).allowed()
linux_option = get_option('linux_option').require(sysdep_supported_options.get('linux', false)).allowed()
glibc_option = get_option('glibc_option').require(sysdep_supported_options.get('glibc', false)).allowed()
bsd_option = get_option('bsd_option').require(sysdep_supported_options.get('bsd', false)).allowed()
bsd_procdesc_option = sysdep_supported_options.get('bsd-procdesc', false)
linux_epoll_option = sysdep_supported_options.get('linux-epoll', linux_option)
linux_timerfd_option = sysdep_supported_options.get('linux-timerfd', linux_option)
linux_signalfd_option = sysdep_supported_options.get('linux-signalfd', linux_option)
linux_eventfd_option = sysdep_supported_options.get('linux-eventfd', linux_option)
linux_reboot_option = sysdep_supported_options.get('linux-reboot', linux_option)
linux_wrappers_option = linux_option and sysdep_supported_options.get('linux_wrappers', false)
rtld_dso_qword_atomics = lacks_qword_atomics and sysdep_supported_options.get('rtld_dso_qword_atomics', false)

mlibc_conf.set('__MLIBC_ABI', mlibc_abi)
mlibc_conf.set10('__MLIBC_POSIX_OPTION', posix_option)
mlibc_conf.set10('__MLIBC_LINUX_OPTION', linux_option)
mlibc_conf.set10('__MLIBC_GLIBC_OPTION', glibc_option)
mlibc_conf.set10('__MLIBC_BSD_OPTION', bsd_option)
mlibc_conf.set10('__MLIBC_BSD_PROCDESC_OPTION', bsd_procdesc_option)
mlibc_conf.set10('__MLIBC_LINUX_EPOLL_OPTION', linux_epoll_option)
mlibc_conf.set10('__MLIBC_LINUX_TIMERFD_OPTION', linux_timerfd_option)
mlibc_conf.set10('__MLIBC_LINUX_SIGNALFD_OPTION', linux_signalfd_option)
mlibc_conf.set10('__MLIBC_LINUX_EVENTFD_OPTION', linux_eventfd_option)
mlibc_conf.set10('__MLIBC_LINUX_REBOOT_OPTION', linux_reboot_option)
mlibc_conf.set10('__MLIBC_LINUX_WRAPPERS_OPTION', linux_wrappers_option)
mlibc_conf.set10('__MLIBC_SYSDEP_HAS_BITS_SYSCALL_H', provides_bits_syscall_h)
internal_conf.set10('MLIBC_RTLD_DSO_QWORD_ATOMICS', rtld_dso_qword_atomics)

rtld_include_dirs += include_directories('options/ansi/include')
libc_include_dirs += include_directories('options/ansi/include')

if posix_option
	rtld_include_dirs += include_directories('options/posix/include')
	libc_include_dirs += include_directories('options/posix/include')
endif

if linux_option
	if not headers_only
		if get_option('linux_kernel_headers') == ''
			error('linux_kernel_headers is not set')
		endif

		if not import('fs').is_dir(get_option('linux_kernel_headers'))
			error('linux_kernel_headers is not set to a valid path')
		endif

		cc_search_path = run_command(meson.get_compiler('cpp', native: true), '-E', '-Wp,-v', '-xc', '/dev/null', check: true).stderr()
		search_paths = []

		search_started = false
		foreach line : cc_search_path.strip().splitlines()
			if not search_started and line == '#include <...> search starts here:'
				search_started = true
				continue
			elif search_started and line == 'End of search list.'
				search_started = false
			elif search_started
				search_paths += line.strip()
			endif
		endforeach

		foreach path : search_paths
			if fs.is_samepath(get_option('linux_kernel_headers'), path)
				warning('Please install Linux kernel headers to a directory using \'make headers_install\'.')
				error('Using system include paths for \'linux_kernel_headers\' is unsupported!')
			endif
		endforeach
	endif

	rtld_include_dirs += include_directories('options/linux/include')
	libc_include_dirs += include_directories('options/linux/include')

	linux_kernel_dep = declare_dependency(include_directories: include_directories(get_option('linux_kernel_headers')))

	libc_deps += linux_kernel_dep
	rtld_deps += linux_kernel_dep
endif

if glibc_option
	rtld_include_dirs += include_directories('options/glibc/include')
	libc_include_dirs += include_directories('options/glibc/include')
endif

if linux_wrappers_option
	rtld_include_dirs += include_directories('options/linux-wrappers/include')
	libc_include_dirs += include_directories('options/linux-wrappers/include')
endif

if bsd_option
	rtld_include_dirs += include_directories('options/bsd/include')
	libc_include_dirs += include_directories('options/bsd/include')
endif

if bsd_procdesc_option
	rtld_include_dirs += include_directories('options/bsd-procdesc/include')
	libc_include_dirs += include_directories('options/bsd-procdesc/include')
endif

if linux_epoll_option
	rtld_include_dirs += include_directories('options/linux-epoll/include')
	libc_include_dirs += include_directories('options/linux-epoll/include')
endif

if linux_timerfd_option
	rtld_include_dirs += include_directories('options/linux-timerfd/include')
	libc_include_dirs += include_directories('options/linux-timerfd/include')
endif

if linux_signalfd_option
	rtld_include_dirs += include_directories('options/linux-signalfd/include')
	libc_include_dirs += include_directories('options/linux-signalfd/include')
endif

if linux_eventfd_option
	rtld_include_dirs += include_directories('options/linux-eventfd/include')
	libc_include_dirs += include_directories('options/linux-eventfd/include')
endif

if linux_reboot_option
	rtld_include_dirs += include_directories('options/linux-reboot/include')
	libc_include_dirs += include_directories('options/linux-reboot/include')
endif

rtld_include_dirs += include_directories('options/elf/include')
libc_include_dirs += include_directories('options/elf/include')
libc_include_dirs += include_directories('.')

#----------------------------------------------------------------------------------------

internal_config_h = configure_file(input: 'internal-config.h.in',
	output: 'internal-config.h',
	configuration: internal_conf)

configure_file(input: 'mlibc-config.h.in',
	output: 'mlibc-config.h',
	configuration: mlibc_conf,
	install: not no_headers,
	install_dir: get_option('includedir'))

internal_sources = [
	'options/internal/generic/allocator.cpp',
	'options/internal/generic/atfork.cpp',
	'options/internal/generic/c-locale-defaults.cpp',
	'options/internal/generic/charcode.cpp',
	'options/internal/generic/charset.cpp',
	'options/internal/generic/ctype.cpp',
	'options/internal/generic/debug.cpp',
	'options/internal/generic/entry.cpp',
	'options/internal/generic/ensure.cpp',
	'options/internal/generic/essential.cpp',
	'options/internal/generic/exiting.cpp',
	'options/internal/generic/frigg.cpp',
	'options/internal/generic/getopt.cpp',
	'options/internal/generic/global-config.cpp',
	'options/internal/generic/inline-emitter.cpp',
	'options/internal/generic/locale.cpp',
	'options/internal/generic/locale-defaults.cpp',
	'options/internal/generic/sigset.cpp',
	'options/internal/generic/strings.cpp',
	'options/internal/generic/ubsan.cpp',
	'options/internal/generic/threads.cpp',
	'options/internal/generic/search.cpp',
	'options/internal/generic/stdlib.cpp',
	'options/internal/generic/wide.cpp',
	'options/internal/gcc/stack_protector.cpp',
	'options/internal/gcc/guard-abi.cpp',
	'options/internal/gcc-extra/cxxabi.cpp',
	'options/internal' / host_machine.cpu_family() / 'assembly-asserts.cpp',
	'options/internal' / host_machine.cpu_family() / 'setjmp.S',
	'options/internal' / host_machine.cpu_family() / 'fenv.S',
]

if lacks_qword_atomics
	internal_sources += [
		'options/internal/generic/atomics.cpp',
	]
endif

if host_machine.cpu_family() == 'riscv64'
	internal_sources += [
		'options/internal/riscv64/hwprobe.cpp',
	]
endif

if not no_headers
	install_headers(
		'options/internal/include/stdint.h'
	)

	if host_machine.cpu_family() == 'riscv64'
		install_headers(
			'options/internal/riscv64-include/sys/hwprobe.h',
			subdir: 'sys'
		)
	endif

	install_headers(
		'options/internal/include/bits/wchar_t.h',
		'options/internal/include/bits/wchar.h',
		'options/internal/include/bits/wint_t.h',
		'options/internal/include/bits/wctrans_t.h',
		'options/internal/include/bits/wctype_t.h',
		'options/internal/include/bits/size_t.h',
		'options/internal/include/bits/types.h',
		'options/internal/include/bits/ensure.h',
		'options/internal/include/bits/machine.h',
		'options/internal/include/bits/mbstate.h',
		'options/internal/include/bits/locale.h',
		'options/internal/include/bits/locale-internals.h',
		'options/internal/include/bits/nl_item.h',
		'options/internal/include/bits/nl_items.h',
		'options/internal/include/bits/null.h',
		'options/internal/include/bits/off_t.h',
		'options/internal/include/bits/file.h',
		'options/internal/include/bits/ssize_t.h',
		'options/internal/include/bits/sigset_t.h',
		'options/internal/include/bits/inline-definition.h',
		'options/internal/include/bits/ether_addr.h',
		'options/internal/include/bits/cpu_set.h',
		'options/internal/include/bits/threads.h',
		'options/internal/include/bits/winsize.h',
		'options/internal/include/bits/search.h',
		'options/internal/include/bits/getopt.h',
		'options/internal/include/bits/reclen_t.h',
		'options/internal/include/bits/timeval.h',
		'options/internal/include/bits/pthread_types.h',
		'options/internal/include/bits/pthread_attr_t.h',
		'options/internal/include/bits/pthread_sizes.h',
		'options/internal/include/bits/sysmacros.h',
		subdir: 'bits'
	)
endif

rtld_sources += [
	'options/internal/gcc/stack_protector.cpp',
	'options/internal/gcc/guard-abi.cpp',
	'options/internal/generic/allocator.cpp',
	'options/internal/generic/debug.cpp',
	'options/internal/generic/ensure.cpp',
	'options/internal/generic/essential.cpp',
	'options/internal/generic/inline-emitter.cpp',
	'options/internal/generic/frigg.cpp',
	'options/internal/generic/ubsan.cpp',
	'options/internal/generic/page_size.cpp',
	'options/rtld/generic/main.cpp',
	'options/rtld/generic/linker.cpp',
	'options/rtld' / host_machine.cpu_family() / 'runtime.S'
]

if rtld_dso_qword_atomics
	rtld_dso_sources += [
		'options/internal/generic/atomics.cpp',
	]
endif

rtld_dso_sources += ['options/rtld' / host_machine.cpu_family() / 'entry.S']

static_cpp_args = []
ld_cpp_args = []
libc_cpp_args = []

subdir('options/elf')
subdir('options/ansi')
subdir('options/posix')
subdir('options/lsb')
subdir('options/glibc')
subdir('options/linux-wrappers')
subdir('options/linux')
subdir('options/bsd')
subdir('options/bsd-procdesc')
subdir('options/linux-epoll')
subdir('options/linux-timerfd')
subdir('options/linux-signalfd')
subdir('options/linux-eventfd')
subdir('options/linux-reboot')

rtlib_deps = []

if not headers_only
	# On RISC-V and LoongArch, crti.o and crtn.o are provided by GCC. Dummies are provided for toolchains that still want the files.
	custom_target('crti',
		command: c_compiler.cmd_array() + freestanding_hdrs_args + ['-c', '-o', '@OUTPUT@', '@INPUT@'],
		input: 'options/internal' / host_machine.cpu_family() / 'crt-src/crti.S',
		output: 'crti.o',
		install: true,
		install_dir: get_option('libdir')
	)

	custom_target('crtn',
		command: c_compiler.cmd_array() + freestanding_hdrs_args + ['-c', '-o', '@OUTPUT@', '@INPUT@'],
		input: 'options/internal' / host_machine.cpu_family() / 'crt-src/crtn.S',
		output: 'crtn.o',
		install: true,
		install_dir: get_option('libdir')
	)

	if libgcc_dependency
		cpp_compiler = meson.get_compiler('cpp')
		cpp_link_args = get_option('cpp_link_args')
		libgcc_path = run_command(cpp_compiler.cmd_array(), cpp_link_args, '-print-libgcc-file-name',
							capture: true, check: false).stdout().strip()

		# The library may be missing or built for another ABI, so check that it links as
		# libc.so does, with a division that needs it on every architecture. Unless it was
		# asked for, fall back to freestanding-lgrt.
		libgcc_check = '''
		#ifdef __SIZEOF_INT128__
		typedef unsigned __int128 wide;
		#else
		typedef unsigned long long wide;
		#endif
		wide divide(wide a, wide b) { return a / b; }
		'''
		if fs.is_file(libgcc_path) and cpp_compiler.links(libgcc_check,
				args: ['-nostdlib', '-shared', '-fPIC', '-Wl,--no-undefined', libgcc_path],
				name: 'libgcc/compiler-rt links')
			libgcc = declare_dependency(link_args: libgcc_path)
			rtlib_deps += libgcc
		elif get_option('libgcc_dependency').enabled()
			error('libgcc/compiler-rt library (' + libgcc_path + ') is missing or does not link')
		else
			libgcc_dependency = false
		endif
	endif

	if not libgcc_dependency
		# freestanding-lgrt is built with the flags of the code that calls it, but without
		# LTO or sanitizers.
		freestanding_lgrt = subproject('freestanding-lgrt')
		freestanding_lgrt_lib = static_library('freestanding-lgrt',
			freestanding_lgrt.get_variable('freestanding_lgrt_sources'),
			c_args: mlibc_c_args + [
				'-fno-lto',
				# ld.so calls it before it sets up the stack protector.
				'-fno-stack-protector',
				# libc.so and ld.so must not export its routines.
				'-fvisibility=hidden',
				# It is a single object, so links rely on --gc-sections to drop what is unused.
				'-ffunction-sections',
				'-fdata-sections',
				'-DFREESTANDING_LGRT_ENABLE_FLOAT',
				# mlibc provides the C library functions, and the libatomic routines that it
				# needs in options/internal/generic/atomics.cpp.
				'-DFREESTANDING_LGRT_DISABLE_LIBC_FUNCS',
				'-DFREESTANDING_LGRT_DISABLE_LIBATOMIC_FUNCS',
			],
			dependencies: freestanding_c_hdrs_dep,
			override_options: ['b_lto=false', 'b_sanitize=none', 'werror=false'],
			pic: true,
			install: false,
		)
		rtlib_deps += declare_dependency(
			link_with: freestanding_lgrt_lib,
			link_args: ['-Wl,--gc-sections'],
		)
	endif

	ld_cpp_args += [
		'-fvisibility=hidden',
		'-fvisibility-inlines-hidden',
		'-fno-stack-protector',
		'-DMLIBC_BUILDING_RTLD',
		'-Wno-extern-c-compat',
		'-Wno-unknown-pragmas',
	] + mlibc_c_args

	libc_cpp_args += [
		'-Wno-unknown-pragmas',
		'-DFRG_HAVE_LIBC',
	] + mlibc_c_args

	if c_compiler.get_id() == 'clang'
		libc_cpp_args += ['-fno-sanitize=function', '-Wno-vla-cxx-extension']
		# Disable libstdc++ assertions to avoid undefined references to std::__glibcxx_assert_fail
		libc_cpp_args += ['-U_GLIBCXX_ASSERTIONS', '-D_GLIBCXX_NO_ASSERTIONS']
		ld_cpp_args += ['-fno-sanitize=function']
	elif c_compiler.get_id() == 'gcc' and '-nostdinc' not in freestanding_hdrs_args
		# Without the freestanding headers, GCC still gets its own through the include
		# directories added above.
		libc_cpp_args += ['-nostdinc']
	endif

	libc_all_sources = [
		libc_sources,
		internal_sources,
		ansi_sources,
		lsb_sources,
	]

	ld_library_name = get_option('ld_library_name')

	# Our libraries have different behaviour when built as static and shared libraries.
	# Hence we need to rebuild the object files with a different define for each mode.
	static_cpp_args += [
		'-DMLIBC_STATIC_BUILD',
	]
	# rtlib_deps would make meson bundle freestanding-lgrt into libc.a, where it would clash
	# with the runtime library that toolchains link static programs with.
	ld_static_lib = static_library(ld_library_name, rtld_sources,
		name_prefix: '',
		c_args: freestanding_hdrs_args,
		cpp_args: mlibc_c_args + ld_cpp_args + static_cpp_args,
		link_args: mlibc_link_args,
		include_directories: rtld_include_dirs,
		dependencies: rtld_deps,
		install: false
	)
	libc_static = static_library('c', libc_all_sources,
		c_args: mlibc_c_args,
		cpp_args: static_cpp_args + ['-fno-stack-protector', libc_cpp_args],
		link_args: mlibc_link_args,
		include_directories: libc_include_dirs,
		dependencies: libc_deps,
		link_with: [ld_static_lib],
		link_whole: [libc_sublibs, ld_static_lib],
		install: true
	)

	crt = custom_target('crt1',
		command: c_compiler.cmd_array() + freestanding_hdrs_args + ['-I' + meson.current_build_dir(), '-I' + (meson.project_source_root() / 'options/internal/include'), '-c', '-o', '@OUTPUT@', '@INPUT@'],
		input: 'options/internal' / host_machine.cpu_family() / 'crt-src/crt1.S',
		depend_files: internal_config_h,
		output: 'crt1.o',
		install: true,
		install_dir: get_option('libdir')
	)
	custom_target('crt0',
		command: c_compiler.cmd_array() + freestanding_hdrs_args + ['-I' + meson.current_build_dir(), '-I' + (meson.project_source_root() / 'options/internal/include'), '-c', '-o', '@OUTPUT@', '@INPUT@'],
		input: 'options/internal' / host_machine.cpu_family() / 'crt-src/crt1.S',
		depend_files: internal_config_h,
		output: 'crt0.o',
		install: true,
		install_dir: get_option('libdir')
	)

	crt_pie = custom_target('Scrt1',
		command: c_compiler.cmd_array() + freestanding_hdrs_args + ['-fPIE', '-I' + meson.current_build_dir(), '-I' + (meson.project_source_root() / 'options/internal/include'), '-c', '-o', '@OUTPUT@', '@INPUT@'],
		input: 'options/internal' / host_machine.cpu_family() / 'crt-src/Scrt1.S',
		output: 'Scrt1.o',
		install: true,
		depend_files: internal_config_h,
		install_dir: get_option('libdir')
	)

	if library_type in ['shared', 'both']
		ld_shared_lib = shared_library(ld_library_name, rtld_sources + rtld_dso_sources,
			name_prefix: '',
			c_args: freestanding_hdrs_args,
			cpp_args: mlibc_c_args + ld_cpp_args,
			link_args: mlibc_link_args,
			include_directories: rtld_include_dirs,
			dependencies: rtld_deps + rtlib_deps,
			install: true
		)
		hide_everything_ld = (meson.current_source_dir()
				      / 'scripts/hide-everything.ld')
		libc_shared = shared_library('c', libc_all_sources,
			c_args: [mlibc_c_args],
			cpp_args: [libc_cpp_args],
			include_directories: libc_include_dirs,
			dependencies: libc_deps + rtlib_deps,
			link_with: [ld_shared_lib],
			link_whole: libc_sublibs,
			link_args: ['-Wl,--version-script,' + hide_everything_ld, mlibc_link_args],
			link_depends: [hide_everything_ld],
			install: true
		)
	endif

	library('pthread', 'dummy-libs/libpthread/src/dummy.cpp', cpp_args: libc_cpp_args, link_args: mlibc_link_args, install: true)
	library('rt', 'dummy-libs/librt/src/dummy.cpp', cpp_args: libc_cpp_args, link_args: mlibc_link_args, install: true)
	library('util', 'dummy-libs/libutil/src/dummy.cpp', cpp_args: libc_cpp_args, link_args: mlibc_link_args, install: true)
	library('m', 'dummy-libs/libm/src/dummy.cpp', cpp_args: libc_cpp_args, link_args: mlibc_link_args, install: true)
	library('resolv', 'dummy-libs/libresolv/src/dummy.cpp', cpp_args: libc_cpp_args, link_args: mlibc_link_args, install: true)
	library('dl', 'dummy-libs/libdl/src/dummy.cpp', cpp_args: libc_cpp_args, link_args: mlibc_link_args, install: true)
	library('ssp', 'dummy-libs/libssp/src/dummy.cpp', cpp_args: libc_cpp_args, link_args: mlibc_link_args, install: true)
	if mlibc_abi >= 8
		static_library('ssp_nonshared', 'dummy-libs/libssp_nonshared/src/dummy.cpp', cpp_args: libc_cpp_args, link_args: mlibc_link_args, install: true)
	else
		# ABI 7 shipped libssp_nonshared as a shared library that binaries depend on.
		library('ssp_nonshared', 'dummy-libs/libssp_nonshared/src/shared-dummy.cpp', cpp_args: libc_cpp_args, link_args: mlibc_link_args, install: true)
	endif
endif

summary_info = {}
summary_info += {'Build tests': build_tests}
summary_info += {'Build host-libc tests': build_tests_host_libc}
summary_info += {'Build cross-libc tests': build_tests_cross_libc}
summary(summary_info, bool_yn: true, section: 'tests')

summary_info = {}
summary_info += {'headers-only': headers_only}
summary_info += {'ABI': mlibc_abi}
summary_info += {'POSIX option': get_option('posix_option')}
summary_info += {'Linux option': get_option('linux_option')}
summary_info += {'glibc option': get_option('glibc_option')}
summary_info += {'BSD option': get_option('bsd_option')}
summary_info += {'debug allocator': get_option('debug_allocator')}
if not headers_only
	summary_info += {'runtime library': libgcc_dependency ? 'libgcc/compiler-rt' : 'freestanding-lgrt'}
endif
summary(summary_info, bool_yn: true, section: 'mlibc options')

if build_tests
	subdir('tests/')
	subdir('benchmarks/')
endif

hdoc = find_program('hdoc', required: false)

conf_data = configuration_data()
conf_data.set('source_root', meson.global_source_root())
conf_data.set('build_root', meson.global_build_root())
configure_file(input: 'scripts/hdoc.toml.in',
	output: '.hdoc.toml', configuration: conf_data)

if hdoc.found()
	run_target('hdoc', command : [hdoc.full_path(), '--verbose'])
endif
