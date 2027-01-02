#include <asm/ioctls.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>

#include <type_traits>

#include <mlibc-config.h>
#include <asm/ioctls.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <time.h>

#include <abi-bits/statx.h>
#include <abi-bits/fcntl.h>
#include <abi-bits/ioctls.h>
#include <abi-bits/socklen_t.h>
#include <bits/ensure.h>
#include <bits/sysmacros.h>
#include <frg/scope_exit.hpp>
#include <limits.h>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/allocator.hpp>
#include <mlibc/debug.hpp>
#include <mlibc/dlapi.hpp>
#include <mlibc/thread-entry.hpp>
#include <mlibc/thread-types.hpp>
#include <mlibc/page_size.hpp>

#if __MLIBC_POSIX_OPTION
#include <net/if.h>
#include <pthread.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/user.h>
#include <sys/sem.h>
#endif // __MLIBC_POSIX_OPTION

#include <sys/syscall.h>
#include "cxx-syscall.hpp"

#if __MLIBC_POSIX_OPTION
#include <sys/uio.h>
#else
struct iovec {
	void *iov_base;
	__mlibc_size iov_len;
};
#endif

#if __MLIBC_LINUX_OPTION && !defined(MLIBC_BUILDING_RTLD)
#include "generic-helpers/netlink.hpp"
#endif

#ifndef MLIBC_BUILDING_RTLD
extern "C" long __do_syscall_ret(unsigned long ret) {
	if(ret > -4096UL) {
		errno = -ret;
		return -1;
	}
	return ret;
}
#endif

namespace {

[[maybe_unused]] constexpr int IPCOP_semop = 1;
[[maybe_unused]] constexpr int IPCOP_semget = 2;
[[maybe_unused]] constexpr int IPCOP_semctl = 3;
[[maybe_unused]] constexpr int IPCOP_semtimedop = 4;
[[maybe_unused]] constexpr int IPCOP_msgsnd = 11;
[[maybe_unused]] constexpr int IPCOP_msgrcv = 12;
[[maybe_unused]] constexpr int IPCOP_msgget = 13;
[[maybe_unused]] constexpr int IPCOP_msgctl = 14;
[[maybe_unused]] constexpr int IPCOP_shmat = 21;
[[maybe_unused]] constexpr int IPCOP_shmdt = 22;
[[maybe_unused]] constexpr int IPCOP_shmget = 23;
[[maybe_unused]] constexpr int IPCOP_shmctl = 24;

inline std::pair<uint32_t, uint32_t> split_syscall64(auto value) {
	auto uint = static_cast<uint64_t>(value);
	return {static_cast<uint32_t>(uint), static_cast<uint32_t>(uint >> 32)};
}

inline std::pair<uint32_t, uint32_t> split_syscall64_native(auto value) {
	auto uint = static_cast<uint64_t>(value);
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
	return {static_cast<uint32_t>(uint), static_cast<uint32_t>(uint >> 32)};
#else
	return {static_cast<uint32_t>(uint >> 32), static_cast<uint32_t>(uint)};
#endif
}

} // namespace

namespace mlibc {

void Sysdeps<LibcLog>::operator()(const char *message) {
	size_t n = 0;
	while(message[n])
		n++;
	do_syscall(SYS_write, 2, message, n);
	char lf = '\n';
	do_syscall(SYS_write, 2, &lf, 1);
}

void Sysdeps<LibcPanic>::operator()() {
	__builtin_trap();
}

pid_t Sysdeps<FutexTid>::operator()() {
	auto ret = do_syscall(SYS_gettid);
	// gettid() always succeeds.
	return sc_int_result<pid_t>(ret);
}

int Sysdeps<AnonAllocate>::operator()(size_t size, void **pointer) {
	return sysdep<VmMap>(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS,
			-1, 0, pointer);
}
int Sysdeps<AnonFree>::operator()(void *pointer, size_t size) {
	return sysdep<VmUnmap>(pointer, size);
}

int Sysdeps<Stat>::operator()(fsfd_target fsfdt, int fd, const char *path, int flags, struct stat *statbuf) {
	if (fsfdt == fsfd_target::path)
		fd = AT_FDCWD;
	else if (fsfdt == fsfd_target::fd)
		flags |= AT_EMPTY_PATH;
	else
		__ensure(fsfdt == fsfd_target::fd_path);

#if __INTPTR_WIDTH__ == 32
	struct statx tmp;
	auto ret = do_cp_syscall(SYS_statx, fd, path, flags | AT_NO_AUTOMOUNT, STATX_BASIC_STATS, &tmp);
#elif defined(SYS_newfstatat)
	auto ret = do_cp_syscall(SYS_newfstatat, fd, path, statbuf, flags | AT_NO_AUTOMOUNT);
#else
	auto ret = do_cp_syscall(SYS_fstatat64, fd, path, statbuf, flags | AT_NO_AUTOMOUNT);
#endif
	if (int e = sc_error(ret); e)
		return e;

#if __INTPTR_WIDTH__ == 32
	statbuf->st_dev = __mlibc_dev_makedev(tmp.stx_dev_major, tmp.stx_dev_minor);
	statbuf->st_rdev = __mlibc_dev_makedev(tmp.stx_rdev_major, tmp.stx_rdev_minor);
	statbuf->st_ino = tmp.stx_ino;
	statbuf->st_mode = tmp.stx_mode;
	statbuf->st_nlink = tmp.stx_nlink;
	statbuf->st_uid = tmp.stx_uid;
	statbuf->st_gid = tmp.stx_gid;
	statbuf->st_atim = {tmp.stx_atime.tv_sec, static_cast<suseconds_t>(tmp.stx_atime.tv_nsec)};
	statbuf->st_mtim = {tmp.stx_mtime.tv_sec, static_cast<suseconds_t>(tmp.stx_mtime.tv_nsec)};
	statbuf->st_ctim = {tmp.stx_ctime.tv_sec, static_cast<suseconds_t>(tmp.stx_ctime.tv_nsec)};
	statbuf->st_size = tmp.stx_size;
	statbuf->st_blocks = tmp.stx_blocks;
	statbuf->st_blksize = tmp.stx_blksize;
#endif

	return 0;
}

int Sysdeps<VmMap>::operator()(void *hint, size_t size, int prot, int flags,
		int fd, off_t offset, void **window) {
	if(offset % 4096)
		return EINVAL;
	if(size >= PTRDIFF_MAX)
		return ENOMEM;
#if defined(SYS_mmap2)
	auto ret = do_syscall(SYS_mmap2, hint, size, prot, flags, fd, offset/4096);
#else
	auto ret = do_syscall(SYS_mmap, hint, size, prot, flags, fd, offset);
#endif
	// TODO: musl fixes up EPERM errors from the kernel.
	if(int e = sc_error(ret); e)
		return e;
	*window = sc_ptr_result<void>(ret);
	return 0;
}

int Sysdeps<VmUnmap>::operator()(void *pointer, size_t size) {
	auto ret = do_syscall(SYS_munmap, pointer, size);
	if(int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<VmProtect>::operator()(void *pointer, size_t size, int prot) {
	auto ret = do_syscall(SYS_mprotect, pointer, size, prot);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

#if defined(__i386__)
struct user_desc {
	unsigned int entry_number;
	unsigned long base_addr;
	unsigned int limit;
	unsigned int seg_32bit: 1;
	unsigned int contents: 2;
	unsigned int read_exec_only: 1;
	unsigned int limit_in_pages: 1;
	unsigned int seg_not_present: 1;
	unsigned int useable: 1;
};
#elif defined(__m68k__)
extern "C" void *__m68k_read_tp() {
	auto ret = do_syscall(__NR_get_thread_area, 0);
	return (void *)ret;
}
#endif

int Sysdeps<TpSet>::operator()(void *pointer) {
#if defined(__x86_64__)
	auto ret = do_syscall(SYS_arch_prctl, 0x1002 /* ARCH_SET_FS */, pointer);
	if(int e = sc_error(ret); e)
		return e;
#elif defined(__i386__)
	struct user_desc desc = {
		.entry_number = static_cast<unsigned int>(-1),
		.base_addr = uintptr_t(pointer),
		.limit = 0xfffff,
		.seg_32bit = 1,
		.contents = 0,
		.read_exec_only = 0,
		.limit_in_pages = 1,
		.seg_not_present = 0,
		.useable = 1,
	};
	auto ret = do_syscall(SYS_set_thread_area, &desc);
	__ensure(!sc_error(ret));
	asm volatile ("movw %w0, %%gs" : : "q"(desc.entry_number * 8 + 3) :);
#elif defined(__riscv)
	asm volatile ("mv tp, %0" :: "r"(pointer));
#elif defined (__aarch64__)
	asm volatile ("msr tpidr_el0, %0" :: "r"(pointer));
#elif defined (__m68k__)
	auto ret = do_syscall(__NR_set_thread_area, (uintptr_t)pointer);
	if(int e = sc_error(ret); e)
		return e;
#elif defined(__loongarch64)
	asm volatile ("move $tp, %0" :: "r"(pointer));
#elif defined(__powerpc__) && !defined(__powerpc64__)
	asm volatile ("mr 2, %0" :: "r"(pointer) : "r2");
#else
#error "Missing architecture specific code."
#endif
	return 0;
}

#if defined(__riscv)
int Sysdeps<RiscvHwprobe>::operator()(struct riscv_hwprobe *pairs, size_t pair_count, size_t cpusetsize, cpu_set_t *cpus, unsigned int flags) {
	auto ret = do_syscall(SYS_riscv_hwprobe, pairs, pair_count, cpusetsize, cpus, flags);
	if(int e = sc_error(ret); e)
		return -e;
	return sc_int_result<int>(ret);
}
#endif // defined(__riscv)

[[noreturn]]
void Sysdeps<Exit>::operator()(int status) {
	do_syscall(SYS_exit_group, status);
	__builtin_trap();
}

[[noreturn]]
void Sysdeps<ThreadExit>::operator()() {
	do_syscall(SYS_exit, 0);
	__builtin_trap();
}

#if !MLIBC_BUILDING_RTLD
#include <abi-bits/clone-flags.h>

int Sysdeps<Clone>::operator()(void *tp, pid_t *pid_out, void *stack) {
	unsigned long flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND
		| CLONE_THREAD | CLONE_SYSVSEM | CLONE_SETTLS
		| CLONE_PARENT_SETTID;

#if defined(__i386__)
	/* get the entry number, as we don't request a new one here */
	uint32_t gs;
	asm volatile("movw %%gs, %w0" : "=q"(gs));

	auto user_desc = reinterpret_cast<struct user_desc *>(getAllocator().allocate(sizeof(struct user_desc)));

	user_desc->entry_number = (gs & 0xffff) >> 3;
	user_desc->base_addr = uintptr_t(tp);
	user_desc->limit = 0xfffff;
	user_desc->seg_32bit = 1;
	user_desc->contents = 0;
	user_desc->read_exec_only = 0;
	user_desc->limit_in_pages = 1;
	user_desc->seg_not_present = 0;
	user_desc->useable = 1;

	tp = reinterpret_cast<void *>(user_desc);
#endif

	auto ret = __mlibc_spawn_thread(flags, stack, pid_out, nullptr, tp);
	if (ret < 0)
		return ret;

	return 0;
}
#endif // !MLIBC_BUILDING_RTLD

#define FUTEX_WAIT 0
#define FUTEX_WAKE 1

int Sysdeps<FutexWait>::operator()(int *pointer, int expected, const struct timespec *time) {
#if __INTPTR_WIDTH__ == 64
	auto ret = do_cp_syscall(SYS_futex, pointer, FUTEX_WAIT, expected, time);
#else
	auto ret = do_cp_syscall(SYS_futex_time64, pointer, FUTEX_WAIT, expected, time);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<FutexWake>::operator()(int *pointer, bool all) {
#if __INTPTR_WIDTH__ == 64
	auto ret = do_syscall(SYS_futex, pointer, FUTEX_WAKE, all ? INT_MAX : 1);
#else
	auto ret = do_syscall(SYS_futex_time64, pointer, FUTEX_WAKE, all ? INT_MAX : 1);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Open>::operator()(const char *path, int flags, mode_t mode, int *fd) {
#if __INTPTR_WIDTH__ == 32
	flags |= O_LARGEFILE;
#endif
	auto ret = do_cp_syscall(SYS_openat, AT_FDCWD, path, flags, mode);
	if(int e = sc_error(ret); e)
		return e;
	*fd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Flock>::operator()(int fd, int options) {
	auto ret = do_syscall(SYS_flock, fd, options);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<OpenDir>::operator()(const char *path, int *fd) {
	return sysdep<Open>(path, O_DIRECTORY, 0, fd);
}

int Sysdeps<ReadEntries>::operator()(int handle, void *buffer, size_t max_size, size_t *bytes_read) {
	auto ret = do_syscall(SYS_getdents64, handle, buffer, max_size);
	if(int e = sc_error(ret); e)
		return e;
	*bytes_read = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Read>::operator()(int fd, void *buffer, size_t size, ssize_t *bytes_read) {
	auto ret = do_cp_syscall(SYS_read, fd, buffer, size);
	if(int e = sc_error(ret); e)
		return e;
	*bytes_read = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Write>::operator()(int fd, const void *buffer, size_t size, ssize_t *bytes_written) {
	auto ret = do_cp_syscall(SYS_write, fd, buffer, size);
	if(int e = sc_error(ret); e)
		return e;
	if(bytes_written)
		*bytes_written = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Pread>::operator()(int fd, void *buf, size_t n, off_t off, ssize_t *bytes_read) {
#if __INTPTR_WIDTH__ == 32
	auto [lo, hi] = split_syscall64(off);
	struct iovec iov{buf, n};
	// Use preadv here since it's the same for all arches.
	auto ret = do_cp_syscall(SYS_preadv, fd, &iov, 1, lo, hi);
#else
	auto ret = do_cp_syscall(SYS_pread64, fd, buf, n, off);
#endif
	if (int e = sc_error(ret); e)
		return e;
	*bytes_read = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Seek>::operator()(int fd, off_t offset, int whence, off_t *new_offset) {
#if __INTPTR_WIDTH__ == 32
	auto [lo, hi] = split_syscall64(offset);
	auto ret = do_syscall(SYS__llseek, fd, hi, lo, new_offset, whence);
	if(int e = sc_error(ret); e)
		return e;
#else
	auto ret = do_syscall(SYS_lseek, fd, offset, whence);
	if(int e = sc_error(ret); e)
		return e;
	*new_offset = sc_int_result<off_t>(ret);
#endif
	return 0;
}

int Sysdeps<Close>::operator()(int fd) {
	auto ret = do_cp_syscall(SYS_close, fd);
	if(int e = sc_error(ret); e)
		return e;
	return 0;
}

#if __MLIBC_POSIX_OPTION && !MLIBC_BUILDING_RTLD
#define VDSO_SYMBOL(name) (__dlapi_vdsosym(name, nullptr))
#else
#define VDSO_SYMBOL(name) ((void*)nullptr)
#endif

static auto vdso_clock_gettime = reinterpret_cast<int (*)(clockid_t, struct timespec *)>(
#if __INTPTR_WIDTH__ == 64
	VDSO_SYMBOL("__vdso_clock_gettime")
#else
	VDSO_SYMBOL("__vdso_clock_gettime64")
#endif
);

int Sysdeps<ClockGet>::operator()(int clock, time_t *secs, long *nanos) {
	struct timespec tp = {};

	if (vdso_clock_gettime) {
		if (int e = vdso_clock_gettime(clock, &tp); e)
			return -e;
	} else {
#if __INTPTR_WIDTH__ == 64
		auto ret = do_syscall(SYS_clock_gettime, clock, &tp);
#else
		auto ret = do_syscall(SYS_clock_gettime64, clock, &tp);
#endif
		if (int e = sc_error(ret); e)
			return e;
	}

	*secs = tp.tv_sec;
	*nanos = tp.tv_nsec;
	return 0;
}

int Sysdeps<ClockSet>::operator()(int clock, time_t secs, long nanos) {
	struct timespec tp{};
	tp.tv_sec = secs;
	tp.tv_nsec = nanos;
#if __INTPTR_WIDTH__ == 64
	auto ret = do_syscall(SYS_clock_settime, clock, &tp);
#else
	auto ret = do_syscall(SYS_clock_settime64, clock, &tp);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<ClockGetres>::operator()(int clock, time_t *secs, long *nanos) {
	struct timespec tp = {};
#if __INTPTR_WIDTH__ == 64
	auto ret = do_syscall(SYS_clock_getres, clock, &tp);
#else
	auto ret = do_syscall(SYS_clock_getres_time64, clock, &tp);
#endif
	if (int e = sc_error(ret); e)
		return e;
	*secs = tp.tv_sec;
	*nanos = tp.tv_nsec;
	return 0;
}

int Sysdeps<Sleep>::operator()(clockid_t clockid, time_t *secs, long *nanos) {
	struct timespec req = {
		.tv_sec = *secs,
		.tv_nsec = *nanos
	};
	struct timespec rem = {};

#if __INTPTR_WIDTH__ == 64
	auto ret = do_cp_syscall(SYS_clock_nanosleep, clockid, 0, &req, &rem);
#else
	auto ret = do_cp_syscall(SYS_clock_nanosleep_time64, clockid, 0, &req, &rem);
#endif
	if (int e = sc_error(ret); e)
		return e;

	*secs = rem.tv_sec;
	*nanos = rem.tv_nsec;
	return 0;
}

int Sysdeps<Isatty>::operator()(int fd) {
	unsigned short winsizeHack[4];
	auto ret = do_syscall(SYS_ioctl, fd, TIOCGWINSZ, &winsizeHack);
	if (int e = sc_error(ret); e)
		return e;

	return 0;
}

int Sysdeps<Rmdir>::operator()(const char *path) {
	auto ret = do_syscall(SYS_unlinkat, AT_FDCWD, path, AT_REMOVEDIR);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Unlinkat>::operator()(int dfd, const char *path, int flags) {
	auto ret = do_syscall(SYS_unlinkat, dfd, path, flags);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Rename>::operator()(const char *old_path, const char *new_path) {
#ifdef SYS_renameat2
	auto ret = do_syscall(SYS_renameat2, AT_FDCWD, old_path, AT_FDCWD, new_path, 0);
#else
	auto ret = do_syscall(SYS_renameat, AT_FDCWD, old_path, AT_FDCWD, new_path);
#endif /* defined(SYS_renameat2) */
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Sigprocmask>::operator()(int how, const sigset_t *set, sigset_t *old) {
	auto ret = do_syscall(SYS_rt_sigprocmask, how, set, old, NSIG / 8);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

#if !MLIBC_BUILDING_RTLD
int Sysdeps<FdToPath>::operator()(int fd, char **out) {
	frg::string path{getAllocator()};
	frg::output_to(path) << frg::fmt("/proc/self/fd/{}", fd);
	*out = path.data();
	path.detach();
	return 0;
}

# if defined(__i386__) || defined(__x86_64__) || defined(__aarch64__) || defined(__m68k__) \
     || (defined(__powerpc__) && !defined(__powerpc64__))
#  define HAS_SA_RESTORER 1
# elif defined(__riscv) || defined(__loongarch64)
// no restorer member, kernel uses the vDSO trampoline automatically
# else
#  error unhandled architecture
# endif

#if HAS_SA_RESTORER
extern "C" void __mlibc_signal_restore(void);
extern "C" void __mlibc_signal_restore_rt(void);
#endif

int Sysdeps<Sigaction>::operator()(int signum, const struct sigaction *act,
		struct sigaction *oldact) {
	struct ksigaction {
		void (*handler)(int);
		unsigned long flags;
#if HAS_SA_RESTORER
		void (*restorer)(void);
#endif
		uint32_t mask[2];
	};

	struct ksigaction kernel_act, kernel_oldact;
	if (act) {
		kernel_act.handler = act->sa_handler;
		kernel_act.flags = static_cast<unsigned long>(static_cast<unsigned int>(act->sa_flags));
#if HAS_SA_RESTORER
		kernel_act.flags |= SA_RESTORER;
		kernel_act.restorer = (act->sa_flags & SA_SIGINFO) ? __mlibc_signal_restore_rt : __mlibc_signal_restore;
#endif
		memcpy(&kernel_act.mask, &act->sa_mask, sizeof(kernel_act.mask));
	}

	static_assert(sizeof(kernel_act.mask) == 8);

	auto ret = do_syscall(SYS_rt_sigaction, signum, act ?
		&kernel_act : nullptr, oldact ?
		&kernel_oldact : nullptr, sizeof(kernel_act.mask));
	if (int e = sc_error(ret); e)
		return e;

	if (oldact) {
		oldact->sa_handler = kernel_oldact.handler;
		oldact->sa_flags = kernel_oldact.flags;
#if HAS_SA_RESTORER
		oldact->sa_restorer = kernel_oldact.restorer;
#endif
		memcpy(&oldact->sa_mask, &kernel_oldact.mask, sizeof(kernel_oldact.mask));
	}
	return 0;
}
#endif // !MLIBC_BUILDING_RTLD

int Sysdeps<Fork>::operator()(pid_t *child) {
	auto ret = do_syscall(SYS_clone, SIGCHLD, 0);
	if (int e = sc_error(ret); e)
			return e;
	*child = sc_int_result<int>(ret);
	return 0;
}

struct krusage {
	struct koldtimeval {
		long tv_sec;
		long tv_usec;
	};

	explicit operator rusage() const {
		return rusage{
			.ru_utime = {ru_utime.tv_sec, ru_utime.tv_usec},
			.ru_stime = {ru_stime.tv_sec, ru_stime.tv_usec},
			.ru_maxrss = ru_maxrss,
			.ru_ixrss = ru_ixrss,
			.ru_idrss = ru_idrss,
			.ru_isrss = ru_isrss,
			.ru_minflt = ru_minflt,
			.ru_majflt = ru_majflt,
			.ru_nswap = ru_nswap,
			.ru_inblock = ru_inblock,
			.ru_oublock = ru_oublock,
			.ru_msgsnd = ru_msgsnd,
			.ru_msgrcv = ru_msgrcv,
			.ru_nsignals = ru_nsignals,
			.ru_nvcsw = ru_nvcsw,
			.ru_nivcsw = ru_nivcsw
		};
	}

	koldtimeval ru_utime;
	koldtimeval ru_stime;
	long ru_maxrss;
	long ru_ixrss;
	long ru_idrss;
	long ru_isrss;
	long ru_minflt;
	long ru_majflt;
	long ru_nswap;
	long ru_inblock;
	long ru_oublock;
	long ru_msgsnd;
	long ru_msgrcv;
	long ru_nsignals;
	long ru_nvcsw;
	long ru_nivcsw;
};

int Sysdeps<Waitpid>::operator()(pid_t pid, int *status, int flags, struct rusage *ru, pid_t *ret_pid) {
	struct krusage kru{};
	auto ret = do_cp_syscall(SYS_wait4, pid, status, flags, ru ? &kru : nullptr);
	if (int e = sc_error(ret); e)
		return e;
	*ret_pid = sc_int_result<pid_t>(ret);
	if (ru && *ret_pid > 0)
		*ru = rusage(kru);
	return 0;
}

int Sysdeps<Execve>::operator()(const char *path, char *const argv[], char *const envp[]) {
	auto ret = do_syscall(SYS_execve, path, argv, envp);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

void Sysdeps<Yield>::operator()() {
	do_syscall(SYS_sched_yield);
}

pid_t Sysdeps<GetPid>::operator()() {
	auto ret = do_syscall(SYS_getpid);
	// getpid() always succeeds.
	return sc_int_result<pid_t>(ret);
}

int Sysdeps<Kill>::operator()(pid_t pid, int sig) {
	auto ret = do_syscall(SYS_kill, pid, sig);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Tgkill>::operator()(int tgid, int tid, int sig) {
	auto ret = do_syscall(SYS_tgkill, tgid, tid, sig);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

#if !MLIBC_BUILDING_RTLD
#if __MLIBC_POSIX_OPTION
int Sysdeps<Readv>::operator()(int fd, const struct iovec *iovs, int iovc, ssize_t *bytes_read) {
	auto ret = do_cp_syscall(SYS_readv, fd, iovs, iovc);
	if(int e = sc_error(ret); e)
		return e;
	*bytes_read = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Writev>::operator()(int fd, const struct iovec *iovs, int iovc, ssize_t *bytes_written) {
	auto ret = do_cp_syscall(SYS_writev, fd, iovs, iovc);
	if(int e = sc_error(ret); e)
		return e;
	if(bytes_written)
		*bytes_written = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Pwrite>::operator()(int fd, const void *buf, size_t n, off_t off, ssize_t *bytes_written) {
#if __INTPTR_WIDTH__ == 32
	auto [lo, hi] = split_syscall64(off);
	struct iovec iov{const_cast<void *>(buf), n};
	// Use pwritev here since it's the same for all arches.
	auto ret = do_cp_syscall(SYS_pwritev, fd, &iov, 1, lo, hi);
#else
	auto ret = do_cp_syscall(SYS_pwrite64, fd, buf, n, off);
#endif
	if (int e = sc_error(ret); e)
		return e;
	*bytes_written = sc_int_result<ssize_t>(ret);
	return 0;
}

// The kernel takes the offset as two longs (low, high) on all architectures.
int Sysdeps<Preadv>::operator()(int fd, const struct iovec *iovs, int iovc, off_t off, ssize_t *bytes_read) {
	auto ret = do_cp_syscall(SYS_preadv, fd, iovs, iovc, (long)off, (long)((uint64_t)off >> 32));
	if (int e = sc_error(ret); e)
		return e;
	*bytes_read = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Pwritev>::operator()(int fd, const struct iovec *iovs, int iovc, off_t off, ssize_t *bytes_written) {
	auto ret = do_cp_syscall(SYS_pwritev, fd, iovs, iovc, (long)off, (long)((uint64_t)off >> 32));
	if (int e = sc_error(ret); e)
		return e;
	*bytes_written = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Access>::operator()(const char *path, int mode) {
	auto ret = do_syscall(SYS_faccessat, AT_FDCWD, path, mode, 0);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Faccessat>::operator()(int dirfd, const char *pathname, int mode, int flags) {
	auto ret = do_syscall(SYS_faccessat2, dirfd, pathname, mode, flags);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Dup>::operator()(int fd, int flags, int *newfd) {
	__ensure(!flags);
	auto ret = do_cp_syscall(SYS_dup, fd);
	if (int e = sc_error(ret); e)
		return e;
	*newfd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Dup2>::operator()(int fd, int flags, int newfd) {
	auto ret = do_cp_syscall(SYS_dup3, fd, newfd, flags);
	if(int e = sc_error(ret); e)
		return e;
	return 0;
}

// Inspired by musl (src/stat/statvfs.c:28 fixup function)
static void statfs_to_statvfs(struct statfs *from, struct statvfs *to) {
	*to = {
		.f_bsize = from->f_bsize,
		.f_frsize = from->f_frsize ? from->f_frsize : from->f_bsize,
		.f_blocks = from->f_blocks,
		.f_bfree = from->f_bfree,
		.f_bavail = from->f_bavail,
		.f_files = from->f_files,
		.f_ffree = from->f_ffree,
		.f_favail = from->f_ffree,
		.f_fsid = (unsigned long) from->f_fsid.__val[0],
#if __INTPTR_WIDTH__ == 32
		.__f_unused = 0,
#endif
		.f_flag = from->f_flags,
		.f_namemax = from->f_namelen,
		.f_spare = { 0 },
	};
}

int Sysdeps<Statvfs>::operator()(const char *path, struct statvfs *out) {
	struct statfs buf;
	if(auto ret = sysdep<Statfs>(path, &buf); ret != 0) {
		return ret;
	}
	statfs_to_statvfs(&buf, out);
	return 0;
}

int Sysdeps<Fstatvfs>::operator()(int fd, struct statvfs *out) {
	struct statfs buf;
	if(auto ret = sysdep<Fstatfs>(fd, &buf); ret != 0) {
		return ret;
	}
	statfs_to_statvfs(&buf, out);
	return 0;
}

int Sysdeps<Readlink>::operator()(const char *path, void *buf, size_t bufsiz, ssize_t *len) {
	auto ret = do_syscall(SYS_readlinkat, AT_FDCWD, path, buf, bufsiz);
	if (int e = sc_error(ret); e)
		return e;
	*len = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Readlinkat>::operator()(int dirfd, const char *path, void *buffer, size_t max_size, ssize_t *length) {
	auto ret = do_syscall(SYS_readlinkat, dirfd, path, buffer, max_size);
	if (int e = sc_error(ret); e)
		return e;
	*length = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Truncate>::operator()(const char *path, off_t length) {
#if __INTPTR_WIDTH__ == 32
	auto [lo, hi] = split_syscall64_native(length);
	auto ret = do_syscall(SYS_truncate64, path, lo, hi);
#else
	auto ret = do_syscall(SYS_truncate, path, length);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Ftruncate>::operator()(int fd, off_t size) {
#if __INTPTR_WIDTH__ == 32
	auto [lo, hi] = split_syscall64_native(size);
	auto ret = do_syscall(SYS_ftruncate64, fd, lo, hi);
#else
	auto ret = do_syscall(SYS_ftruncate, fd, size);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Fallocate>::operator()(int fd, off_t offset, off_t size) {
#if __INTPTR_WIDTH__ == 32
	auto [off_lo, off_hi] = split_syscall64_native(offset);
	auto [size_lo, size_hi] = split_syscall64_native(size);
	auto ret = do_syscall(SYS_fallocate, fd, 0, off_lo, off_hi, size_lo, size_hi);
#else
	auto ret = do_syscall(SYS_fallocate, fd, 0, offset, size);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Openat>::operator()(int dirfd, const char *path, int flags, mode_t mode, int *fd) {
#if __INTPTR_WIDTH__ == 32
	flags |= O_LARGEFILE;
#endif
	auto ret = do_syscall(SYS_openat, dirfd, path, flags, mode);
	if (int e = sc_error(ret); e)
		return e;
	*fd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Socket>::operator()(int domain, int type, int protocol, int *fd) {
	auto ret = do_syscall(SYS_socket, domain, type, protocol);
	if (int e = sc_error(ret); e)
		return e;
	*fd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<MsgSend>::operator()(int sockfd, const struct msghdr *msg, int flags, ssize_t *length) {
	// Work around ABI mismatches: POSIX requires us to expose some members of a particular type,
	// and Linux kernel ABI is using larger types. Our fix is to add padding members to preserve
	// struct layout and zero them out here.
#if __INTPTR_WIDTH__ == 64
	const_cast<msghdr *>(msg)->__pad0 = 0;
	const_cast<msghdr *>(msg)->__pad1 = 0;

	for (auto cmsg = CMSG_FIRSTHDR(msg); cmsg; cmsg = CMSG_NXTHDR(msg, cmsg))
		cmsg->__pad = 0;
#endif /* __INTPTR_WIDTH__ == 64 */

	auto ret = do_cp_syscall(SYS_sendmsg, sockfd, msg, flags);
	if (int e = sc_error(ret); e)
		return e;
	*length = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Sendto>::operator()(int fd, const void *buffer, size_t size, int flags, const sockaddr *sock_addr, socklen_t addr_length, ssize_t *length) {
	auto ret = do_cp_syscall(SYS_sendto, fd, buffer, size, flags, sock_addr, addr_length);
	if(int e = sc_error(ret); e) {
		return e;
	}
	*length = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<MsgRecv>::operator()(int sockfd, struct msghdr *msg, int flags, ssize_t *length) {
	// Work around ABI mismatches: POSIX requires us to expose some members of a particular type,
	// and Linux kernel ABI is using larger types. Our fix is to add padding members to preserve
	// struct layout and zero them out here.
#if __INTPTR_WIDTH__ == 64
	const_cast<msghdr *>(msg)->__pad0 = 0;
	const_cast<msghdr *>(msg)->__pad1 = 0;
#endif /* __INTPTR_WIDTH__ == 64 */

	auto ret = do_cp_syscall(SYS_recvmsg, sockfd, msg, flags);
	if (int e = sc_error(ret); e)
			return e;
	*length = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Recvfrom>::operator()(int fd, void *buffer, size_t size, int flags, struct sockaddr *sock_addr, socklen_t *addr_length, ssize_t *length) {
	auto ret = do_cp_syscall(SYS_recvfrom, fd, buffer, size, flags, sock_addr, addr_length);
	if(int e = sc_error(ret); e) {
		return e;
	}
	*length = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Listen>::operator()(int fd, int backlog) {
	auto ret = do_syscall(SYS_listen, fd, backlog, 0, 0, 0, 0);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

gid_t Sysdeps<GetGid>::operator()() {
	auto ret = do_syscall(SYS_getgid);
	// getgid() always succeeds.
	return sc_int_result<pid_t>(ret);
}

gid_t Sysdeps<GetEgid>::operator()() {
	auto ret = do_syscall(SYS_getegid);
	// getegid() always succeeds.
	return sc_int_result<pid_t>(ret);
}

uid_t Sysdeps<GetUid>::operator()() {
	auto ret = do_syscall(SYS_getuid);
	// getuid() always succeeds.
	return sc_int_result<pid_t>(ret);
}

uid_t Sysdeps<GetEuid>::operator()() {
	auto ret = do_syscall(SYS_geteuid);
	// geteuid() always succeeds.
	return sc_int_result<pid_t>(ret);
}

pid_t Sysdeps<GetTid>::operator()() {
	auto ret = do_syscall(SYS_gettid);
	// gettid() always succeeds.
	return sc_int_result<pid_t>(ret);
}

pid_t Sysdeps<GetPpid>::operator()() {
	auto ret = do_syscall(SYS_getppid);
	// getppid() always succeeds.
	return sc_int_result<pid_t>(ret);
}

int Sysdeps<GetPgid>::operator()(pid_t pid, pid_t *out) {
	auto ret = do_syscall(SYS_getpgid, pid);
	if (int e = sc_error(ret); e)
		return e;
	*out = sc_int_result<pid_t>(ret);
	return 0;
}

int Sysdeps<SetPgid>::operator()(pid_t pid, pid_t pgid) {
	auto ret = do_syscall(SYS_setpgid, pid, pgid);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<GetSid>::operator()(pid_t pid, pid_t *sid) {
	auto ret = do_syscall(SYS_getsid, pid);
	if (int e = sc_error(ret); e)
		return e;
	*sid = sc_int_result<pid_t>(ret);
	return 0;
}

int Sysdeps<SetUid>::operator()(uid_t uid) {
	auto ret = do_syscall(SYS_setuid, uid);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<SetEuid>::operator()(uid_t euid) {
	return sysdep<SetResuid>(-1, euid, -1);
}

int Sysdeps<SetFsuid>::operator()(uid_t uid, int *out) {
	*out = sc_int_result<int>(do_syscall(SYS_setfsuid, uid));
	return 0;
}

int Sysdeps<SetFsgid>::operator()(gid_t gid, int *out) {
	*out = sc_int_result<int>(do_syscall(SYS_setfsgid, gid));
	return 0;
}

int Sysdeps<SetGid>::operator()(gid_t gid) {
	auto ret = do_syscall(SYS_setgid, gid);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<SetEgid>::operator()(gid_t egid) {
	return sysdep<SetResgid>(-1, egid, -1);
}

int Sysdeps<GetGroups>::operator()(size_t size, gid_t *list, int *retval) {
	auto ret = do_syscall(SYS_getgroups, size, list);
	if (int e = sc_error(ret); e)
		return e;
	*retval = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Fexecve>::operator()(int fd, char *const argv[], char *const envp[]) {
	auto ret = do_syscall(SYS_execveat, fd, "", argv, envp, AT_EMPTY_PATH);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Pselect>::operator()(int nfds, fd_set *readfds, fd_set *writefds,
		fd_set *exceptfds, const struct timespec *timeout, const sigset_t *sigmask, int *num_events) {
	// The Linux kernel sometimes modifies the timeout argument.
	struct timespec local_timeout;
	if(timeout)
		local_timeout = *timeout;

	// The Linux kernel really wants 7 arguments, even tho this is not supported
	// To fix that issue, they use a struct as the last argument.
	// See the man page of pselect and the glibc source code
	struct {
		const sigset_t *sigmask;
		size_t ss_len;
	} data;
	data.sigmask = sigmask;
	data.ss_len = NSIG / 8;

#if __INTPTR_WIDTH__ == 64
	auto ret = do_cp_syscall(SYS_pselect6, nfds, readfds, writefds,
			exceptfds, timeout ? &local_timeout : nullptr, &data);
#else
	auto ret = do_cp_syscall(SYS_pselect6_time64, nfds, readfds, writefds,
			exceptfds, timeout ? &local_timeout : nullptr, &data);
#endif
	if (int e = sc_error(ret); e)
		return e;
	*num_events = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<GetRusage>::operator()(int scope, struct rusage *usage) {
	krusage kru;
	auto ret = do_syscall(SYS_getrusage, scope, &kru);
	if (int e = sc_error(ret); e)
		return e;
	*usage = rusage(kru);
	return 0;
}

int Sysdeps<GetRlimit>::operator()(int resource, struct rlimit *limit) {
	auto ret = do_syscall(SYS_prlimit64, 0, resource, 0, limit);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<SetRlimit>::operator()(int resource, const struct rlimit *limit) {
	auto ret = do_syscall(SYS_prlimit64, 0, resource, limit, 0);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<GetPriority>::operator()(int which, id_t who, int *value) {
	auto ret = do_syscall(SYS_getpriority, which, who);
	if (int e = sc_error(ret); e) {
		return e;
	}
	*value = 20 - sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<SetPriority>::operator()(int which, id_t who, int prio) {
	auto ret = do_syscall(SYS_setpriority, which, who, prio);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

struct ksched_param {
	int sched_priority;
};

int Sysdeps<GetSchedparam>::operator()(void *tcb, int *policy, struct sched_param *param) {
	auto t = reinterpret_cast<Tcb *>(tcb);

	if(!t->tid) {
		return ESRCH;
	} else if (!param) {
		return EINVAL;
	}

	struct ksched_param p = {};
	auto ret_param = do_syscall(SYS_sched_getparam, t->tid, &p);
	if (int e = sc_error(ret_param); e)
		return e;
	param->sched_priority = p.sched_priority;

	auto ret_sched = do_syscall(SYS_sched_getscheduler, t->tid);
	if (int e = sc_error(ret_sched); e)
		return e;
	*policy = sc_int_result<int>(ret_sched);

	return 0;
}

int Sysdeps<SetSchedparam>::operator()(void *tcb, int policy, const struct sched_param *param) {
	auto t = reinterpret_cast<Tcb *>(tcb);

	if(!t->tid) {
		return ESRCH;
	} else if (!param) {
		return EINVAL;
	}

	struct ksched_param p = {
		.sched_priority = param->sched_priority
	};
	auto ret = do_syscall(SYS_sched_setscheduler, t->tid, policy, &p);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<GetScheduler>::operator()(pid_t pid, int *sched) {
	auto ret = do_syscall(SYS_sched_getscheduler, pid);
	if (int e = sc_error(ret); e)
		return e;
	*sched = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<SetScheduler>::operator()(pid_t pid, int policy, const struct sched_param *param) {
	auto ret = do_syscall(SYS_sched_setscheduler, pid, policy, param);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<GetParam>::operator()(pid_t pid, struct sched_param *param) {
	auto ret = do_syscall(SYS_sched_getparam, pid, param);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<SetParam>::operator()(pid_t pid, const struct sched_param *param) {
	auto ret = do_syscall(SYS_sched_setparam, pid, param);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<GetMaxPriority>::operator()(int policy, int *out) {
	auto ret = do_syscall(SYS_sched_get_priority_max, policy);
	if (int e = sc_error(ret); e)
		return e;
	*out = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<GetMinPriority>::operator()(int policy, int *out) {
	auto ret = do_syscall(SYS_sched_get_priority_min, policy);
	if (int e = sc_error(ret); e)
		return e;
	*out = sc_int_result<int>(ret);

	return 0;
}

int Sysdeps<GetCwd>::operator()(char *buf, size_t size) {
	auto ret = do_syscall(SYS_getcwd, buf, size);
	if (int e = sc_error(ret); e) {
		return e;
	}
	return 0;
}

int Sysdeps<Chdir>::operator()(const char *path) {
	auto ret = do_syscall(SYS_chdir, path);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Fchdir>::operator()(int fd) {
	auto ret = do_syscall(SYS_fchdir, fd);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Chroot>::operator()(const char *path) {
	auto ret = do_syscall(SYS_chroot, path);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Mkdir>::operator()(const char *path, mode_t mode) {
	auto ret = do_syscall(SYS_mkdirat, AT_FDCWD, path, mode);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}


int Sysdeps<Mkdirat>::operator()(int dirfd, const char *path, mode_t mode) {
	auto ret = do_syscall(SYS_mkdirat, dirfd, path, mode);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Link>::operator()(const char *old_path, const char *new_path) {
#ifdef SYS_link
	auto ret = do_syscall(SYS_link, old_path, new_path);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
#else
	return sysdep<Linkat>(AT_FDCWD, old_path, AT_FDCWD, new_path, 0);
#endif
}

int Sysdeps<Linkat>::operator()(int olddirfd, const char *old_path, int newdirfd, const char *new_path, int flags) {
	auto ret = do_syscall(SYS_linkat, olddirfd, old_path, newdirfd, new_path, flags);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Symlink>::operator()(const char *target_path, const char *link_path) {
	auto ret = do_syscall(SYS_symlinkat, target_path, AT_FDCWD, link_path);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Symlinkat>::operator()(const char *target_path, int dirfd, const char *link_path) {
	auto ret = do_syscall(SYS_symlinkat, target_path, dirfd, link_path);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Renameat>::operator()(int old_dirfd, const char *old_path, int new_dirfd, const char *new_path) {
#ifdef SYS_renameat2
	auto ret = do_syscall(SYS_renameat2, old_dirfd, old_path, new_dirfd, new_path, 0);
#else
	auto ret = do_syscall(SYS_renameat, old_dirfd, old_path, new_dirfd, new_path);
#endif /* defined(SYS_renameat2) */
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Fcntl>::operator()(int fd, int cmd, va_list args, int *result) {
	auto arg = va_arg(args, unsigned long);
	// TODO: the api for linux differs for each command so fcntl()s might fail with -EINVAL
	// we should implement all the different fcntl()s
	// TODO(geert): only some fcntl()s can fail with -EINTR, making do_cp_syscall useless
	// on most fcntls(). Another reason to handle different fcntl()s seperately.
	auto ret = do_cp_syscall(SYS_fcntl, fd, cmd, arg);
	if (int e = sc_error(ret); e)
		return e;
	*result = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Ttyname>::operator()(int fd, char *buf, size_t size) {
	if (int e = sysdep<Isatty>(fd); e)
		return e;

	frg::string<MemoryAllocator> str {getAllocator()};
	frg::output_to(str) << frg::fmt("/proc/self/fd/{}", fd);

	ssize_t l;
	if (int e = sysdep<Readlink>(str.data(), buf, size, &l); e)
		return e;

	if ((size_t)l >= size)
		return ERANGE;

	buf[l] = '\0';
	struct stat st1, st2;

	if (int e1 = sysdep<Stat>(fsfd_target::path, -1, buf, 0, &st1),
		e2 = sysdep<Stat>(fsfd_target::fd, fd, "", 0, &st2);
		e1 || e2)
		return e1 ? e1 : e2;

	if (st1.st_dev != st2.st_dev || st1.st_ino != st2.st_ino)
		return ENODEV;

	return 0;
}

int Sysdeps<Fadvise>::operator()(int fd, off_t offset, off_t length, int advice) {
#if __INTPTR_WIDTH__ == 32
	auto [off_lo, off_hi] = split_syscall64_native(offset);
	auto [len_lo, len_hi] = split_syscall64_native(length);
	auto ret = do_syscall(SYS_fadvise64_64, fd, off_lo, off_hi, len_lo, len_hi, advice);
#else
	auto ret = do_syscall(SYS_fadvise64, fd, offset, length, advice);
#endif
	if(int e = sc_error(ret); e)
		return e;
	return 0;
}

void Sysdeps<Sync>::operator()() {
	do_syscall(SYS_sync);
}

int Sysdeps<Fsync>::operator()(int fd) {
	auto ret = do_cp_syscall(SYS_fsync, fd);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Fdatasync>::operator()(int fd) {
	auto ret = do_cp_syscall(SYS_fdatasync, fd);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Chmod>::operator()(const char *pathname, mode_t mode) {
	auto ret = do_cp_syscall(SYS_fchmodat, AT_FDCWD, pathname, mode);
	if(int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Fchmod>::operator()(int fd, mode_t mode) {
	auto ret = do_cp_syscall(SYS_fchmod, fd, mode);
	if(int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Fchmodat>::operator()(int fd, const char *pathname, mode_t mode, int flags) {
	auto ret = do_cp_syscall(SYS_fchmodat2, fd, pathname, mode, flags);
	if(int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Utimensat>::operator()(int dirfd, const char *pathname, const struct timespec times[2], int flags) {
#if __INTPTR_WIDTH__ == 64
	auto ret = do_cp_syscall(SYS_utimensat, dirfd, pathname, times, flags);
#else
	auto ret = do_cp_syscall(SYS_utimensat_time64, dirfd, pathname, times, flags);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Mlock>::operator()(const void *addr, size_t length) {
	auto ret = do_syscall(SYS_mlock, addr, length);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Munlock>::operator()(const void *addr, size_t length) {
	auto ret = do_syscall(SYS_munlock, addr, length);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Mlockall>::operator()(int flags) {
	auto ret = do_syscall(SYS_mlockall, flags);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Munlockall>::operator()() {
	auto ret = do_syscall(SYS_munlockall);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Mincore>::operator()(void *addr, size_t length, unsigned char *vec) {
	auto ret = do_syscall(SYS_mincore, addr, length, vec);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<VmRemap>::operator()(void *pointer, size_t size, size_t new_size, int flags, void *new_address, void **window) {
	auto ret = do_syscall(SYS_mremap, pointer, size, new_size, flags, new_address);
	// TODO: musl fixes up EPERM errors from the kernel.
	if(int e = sc_error(ret); e)
		return e;
	*window = sc_ptr_result<void>(ret);
	return 0;
}

int Sysdeps<SetSid>::operator()(pid_t *sid) {
	auto ret = do_syscall(SYS_setsid);
	if (int e = sc_error(ret); e)
		return e;
	*sid = sc_int_result<pid_t>(ret);
	return 0;
}

int Sysdeps<Tcgetattr>::operator()(int fd, struct termios *attr) {
	auto ret = do_syscall(SYS_ioctl, fd, TCGETS, attr);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Tcsetattr>::operator()(int fd, int optional_action, const struct termios *attr) {
	int req;

	switch (optional_action) {
		case TCSANOW: req = TCSETS; break;
		case TCSADRAIN: req = TCSETSW; break;
		case TCSAFLUSH: req = TCSETSF; break;
		default: return EINVAL;
	}

	auto ret = do_syscall(SYS_ioctl, fd, req, attr);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Tcsendbreak>::operator()(int fd, int) {
	auto ret = do_syscall(SYS_ioctl, fd, TCSBRK, 0);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Tcflow>::operator()(int fd, int action) {
	auto ret = do_syscall(SYS_ioctl, fd, TCXONC, action);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Tcflush>::operator()(int fd, int queue) {
	auto ret = do_syscall(SYS_ioctl, fd, TCFLSH, queue);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Tcdrain>::operator()(int fd) {
	auto ret = do_cp_syscall(SYS_ioctl, fd, TCSBRK, 1);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Tcgetwinsize>::operator()(int fd, struct winsize *winsz) {
	auto ret = do_syscall(SYS_ioctl, fd, TIOCGWINSZ, winsz);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Tcsetwinsize>::operator()(int fd, const struct winsize *winsz) {
	auto ret = do_syscall(SYS_ioctl, fd, TIOCSWINSZ, winsz);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Pipe>::operator()(int *fds, int flags) {
	auto ret = do_syscall(SYS_pipe2, fds, flags);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Socketpair>::operator()(int domain, int type_and_flags, int proto, int *fds) {
	auto ret = do_syscall(SYS_socketpair, domain, type_and_flags, proto, fds, 0, 0);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Poll>::operator()(struct pollfd *fds, nfds_t count, int timeout, int *num_events) {
	struct timespec tm;
	tm.tv_sec = timeout / 1000;
	tm.tv_nsec = timeout % 1000 * 1000000;
#if __INTPTR_WIDTH__ == 64
	auto ret = do_cp_syscall(SYS_ppoll, fds, count, timeout >= 0 ? &tm : nullptr, 0, NSIG / 8);
#else
	auto ret = do_cp_syscall(SYS_ppoll_time64, fds, count, timeout >= 0 ? &tm : nullptr, 0, NSIG / 8);
#endif
	if (int e = sc_error(ret); e)
		return e;
	*num_events = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Ppoll>::operator()(struct pollfd *fds, nfds_t count, const struct timespec *ts, const sigset_t *mask, int *num_events) {
#if __INTPTR_WIDTH__ == 64
	auto ret = do_cp_syscall(SYS_ppoll, fds, count, ts, mask, NSIG / 8);
#else
	auto ret = do_cp_syscall(SYS_ppoll_time64, fds, count, ts, mask, NSIG / 8);
#endif
	if (int e = sc_error(ret); e)
		return e;
	*num_events = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Ioctl>::operator()(int fd, unsigned long request, void *arg, int *result) {
	auto ret = do_syscall(SYS_ioctl, fd, request, arg);
	if (int e = sc_error(ret); e)
		return e;
	if (result)
		*result = sc_int_result<unsigned long>(ret);
	return 0;
}

int Sysdeps<GetSockopt>::operator()(int fd, int layer, int number, void *__restrict buffer, socklen_t *__restrict size) {
	auto ret = do_syscall(SYS_getsockopt, fd, layer, number, buffer, size, 0);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<SetSockopt>::operator()(int fd, int layer, int number, const void *buffer, socklen_t size) {
	int64_t ktimeval[2];
	if (layer == SOL_SOCKET && (number == SO_RCVTIMEO || number == SO_SNDTIMEO)) {
		if (size < sizeof(timeval))
			return EINVAL;
		if (!buffer)
			return EFAULT;
		auto tv = reinterpret_cast<const timeval *>(buffer);
		ktimeval[0] = tv->tv_sec;
		ktimeval[1] = tv->tv_usec;
		buffer = &ktimeval;
	}

	auto ret = do_syscall(SYS_setsockopt, fd, layer, number, buffer, size, 0);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Shutdown>::operator()(int sockfd, int how) {
	auto ret = do_syscall(SYS_shutdown, sockfd, how);
	if (int e = sc_error(ret); e) {
		return e;
	}
	return 0;
}

int Sysdeps<Sockatmark>::operator()(int sockfd, int *out) {
	auto ret = do_syscall(SYS_ioctl, sockfd, SIOCATMARK, out);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Sigtimedwait>::operator()(const sigset_t *__restrict set, siginfo_t *__restrict info, const struct timespec *__restrict timeout, int *out_signal) {
#if __INTPTR_WIDTH__ == 64
	auto ret = do_cp_syscall(SYS_rt_sigtimedwait, set, info, timeout, NSIG / 8);
#else
	auto ret = do_cp_syscall(SYS_rt_sigtimedwait_time64, set, info, timeout, NSIG / 8);
#endif

	if (int e = sc_error(ret); e)
		return e;

	*out_signal = sc_int_result<int>(ret);

	return 0;
}

int Sysdeps<Accept>::operator()(int fd, int *newfd, struct sockaddr *addr_ptr, socklen_t *addr_length, int flags) {
	auto ret = do_cp_syscall(SYS_accept4, fd, addr_ptr, addr_length, flags);
	if (int e = sc_error(ret); e)
		return e;
	*newfd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Bind>::operator()(int fd, const struct sockaddr *addr_ptr, socklen_t addr_length) {
	auto ret = do_syscall(SYS_bind, fd, addr_ptr, addr_length, 0, 0, 0);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Connect>::operator()(int sockfd, const struct sockaddr *addr, socklen_t addrlen) {
	auto ret = do_cp_syscall(SYS_connect, sockfd, addr, addrlen);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Sockname>::operator()(int fd, struct sockaddr *addr_ptr, socklen_t max_addr_length,
		socklen_t *actual_length) {
	auto ret = do_syscall(SYS_getsockname, fd, addr_ptr, &max_addr_length);
	if (int e = sc_error(ret); e)
		return e;
	*actual_length = max_addr_length;
	return 0;
}

int Sysdeps<Peername>::operator()(int fd, struct sockaddr *addr_ptr, socklen_t max_addr_length,
		socklen_t *actual_length) {
	auto ret = do_syscall(SYS_getpeername, fd, addr_ptr, &max_addr_length);
	if (int e = sc_error(ret); e)
		return e;
	*actual_length = max_addr_length;
	return 0;
}

int Sysdeps<GetHostname>::operator()(char *buf, size_t bufsize) {
	struct utsname uname_buf;
	if (auto e = sysdep<Uname>(&uname_buf); e)
		return e;

	auto node_len = strlen(uname_buf.nodename);
	if (node_len >= bufsize)
		return ENAMETOOLONG;

	memcpy(buf, uname_buf.nodename, node_len);
	buf[node_len] = '\0';
	return 0;
}

int Sysdeps<SetHostname>::operator()(const char *buffer, size_t bufsize) {
	auto ret = do_syscall(SYS_sethostname, buffer, bufsize);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<GetDomainname>::operator()(char *buf, size_t bufsize) {
	struct utsname uname_buf;
	if (auto e = sysdep<Uname>(&uname_buf); e)
		return e;

#if defined(_GNU_SOURCE)
	const char *domainname = uname_buf.domainname;
#else
	const char *domainname = uname_buf.__domainname;
#endif
	auto domain_len = strlen(domainname);
	if (domain_len >= bufsize)
		return EINVAL;

	memcpy(buf, domainname, domain_len);
	buf[domain_len] = '\0';
	return 0;
}

int Sysdeps<SetDomainname>::operator()(const char *buffer, size_t bufsize) {
	auto ret = do_syscall(SYS_setdomainname, buffer, bufsize);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Mkfifoat>::operator()(int dirfd, const char *path, mode_t mode) {
	return sysdep<Mknodat>(dirfd, path, mode | S_IFIFO, 0);
}

int Sysdeps<GetEntropy>::operator()(void *buffer, size_t length) {
	auto ret = do_syscall(SYS_getrandom, buffer, length, 0);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Mknodat>::operator()(int dirfd, const char *path, int mode, int dev) {
	auto ret = do_syscall(SYS_mknodat, dirfd, path, mode, dev);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Umask>::operator()(mode_t mode, mode_t *old) {
	auto ret = do_syscall(SYS_umask, mode);
	if (int e = sc_error(ret); e)
		return e;
	*old = sc_int_result<mode_t>(ret);
	return 0;
}

extern "C" const char __mlibc_syscall_begin[1];
extern "C" const char __mlibc_syscall_end[1];

#if defined(__riscv)
// Disable UBSan here to work around qemu-user misaligning ucontext_t.
// https://github.com/qemu/qemu/blob/2bf40d0841b942e7ba12953d515e62a436f0af84/linux-user/riscv/signal.c#L68-L69
[[gnu::no_sanitize("undefined")]]
#endif
int Sysdeps<BeforeCancellableSyscall>::operator()(ucontext_t *uct) {
#if defined(__x86_64__)
	auto pc = reinterpret_cast<void*>(uct->uc_mcontext.gregs[REG_RIP]);
#elif defined(__i386__)
	auto pc = reinterpret_cast<void*>(uct->uc_mcontext.gregs[REG_EIP]);
#elif defined(__riscv)
	auto pc = reinterpret_cast<void*>(uct->uc_mcontext.gregs[REG_PC]);
#elif defined(__aarch64__)
	auto pc = reinterpret_cast<void*>(uct->uc_mcontext.pc);
#elif defined(__m68k__)
	auto pc = reinterpret_cast<void*>(uct->uc_mcontext.gregs[R_PC]);
#elif defined(__loongarch64)
	auto pc = reinterpret_cast<void*>(uct->uc_mcontext.pc);
#elif defined(__powerpc__) && !defined(__powerpc64__)
	auto pc = reinterpret_cast<void*>(uct->uc_mcontext.uc_regs->gregs[PT_NIP]);
#else
#error "Missing architecture specific code."
#endif
	// A PC at __mlibc_syscall_end means that the syscall has already returned and may have had
	// side effects, so we must not act on the cancellation here. If it returned EINTR instead,
	// do_cp_syscall() will act on the cancellation once we return from the signal handler.
	if (pc < __mlibc_syscall_begin || pc >= __mlibc_syscall_end)
		return 0;
	return 1;
}

int Sysdeps<Fchownat>::operator()(int dirfd, const char *pathname, uid_t owner, gid_t group, int flags) {
	auto ret = do_cp_syscall(SYS_fchownat, dirfd, pathname, owner, group, flags);
	if(int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Sigaltstack>::operator()(const stack_t *ss, stack_t *oss) {
	auto ret = do_syscall(SYS_sigaltstack, ss, oss);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Sigsuspend>::operator()(const sigset_t *set) {
	auto ret = do_cp_syscall(SYS_rt_sigsuspend, set, NSIG / 8);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Sigpending>::operator()(sigset_t *set) {
	auto ret = do_syscall(SYS_rt_sigpending, set, NSIG / 8);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

#if !defined(MLIBC_BUILDING_RTLD)
int Sysdeps<Sigqueue>::operator()(pid_t pid, int sig, const union sigval val) {
	siginfo_t si;
	memset(&si, 0, sizeof(si));
	si.si_signo = sig;
	si.si_code = SI_QUEUE;
	si.si_value = val;
	si.si_uid = Sysdeps<GetUid>::operator()();
	si.si_pid = Sysdeps<GetPid>::operator()();

	auto ret = do_syscall(SYS_rt_sigqueueinfo, pid, sig, &si);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}
#endif // !defined(MLIBC_BUILDING_RTLD)

int Sysdeps<SetGroups>::operator()(size_t size, const gid_t *list) {
	auto ret = do_syscall(SYS_setgroups, size, list);
	if(int e = sc_error(ret); e) {
		return e;
	}
	return 0;
}

int Sysdeps<MemfdCreate>::operator()(const char *name, int flags, int *fd) {
	auto ret = do_syscall(SYS_memfd_create, name, flags);
	if (int e = sc_error(ret); e)
		return e;
	*fd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Madvise>::operator()(void *addr, size_t length, int advice) {
	auto ret = do_syscall(SYS_madvise, addr, length, advice);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<PosixMadvise>::operator()(void *addr, size_t length, int advice) {
	if(advice == POSIX_MADV_DONTNEED) {
		// POSIX_MADV_DONTNEED is a no-op in both glibc and musl.
		return 0;
	}
	switch(advice) {
	case POSIX_MADV_NORMAL:
		advice = MADV_NORMAL;
		break;
	case POSIX_MADV_RANDOM:
		advice = MADV_RANDOM;
		break;
	case POSIX_MADV_SEQUENTIAL:
		advice = MADV_SEQUENTIAL;
		break;
	case POSIX_MADV_WILLNEED:
		advice = MADV_WILLNEED;
		break;
	default:
		return EINVAL;
	}
	return sysdep<Madvise>(addr, length, advice);
}

int Sysdeps<Msync>::operator()(void *addr, size_t length, int flags) {
	auto ret = do_cp_syscall(SYS_msync, addr, length, flags);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<SetItimer>::operator()(int which, const struct itimerval *new_value, struct itimerval *old_value) {
#if __INTPTR_WIDTH__ == 32
	if (!new_value)
		return EFAULT;
	if (new_value->it_interval.tv_sec > INT32_MAX || new_value->it_value.tv_sec > INT32_MAX)
		return EOVERFLOW;

	struct ktimeval32 {
		int32_t tv_sec;
		int32_t tv_usec;
	};

	struct itimerval32 {
		ktimeval32 it_interval;
		ktimeval32 it_value;
	};

	itimerval32 new_value32{
		.it_interval = {static_cast<int32_t>(new_value->it_interval.tv_sec), static_cast<int32_t>(new_value->it_interval.tv_usec)},
		.it_value = {static_cast<int32_t>(new_value->it_value.tv_sec), static_cast<int32_t>(new_value->it_value.tv_usec)},
	};

	itimerval32 old_value32;

	auto ret = do_syscall(SYS_setitimer, which, &new_value32, &old_value32);
	if (int e = sc_error(ret); e)
		return e;

	if (old_value) {
		old_value->it_interval = {
			static_cast<time_t>(old_value32.it_interval.tv_sec),
			static_cast<suseconds_t>(old_value32.it_interval.tv_usec)
		};
		old_value->it_value = {
			static_cast<time_t>(old_value32.it_value.tv_sec),
			static_cast<suseconds_t>(old_value32.it_value.tv_usec)
		};
	}
#else
	auto ret = do_syscall(SYS_setitimer, which, new_value, old_value);
	if (int e = sc_error(ret); e)
		return e;
#endif
	return 0;
}

/* Linux' uapi does some weird union stuff in place of `sigev_tid`, which we conveniently ignore */
struct linux_uapi_sigevent {
	union sigval sigev_value;
	int sigev_signo;
	int sigev_notify;
	int sigev_tid;
};

namespace {

bool timerThreadInit = false;

struct PosixTimerContext {
	int setupSem = 0;
	int workerSem = 0;
	sigevent *sigev;
};

void timer_handle(int, siginfo_t *, void *) {
}

void *timer_setup(void *arg) {
	auto ctx = reinterpret_cast<PosixTimerContext *>(arg);

	sigset_t set{};
	sigaddset(&set, SIGTIMER);

	// wait for parent setup to be complete
	while(__atomic_load_n(&ctx->setupSem, __ATOMIC_RELAXED) == 0);
	pthread_testcancel();

	// copy out the function and argument, as the lifetime of the context ends with
	// incrementing workerSem
	auto notify = ctx->sigev->sigev_notify_function;
	union sigval val = ctx->sigev->sigev_value;

	// notify the parent that the context can be dropped
	__atomic_store_n(&ctx->workerSem, 1, __ATOMIC_RELEASE);

	siginfo_t si{};
	int signo;

	while(true) {
		while(sysdep<Sigtimedwait>(&set, &si, nullptr, &signo));
		if(si.si_code == SI_TIMER && signo == SIGTIMER)
			notify(val);
		pthread_testcancel();
	}

	return nullptr;
}

} // namespace

int Sysdeps<TimerCreate>::operator()(clockid_t clk, struct sigevent *__restrict evp, timer_t *__restrict res) {
	struct linux_uapi_sigevent ksev;
	struct linux_uapi_sigevent *ksevp = nullptr;
	int timer_id;

	switch(evp ? evp->sigev_notify : SIGEV_SIGNAL) {
		case SIGEV_NONE:
		case SIGEV_SIGNAL:
		case SIGEV_THREAD_ID: {
			if(evp) {
				ksev.sigev_value = evp->sigev_value;
				ksev.sigev_signo = evp->sigev_signo;
				ksev.sigev_notify = evp->sigev_notify;
				ksev.sigev_tid = (evp && evp->sigev_notify == SIGEV_THREAD_ID) ? evp->sigev_notify_thread_id : 0;
				ksevp = &ksev;
			}

			auto ret = do_syscall(SYS_timer_create, clk, ksevp, &timer_id);
			if (int e = sc_error(ret); e) {
				return e;
			}
			*res = (void *) (intptr_t) timer_id;
			break;
		}
		case SIGEV_THREAD: {
			if(!timerThreadInit) {
				struct sigaction sa{};
				sa.sa_flags = SA_SIGINFO | SA_RESTART;
				sa.sa_sigaction = timer_handle;
				sysdep<Sigaction>(SIGTIMER, &sa, nullptr);
				timerThreadInit = true;
			}

			pthread_attr_t attr;
			pthread_attr_init(&attr);

			frg::scope_exit destroy_attr{[&] { pthread_attr_destroy(&attr); }};

			if (evp->sigev_notify_attributes) {
				auto to_attr = __mlibc_threadattr::from(&attr);
				auto from_attr = __mlibc_threadattr::from(evp->sigev_notify_attributes);
				if (to_attr && from_attr) {
					*to_attr = *from_attr;
				}
			}

			int ret = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
			if(ret)
				return ret;

			PosixTimerContext context{};
			context.sigev = evp;

			// mask for all signals except the libc-reserved RT signal range
			sigset_t mask = {
				#if ULONG_MAX == 0xFFFF'FFFF
					0x7FFF'FFFF, 0xFFFF'FFFC
				#else
					0xFFFF'FFFC'7FFF'FFFF
				#endif
			};
			// but also mask SIGTIMER
			sigaddset(&mask, SIGTIMER);
			sigset_t original_set;
			do_syscall(SYS_rt_sigprocmask, SIG_BLOCK, &mask, &original_set, _NSIG / 8);

			pthread_t pthread;
			ret = pthread_create(&pthread, &attr, timer_setup, &context);

			// restore previous signal mask
			do_syscall(SYS_rt_sigprocmask, SIG_SETMASK, &original_set, 0, _NSIG / 8);

			if(ret)
				return ret;

			auto tid = reinterpret_cast<Tcb*>(pthread)->tid;

			linux_uapi_sigevent sigev{
				.sigev_value = { .sival_ptr = nullptr },
				.sigev_signo = SIGTIMER,
				.sigev_notify = SIGEV_THREAD_ID,
				.sigev_tid = tid,
			};
			ksevp = &sigev;

			auto syscallret = do_syscall(SYS_timer_create, clk, ksevp, &timer_id);
			if (int e = sc_error(syscallret); e) {
				pthread_cancel(pthread);
				__atomic_store_n(&context.setupSem, 1, __ATOMIC_RELEASE);
				return e;
			}

			// notify worker that setup is complete
			__atomic_store_n(&context.setupSem, 1, __ATOMIC_RELEASE);
			// await worker setup to let the context go out of scope
			while(__atomic_load_n(&context.workerSem, __ATOMIC_RELAXED) == 0);

			*res = (void *) (intptr_t) timer_id;
			break;
		}
		default:
			return EINVAL;
	}

	return 0;
}

int Sysdeps<TimerSettime>::operator()(timer_t t, int flags, const struct itimerspec *__restrict val, struct itimerspec *__restrict old) {
#if __INTPTR_WIDTH__ == 64
	auto ret = do_syscall(SYS_timer_settime, t, flags, val, old);
#else
	auto ret = do_syscall(SYS_timer_settime64, t, flags, val, old);
#endif
	if (int e = sc_error(ret); e) {
		return e;
	}
	return 0;
}

int Sysdeps<TimerGettime>::operator()(timer_t t, struct itimerspec *val) {
#if __INTPTR_WIDTH__ == 64
	auto ret = do_syscall(SYS_timer_gettime, t, val);
#else
	auto ret = do_syscall(SYS_timer_gettime64, t, val);
#endif
	if (int e = sc_error(ret); e)
		return e;

	return 0;
}

int Sysdeps<TimerDelete>::operator()(timer_t t) {
	__ensure((intptr_t) t >= 0);
	auto ret = do_syscall(SYS_timer_delete, t);
	if (int e = sc_error(ret); e) {
		return e;
	}
	return 0;
}

int Sysdeps<TimerGetoverrun>::operator()(timer_t t, int *out) {
	auto ret = do_syscall(SYS_timer_getoverrun, t);
	if (int e = sc_error(ret); e)
		return e;

	*out = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Times>::operator()(struct tms *tms, clock_t *out) {
	auto ret = do_syscall(SYS_times, tms);
	if (int e = sc_error(ret); e)
		return e;
	*out = sc_int_result<long>(ret);
	return 0;
}

int Sysdeps<Uname>::operator()(struct utsname *buf) {
	auto ret = do_syscall(SYS_uname, buf);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Pause>::operator()() {
#ifdef SYS_pause
	auto ret = do_cp_syscall(SYS_pause);
#elif defined(SYS_ppoll_time64)
	auto ret = do_cp_syscall(SYS_ppoll_time64, 0, 0, 0, 0);
#else
	auto ret = do_cp_syscall(SYS_ppoll, 0, 0, 0, 0);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return EINTR;
}

int Sysdeps<SetResuid>::operator()(uid_t ruid, uid_t euid, uid_t suid) {
	auto ret = do_syscall(SYS_setresuid, ruid, euid, suid);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<SetResgid>::operator()(gid_t rgid, gid_t egid, gid_t sgid) {
	auto ret = do_syscall(SYS_setresgid, rgid, egid, sgid);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<GetResuid>::operator()(uid_t *ruid, uid_t *euid, uid_t *suid) {
	auto ret = do_syscall(SYS_getresuid, ruid, euid, suid);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<GetResgid>::operator()(gid_t *rgid, gid_t *egid, gid_t *sgid) {
	auto ret = do_syscall(SYS_getresgid, rgid, egid, sgid);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<SetReuid>::operator()(uid_t ruid, uid_t euid) {
	auto ret = do_syscall(SYS_setreuid, ruid, euid);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<SetRegid>::operator()(gid_t rgid, gid_t egid) {
	auto ret = do_syscall(SYS_setregid, rgid, egid);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<GetLoginR>::operator()(char *name, size_t name_len) {
	int cs = 0;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);

	int fd;
	if(sysdep<Open>("/proc/self/loginuid", O_RDONLY, 0, &fd))
		return EINVAL;

	long uid;

	{
		frg::scope_exit closeFile{[&] {
			sysdep<Close>(fd);
		}};

		char buf[12];
		ssize_t bytes_read = 0;
		if(int e = sysdep<Read>(fd, buf, sizeof(buf), &bytes_read); e || !bytes_read)
			return EINVAL;

		char *uid_end = nullptr;
		uid = strtol(buf, &uid_end, 10);
		if (uid_end == buf || uid < 0)
			return EINVAL;
	}

	pthread_setcancelstate(cs, nullptr);

	struct passwd pwd;
	struct passwd *tpwd;
	char pwbuf[1024];
	if (getpwuid_r(uid, &pwd, pwbuf, sizeof(pwbuf), &tpwd) || tpwd == NULL)
		return EINVAL;

	size_t needed = strlen(pwd.pw_name) + 1;
	if (needed > name_len)
		return ERANGE;

	memcpy(name, pwd.pw_name, needed);

	return 0;
}

int Sysdeps<IfIndextoname>::operator()(unsigned int index, char *name) {
	int fd = 0;
	int r = sysdep<Socket>(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, AF_UNSPEC, &fd);

	if(r)
		return r;

	struct ifreq ifr;
	ifr.ifr_ifindex = index;

	int ret = sysdep<Ioctl>(fd, SIOCGIFNAME, &ifr, nullptr);
	close(fd);

	if(ret) {
		if(ret == ENODEV)
			return ENXIO;
		return ret;
	}

	strncpy(name, ifr.ifr_name, IF_NAMESIZE);

	return 0;
}

int Sysdeps<IfNametoindex>::operator()(const char *name, unsigned int *ret) {
	int fd = 0;
	int r = sysdep<Socket>(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, AF_UNSPEC, &fd);

	if(r)
		return r;

	struct ifreq ifr;
	strncpy(ifr.ifr_name, name, sizeof ifr.ifr_name);

	r = sysdep<Ioctl>(fd, SIOCGIFINDEX, &ifr, nullptr);
	close(fd);

	if(r) {
		return r;
	}

	*ret = ifr.ifr_ifindex;

	return 0;
}

int Sysdeps<Ptsname>::operator()(int fd, char *buffer, size_t length) {
	int index;
	if(int e = sysdep<Ioctl>(fd, TIOCGPTN, &index, nullptr); e)
		return e;
	if((size_t)snprintf(buffer, length, "/dev/pts/%d", index) >= length) {
		return ERANGE;
	}
	return 0;
}

int Sysdeps<Unlockpt>::operator()(int fd) {
	int unlock = 0;

	if(int e = sysdep<Ioctl>(fd, TIOCSPTLCK, &unlock, nullptr); e)
		return e;

	return 0;
}

#if !MLIBC_BUILDING_RTLD
int Sysdeps<ThreadSetname>::operator()(void *tcb, const char *name) {
	if(strlen(name) > 15) {
		return ERANGE;
	}

	auto t = reinterpret_cast<Tcb *>(tcb);
	char *path;
	int cs = 0;

	if(asprintf(&path, "/proc/self/task/%d/comm", t->tid) < 0) {
		return ENOMEM;
	}

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);

	int fd;
	if(int e = sysdep<Open>(path, O_WRONLY, 0, &fd); e) {
		return e;
	}

	if(int e = sysdep<Write>(fd, name, strlen(name) + 1, nullptr)) {
		return e;
	}

	sysdep<Close>(fd);

	pthread_setcancelstate(cs, nullptr);

	return 0;
}
#endif

int Sysdeps<ThreadGetname>::operator()(void *tcb, char *name, size_t size) {
	auto t = reinterpret_cast<Tcb *>(tcb);
	char *path;
	int cs = 0;
	ssize_t real_size = 0;

	if(asprintf(&path, "/proc/self/task/%d/comm", t->tid) < 0) {
		return ENOMEM;
	}

	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);

	int fd;
	if(int e = sysdep<Open>(path, O_RDONLY | O_CLOEXEC, 0, &fd); e) {
		return e;
	}

	if(int e = sysdep<Read>(fd, name, size, &real_size)) {
		return e;
	}

	name[real_size - 1] = 0;
	sysdep<Close>(fd);

	pthread_setcancelstate(cs, nullptr);

	if(static_cast<ssize_t>(size) <= real_size) {
		return ERANGE;
	}

	return 0;
}

int Sysdeps<Sysconf>::operator()(int num, long *ret) {
	switch(num) {
		case _SC_OPEN_MAX: {
			struct rlimit ru;
			if(int e = sysdep<GetRlimit>(RLIMIT_NOFILE, &ru); e) {
				return e;
			}
			*ret = (ru.rlim_cur == RLIM_INFINITY) ? -1 : ru.rlim_cur;
			break;
		}
		case _SC_NPROCESSORS_CONF:
		case _SC_NPROCESSORS_ONLN: {
			/* TODO: glibc seems to try to read sysfs files first:
			 * `/sys/devices/system/cpu/{online,possible}`, failing that `/proc/stat`.
			 */
			cpu_set_t set;
			CPU_ZERO(&set);
			if(int e = sysdep<GetAffinity>(0, sizeof(set), &set); e) {
				return e;
			}
			*ret = CPU_COUNT(&set);
			break;
		}
		case _SC_PHYS_PAGES: {
			struct sysinfo info;
			if(int e = sysdep<Sysinfo>(&info); e) {
				return e;
			}
			unsigned unit = (info.mem_unit) ? info.mem_unit : 1;
			*ret = std::min(long((info.totalram * unit) / mlibc::page_size), LONG_MAX);
			break;
		}
		case _SC_CHILD_MAX: {
			struct rlimit ru;
			if(int e = sysdep<GetRlimit>(RLIMIT_NPROC, &ru); e) {
				return e;
			}
			*ret = (ru.rlim_cur == RLIM_INFINITY) ? -1 : ru.rlim_cur;
			break;
		}
		case _SC_LINE_MAX: {
			*ret = -1;
			break;
		}
		default: {
			return EINVAL;
		}
	}

	return 0;
}

int Sysdeps<Semget>::operator()(key_t key, int n, int fl, int *id) {
#if __INTPTR_WIDTH__ == 32
	auto ret = do_syscall(SYS_ipc, IPCOP_semget, key, n, fl);
#else
	auto ret = do_syscall(SYS_semget, key, n, fl);
#endif
	if(int e = sc_error(ret); e)
		return e;
	*id = sc_int_result<int>(ret);
	return 0;
}

#if defined(__x86_64__)
struct ksemid64_ds {
	ksemid64_ds() = default;
	ksemid64_ds(struct semid_ds &s)
	: sem_perm{s.sem_perm},
	  sem_otime{s.sem_otime},
	  sem_ctime{s.sem_ctime},
	  sem_nsems{s.sem_nsems} {}

	explicit operator struct semid_ds() {
		struct semid_ds ret{
		    .sem_perm = sem_perm,
		    .sem_otime = sem_otime,
		    .sem_ctime = sem_ctime,
		    .sem_nsems = sem_nsems,
		    .__unused = {},
		};
		return ret;
	}

	struct ipc_perm sem_perm;
	time_t sem_otime;
	unsigned long __unused1 = 0;
	time_t sem_ctime;
	unsigned long __unused2 = 0;
	unsigned long sem_nsems;
	unsigned long __unused3 = 0;
	unsigned long __unused4 = 0;
};
#elif defined(__powerpc__) && !defined(__powerpc64__)
// PowerPC32 is big-endian: the kernel stores the high word of each 64-bit time first.
struct ksemid64_ds {
	ksemid64_ds() = default;
	ksemid64_ds(struct semid_ds &s)
	: sem_perm{s.sem_perm},
	  sem_otime_high{static_cast<unsigned long>(s.sem_otime >> 32)},
	  sem_otime{static_cast<unsigned long>(s.sem_otime)},
	  sem_ctime_high{static_cast<unsigned long>(s.sem_ctime >> 32)},
	  sem_ctime{static_cast<unsigned long>(s.sem_ctime)},
	  sem_nsems{s.sem_nsems} {}

	explicit operator struct semid_ds() {
		return semid_ds{
			.sem_perm = sem_perm,
			.sem_otime = static_cast<time_t>(sem_otime) | (static_cast<time_t>(sem_otime_high) << 32),
			.sem_ctime = static_cast<time_t>(sem_ctime) | (static_cast<time_t>(sem_ctime_high) << 32),
			.sem_nsems = sem_nsems,
			.__unused = {},
		};
	}

	struct ipc_perm sem_perm;
	unsigned long sem_otime_high;
	unsigned long sem_otime;
	unsigned long sem_ctime_high;
	unsigned long sem_ctime;
	unsigned long sem_nsems;
	unsigned long __unused3 = 0;
	unsigned long __unused4 = 0;
};
#elif __INTPTR_WIDTH__ == 32
struct ksemid64_ds {
	ksemid64_ds() = default;
	ksemid64_ds(struct semid_ds &s)
	: sem_perm{s.sem_perm},
	  sem_otime{static_cast<unsigned long>(s.sem_otime)},
	  sem_otime_high{static_cast<unsigned long>(s.sem_otime >> 32)},
	  sem_ctime{static_cast<unsigned long>(s.sem_ctime)},
	  sem_ctime_high{static_cast<unsigned long>(s.sem_ctime >> 32)},
	  sem_nsems{s.sem_nsems} {
#if defined(__m68k__)
		sem_perm.mode <<= 16;
#endif
	}

	explicit operator struct semid_ds() {
		struct semid_ds ret{
			.sem_perm = sem_perm,
			.sem_otime = static_cast<time_t>(sem_otime) | (static_cast<time_t>(sem_otime_high) << 32),
			.sem_ctime = static_cast<time_t>(sem_ctime) | (static_cast<time_t>(sem_ctime_high) << 32),
			.sem_nsems = sem_nsems,
			.__unused = {},
		};

#if defined(__m68k__)
		ret.sem_perm.mode >>= 16;
#endif

		return ret;
	}

	struct ipc_perm sem_perm;
	unsigned long sem_otime;
	unsigned long sem_otime_high;
	unsigned long sem_ctime;
	unsigned long sem_ctime_high;
	unsigned long sem_nsems;
	unsigned long __unused3 = 0;
	unsigned long __unused4 = 0;
};
#endif

int Sysdeps<Semctl>::operator()(int semid, int semnum, int cmd, void *semun, int *out) {
#if defined(__x86_64__) || __INTPTR_WIDTH__ == 32
	ksemid64_ds kbuf;
	void *ksemun = semun;

	switch(cmd & (~IPC_64)) {
		case IPC_SET:
			kbuf = ksemid64_ds{*reinterpret_cast<struct semid_ds *>(semun)};
			ksemun = &kbuf;
			break;
		case IPC_STAT:
			kbuf = {};
			ksemun = &kbuf;
			break;
		default:
			break;
	}
#endif

#if __INTPTR_WIDTH__ == 32
	auto ret = do_syscall(SYS_ipc, IPCOP_semctl, semid, semnum, cmd | IPC_64, &ksemun);
#elif defined(__x86_64__)
	auto ret = do_syscall(SYS_semctl, semid, semnum, cmd | IPC_64, ksemun);
#else
	auto ret = do_syscall(SYS_semctl, semid, semnum, cmd | IPC_64, semun);
#endif
	if(int e = sc_error(ret); e)
		return e;

#if defined(__x86_64__) || __INTPTR_WIDTH__ == 32
	if ((cmd & (~IPC_64)) == IPC_STAT)
		*reinterpret_cast<struct semid_ds *>(semun) = static_cast<struct semid_ds>(kbuf);
#endif

	*out = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<GetAffinity>::operator()(pid_t pid, size_t cpusetsize, cpu_set_t *mask) {
	auto ret = do_syscall(SYS_sched_getaffinity, pid, cpusetsize, mask);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<GetThreadaffinity>::operator()(pid_t tid, size_t cpusetsize, cpu_set_t *mask) {
	auto ret = do_syscall(SYS_sched_getaffinity, tid, cpusetsize, mask);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<SetAffinity>::operator()(pid_t pid, size_t cpusetsize, const cpu_set_t *mask) {
	auto ret = do_syscall(SYS_sched_setaffinity, pid, cpusetsize, mask);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<SetThreadaffinity>::operator()(pid_t tid, size_t cpusetsize, const cpu_set_t *mask) {
	auto ret = do_syscall(SYS_sched_setaffinity, tid, cpusetsize, mask);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Waitid>::operator()(idtype_t idtype, id_t id, siginfo_t *info, int options) {
	auto ret = do_syscall(SYS_waitid, idtype, id, info, options, 0);
	if(int e = sc_error(ret); e)
		return e;
	return sc_int_result<int>(ret);
}

int Sysdeps<NameToHandleAt>::operator()(int dirfd, const char *pathname, struct file_handle *handle, int *mount_id, int flags) {
	auto ret = do_syscall(SYS_name_to_handle_at, dirfd, pathname, handle, mount_id, flags);
	if (int e = sc_error(ret); e)
		return e;
	return sc_int_result<int>(ret);
}

int Sysdeps<Splice>::operator()(int in_fd, off_t *in_off, int out_fd, off_t *out_off, size_t size, unsigned int flags, ssize_t *out) {
	auto ret = do_syscall(SYS_splice, in_fd, in_off, out_fd, out_off, size, flags);
	if(int e = sc_error(ret); e) {
		return e;
	}
	*out = sc_int_result<ssize_t>(ret);
	return 0;
}

#if defined(__powerpc__) && !defined(__powerpc64__)
// PowerPC32 is big-endian: the kernel stores the high word of each 64-bit time
// first, and places the segment size after the times.
struct kshmid64_ds {
	kshmid64_ds() = default;
	kshmid64_ds(shmid_ds &m)
	: shm_perm{m.shm_perm},
	  shm_atime_high{static_cast<unsigned long>(m.shm_atime >> 32)},
	  shm_atime{static_cast<unsigned long>(m.shm_atime)},
	  shm_dtime_high{static_cast<unsigned long>(m.shm_dtime >> 32)},
	  shm_dtime{static_cast<unsigned long>(m.shm_dtime)},
	  shm_ctime_high{static_cast<unsigned long>(m.shm_ctime >> 32)},
	  shm_ctime{static_cast<unsigned long>(m.shm_ctime)},
	  shm_segsz{m.shm_segsz},
	  shm_cpid{m.shm_cpid},
	  shm_lpid{m.shm_lpid},
	  shm_nattch{m.shm_nattch} {}

	explicit operator shmid_ds() {
		return shmid_ds{
			.shm_perm = shm_perm,
			.shm_segsz = shm_segsz,
			.shm_atime = static_cast<time_t>(shm_atime) | (static_cast<time_t>(shm_atime_high) << 32),
			.shm_dtime = static_cast<time_t>(shm_dtime) | (static_cast<time_t>(shm_dtime_high) << 32),
			.shm_ctime = static_cast<time_t>(shm_ctime) | (static_cast<time_t>(shm_ctime_high) << 32),
			.shm_cpid = shm_cpid,
			.shm_lpid = shm_lpid,
			.shm_nattch = shm_nattch,
			.__unused = {},
		};
	}

	struct ipc_perm shm_perm;
	unsigned long shm_atime_high;
	unsigned long shm_atime;
	unsigned long shm_dtime_high;
	unsigned long shm_dtime;
	unsigned long shm_ctime_high;
	unsigned long shm_ctime;
	unsigned long __unused4 = 0;
	size_t shm_segsz;
	pid_t shm_cpid;
	pid_t shm_lpid;
	unsigned long shm_nattch;
	unsigned long __unused5 = 0;
	unsigned long __unused6 = 0;
};
#else
struct kshmid64_ds {
	kshmid64_ds() = default;
	kshmid64_ds(shmid_ds &m)
	: shm_perm{m.shm_perm},
	  shm_segsz{m.shm_segsz},
	  shm_atime{static_cast<unsigned long>(m.shm_atime)},
	  shm_atime_high{static_cast<unsigned long>(m.shm_atime >> 32)},
	  shm_dtime{static_cast<unsigned long>(m.shm_dtime)},
	  shm_dtime_high{static_cast<unsigned long>(m.shm_dtime >> 32)},
	  shm_ctime{static_cast<unsigned long>(m.shm_ctime)},
	  shm_ctime_high{static_cast<unsigned long>(m.shm_ctime >> 32)},
	  shm_cpid{m.shm_cpid},
	  shm_lpid{m.shm_lpid},
	  shm_nattch{m.shm_nattch} {
#if defined(__m68k__)
		shm_perm.mode <<= 16;
#endif
	}

	explicit operator shmid_ds() {
		shmid_ds ret{
			.shm_perm = shm_perm,
			.shm_segsz = shm_segsz,
			.shm_atime = static_cast<time_t>(shm_atime) | (static_cast<time_t>(shm_atime_high) << 32),
			.shm_dtime = static_cast<time_t>(shm_dtime) | (static_cast<time_t>(shm_dtime_high) << 32),
			.shm_ctime = static_cast<time_t>(shm_ctime) | (static_cast<time_t>(shm_ctime_high) << 32),
			.shm_cpid = shm_cpid,
			.shm_lpid = shm_lpid,
			.shm_nattch = shm_nattch,
			.__unused = {},
		};

#if defined(__m68k__)
		ret.shm_perm.mode >>= 16;
#endif

		return ret;
	}

	struct ipc_perm shm_perm;
	size_t shm_segsz;
	unsigned long shm_atime;
	unsigned long shm_atime_high;
	unsigned long shm_dtime;
	unsigned long shm_dtime_high;
	unsigned long shm_ctime;
	unsigned long shm_ctime_high;
	pid_t shm_cpid;
	pid_t shm_lpid;
	unsigned long shm_nattch;
	unsigned long __unused[2];
};
#endif

int Sysdeps<Shmat>::operator()(void **seg_start, int shmid, const void *shmaddr, int shmflg) {
#if __INTPTR_WIDTH__ == 32
	auto ret = do_syscall(SYS_ipc, IPCOP_shmat, shmid, shmflg, seg_start, shmaddr);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
#else
	auto ret = do_syscall(SYS_shmat, shmid, shmaddr, shmflg);
	if (int e = sc_error(ret); e)
		return e;
	*seg_start = sc_ptr_result<void>(ret);
	return 0;
#endif
}

int Sysdeps<Shmctl>::operator()(int *idx, int shmid, int cmd, struct shmid_ds *buf) {
#if __INTPTR_WIDTH__ == 32
	kshmid64_ds kbuf;

	switch (cmd & ~(IPC_64)) {
		case IPC_STAT:
		case IPC_RMID:
			kbuf = {};
			break;
		case IPC_SET:
			kbuf = kshmid64_ds{*buf};
			break;
		case IPC_INFO:
		default:
			mlibc::infoLogger() << "mlibc: unexpected shmctl op " << cmd << frg::endlog;
			break;
	}

	auto ret = do_syscall(SYS_ipc, IPCOP_shmctl, shmid, cmd | IPC_64, 0, &kbuf);
#else
	auto ret = do_syscall(SYS_shmctl, shmid, cmd, buf);
#endif
	if (int e = sc_error(ret); e)
		return e;
	*idx = sc_int_result<int>(ret);

#if __INTPTR_WIDTH__ == 32
	switch (cmd & ~(IPC_64)) {
		case IPC_STAT:
			*buf = shmid_ds(kbuf);
			break;
		case IPC_SET:
		case IPC_RMID:
			break;
		case IPC_INFO:
		default:
			mlibc::infoLogger() << "mlibc: unexpected shmctl op " << cmd << frg::endlog;
			break;
	}
#endif

	return 0;
}

int Sysdeps<Shmdt>::operator()(const void *shmaddr) {
#if __INTPTR_WIDTH__ == 32
	auto ret = do_syscall(SYS_ipc, IPCOP_shmdt, 0, 0, 0, shmaddr);
#else
	auto ret = do_syscall(SYS_shmdt, shmaddr);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Shmget>::operator()(int *shm_id, key_t key, size_t size, int shmflg) {
#if __INTPTR_WIDTH__ == 32
	auto ret = do_syscall(SYS_ipc, IPCOP_shmget, key, size, shmflg);
#else
	auto ret = do_syscall(SYS_shmget, key, size, shmflg);
#endif
	if (int e = sc_error(ret); e)
		return e;
	*shm_id = sc_int_result<int>(ret);
	return 0;
}

#if !defined(MLIBC_BUILDING_RTLD)
int Sysdeps<InetConfigured>::operator()(bool *ipv4, bool *ipv6) {
	struct context {
		bool *ipv4;
		bool *ipv6;
	} context = {
		.ipv4 = ipv4,
		.ipv6 = ipv6
	};

	NetlinkHelper nl;
	if (!nl.send_request(RTM_GETADDR)) {
		*ipv4 = false;
		*ipv6 = false;
		return 0;
	}

	auto ret = nl.recv([](void *data, const nlmsghdr *hdr) {
		if (hdr->nlmsg_type == RTM_NEWADDR && hdr->nlmsg_len >= sizeof(struct ifaddrmsg)) {
			const struct ifaddrmsg *ifaddr = reinterpret_cast<const struct ifaddrmsg *>(NLMSG_DATA(hdr));
			struct context *ctx = reinterpret_cast<struct context *>(data);

			char name[IF_NAMESIZE];
			auto interfaceNameResult = sysdep<IfIndextoname>(ifaddr->ifa_index, name);

			if (interfaceNameResult || !strncmp(name, "lo", IF_NAMESIZE))
				return;

			if (ifaddr->ifa_family == AF_INET)
				*ctx->ipv4 = true;
			else if (ifaddr->ifa_family == AF_INET6)
				*ctx->ipv6 = true;
		}
	}, &context);

	if (!ret) {
		*ipv4 = false;
		*ipv6 = false;
		return 0;
	}

	return 0;
}
#endif // !defined(MLIBC_BUILDING_RTLD)

#if defined(__powerpc__) && !defined(__powerpc64__)
// PowerPC32 is big-endian: the kernel stores the high word of each 64-bit time first.
struct kmsqid64_ds {
	kmsqid64_ds() = default;
	kmsqid64_ds(msqid_ds &m)
	: msg_perm{m.msg_perm},
	  msg_stime_high{static_cast<unsigned long>(m.msg_stime >> 32)},
	  msg_stime{static_cast<unsigned long>(m.msg_stime)},
	  msg_rtime_high{static_cast<unsigned long>(m.msg_rtime >> 32)},
	  msg_rtime{static_cast<unsigned long>(m.msg_rtime)},
	  msg_ctime_high{static_cast<unsigned long>(m.msg_ctime >> 32)},
	  msg_ctime{static_cast<unsigned long>(m.msg_ctime)},
	  msg_cbytes{m.msg_cbytes},
	  msg_qnum{m.msg_qnum},
	  msg_qbytes{m.msg_qbytes},
	  msg_lspid{m.msg_lspid},
	  msg_lrpid{m.msg_lrpid} {}

	explicit operator msqid_ds() {
		return msqid_ds{
			.msg_perm = msg_perm,
			.msg_stime = static_cast<time_t>(msg_stime) | (static_cast<time_t>(msg_stime_high) << 32),
			.msg_rtime = static_cast<time_t>(msg_rtime) | (static_cast<time_t>(msg_rtime_high) << 32),
			.msg_ctime = static_cast<time_t>(msg_ctime) | (static_cast<time_t>(msg_ctime_high) << 32),
			.msg_cbytes = msg_cbytes,
			.msg_qnum = msg_qnum,
			.msg_qbytes = msg_qbytes,
			.msg_lspid = msg_lspid,
			.msg_lrpid = msg_lrpid,
			.__unused = {},
		};
	}

	struct ipc_perm msg_perm;
	unsigned long msg_stime_high;
	unsigned long msg_stime;
	unsigned long msg_rtime_high;
	unsigned long msg_rtime;
	unsigned long msg_ctime_high;
	unsigned long msg_ctime;
	unsigned long msg_cbytes;
	msgqnum_t msg_qnum;
	msglen_t msg_qbytes;
	pid_t msg_lspid;
	pid_t msg_lrpid;
	unsigned long __unused4 = 0;
	unsigned long __unused5 = 0;
};
#else
struct kmsqid64_ds {
	kmsqid64_ds() = default;
	kmsqid64_ds(msqid_ds &m)
	: msg_perm{m.msg_perm},
	  msg_stime{static_cast<unsigned long>(m.msg_stime)},
	  msg_stime_high{static_cast<unsigned long>(m.msg_stime >> 32)},
	  msg_rtime{static_cast<unsigned long>(m.msg_rtime)},
	  msg_rtime_high{static_cast<unsigned long>(m.msg_rtime >> 32)},
	  msg_ctime{static_cast<unsigned long>(m.msg_ctime)},
	  msg_ctime_high{static_cast<unsigned long>(m.msg_ctime >> 32)},
	  msg_cbytes{m.msg_cbytes},
	  msg_qnum{m.msg_qnum},
	  msg_qbytes{m.msg_qbytes},
	  msg_lspid{m.msg_lspid},
	  msg_lrpid{m.msg_lrpid} {
#if defined(__m68k__)
		msg_perm.mode <<= 16;
#endif
	}

	explicit operator msqid_ds() {
		auto ret = msqid_ds{
			.msg_perm = msg_perm,
			.msg_stime = static_cast<time_t>(msg_stime) | (static_cast<time_t>(msg_stime_high) << 32),
			.msg_rtime = static_cast<time_t>(msg_rtime) | (static_cast<time_t>(msg_rtime_high) << 32),
			.msg_ctime = static_cast<time_t>(msg_ctime) | (static_cast<time_t>(msg_ctime_high) << 32),
			.msg_cbytes = msg_cbytes,
			.msg_qnum = msg_qnum,
			.msg_qbytes = msg_qbytes,
			.msg_lspid = msg_lspid,
			.msg_lrpid = msg_lrpid,
			.__unused = {},
		};

#if defined(__m68k__)
		ret.msg_perm.mode >>= 16;
#endif

		return ret;
	}

	struct ipc_perm msg_perm;
	unsigned long msg_stime;
	unsigned long msg_stime_high;
	unsigned long msg_rtime;
	unsigned long msg_rtime_high;
	unsigned long msg_ctime;
	unsigned long msg_ctime_high;
	unsigned long msg_cbytes;
	msgqnum_t msg_qnum;
	msglen_t msg_qbytes;
	pid_t msg_lspid;
	pid_t msg_lrpid;
	unsigned long __unused[2] = {};
};
#endif

int Sysdeps<Msgctl>::operator()(int q, int cmd, struct msqid_ds *buf) {
#if __INTPTR_WIDTH__ == 32
	kmsqid64_ds kbuf;

	switch (cmd & ~(IPC_64)) {
		case IPC_STAT:
		case IPC_RMID:
			kbuf = {};
			break;
		case IPC_SET:
			kbuf = kmsqid64_ds{*buf};
			break;
		case IPC_INFO:
		default:
			mlibc::infoLogger() << "mlibc: unexpected msgctl op " << cmd << frg::endlog;
			break;
	}

	auto ret = do_syscall(SYS_ipc, IPCOP_msgctl, q, cmd | IPC_64, 0, &kbuf);
#else
	auto ret = do_syscall(SYS_msgctl, q, cmd, buf);
#endif
	if (int e = sc_error(ret); e)
		return e;

#if __INTPTR_WIDTH__ == 32
	switch (cmd & ~(IPC_64)) {
		case IPC_STAT:
			*buf = msqid_ds(kbuf);
			break;
		case IPC_SET:
		case IPC_RMID:
			break;
		case IPC_INFO:
		default:
			mlibc::infoLogger() << "mlibc: unexpected msgctl op " << cmd << frg::endlog;
			break;
	}
#endif

	return 0;
}

int Sysdeps<Msgget>::operator()(key_t k, int flag, int *out) {
#if __INTPTR_WIDTH__ == 32
	auto ret = do_syscall(SYS_ipc, IPCOP_msgget, k, flag);
#else
	auto ret = do_syscall(SYS_msgget, k, flag);
#endif
	if (int e = sc_error(ret); e)
		return e;
	*out = sc_int_result<int>(ret);
	return 0;
}

#define MSGRCV_ARGS(__msgp, __msgtyp) \
  ((long int []){ (long int) __msgp, __msgtyp })

int Sysdeps<Msgrcv>::operator()(int msqid, void *msgp, size_t msgsz, long msgtyp, int msgflg, ssize_t *out) {
#if __INTPTR_WIDTH__ == 32
	auto ret = do_cp_syscall(SYS_ipc, IPCOP_msgrcv, msqid, msgsz, msgflg, MSGRCV_ARGS(msgp, msgtyp));
#else
	auto ret = do_cp_syscall(SYS_msgrcv, msqid, msgp, msgsz, msgtyp, msgflg);
#endif
	if (int e = sc_error(ret); e)
		return e;
	*out = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Msgsnd>::operator()(int msqid, const void *msgp, size_t msgsz, int msgflg) {
#if __INTPTR_WIDTH__ == 32
	auto ret = do_cp_syscall(SYS_ipc, IPCOP_msgsnd, msqid, msgsz, msgflg, msgp);
#else
	auto ret = do_cp_syscall(SYS_msgsnd, msqid, msgp, msgsz, msgflg);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<MqOpen>::operator()(const char *name, int oflag, mode_t mode, mq_attr *attr, mqd_t *out) {
	auto ret = do_syscall(SYS_mq_open, name, oflag, mode, attr);
	if (int e = sc_error(ret); e)
		return e;
	if (out)
		*out = sc_int_result<mqd_t>(ret);
	return 0;
}

int Sysdeps<MqUnlink>::operator()(const char *name) {
	auto ret = do_syscall(SYS_mq_unlink, name);
	if (int e = sc_error(ret); e) {
		// We need to translate Linux's EPERM to the POSIX-mandated EACCESS on permission denial.
		if (e == EPERM)
			return EACCES;
		return e;
	}
	return 0;
}

int Sysdeps<MqReceive>::operator()(mqd_t mqdes, char *msg_ptr, size_t msg_len, unsigned *msg_prio, ssize_t *length) {
#if defined(SYS_mq_timedreceive_time64)
	auto ret = do_cp_syscall(SYS_mq_timedreceive_time64, mqdes, msg_ptr, msg_len, msg_prio, nullptr);
#else
	auto ret = do_cp_syscall(SYS_mq_timedreceive, mqdes, msg_ptr, msg_len, msg_prio, nullptr);
#endif
	if (int e = sc_error(ret); e)
		return e;
	*length = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<MqGetAttr>::operator()(mqd_t mqdes, mq_attr *mqstat) {
	auto ret = do_syscall(SYS_mq_getsetattr, mqdes, nullptr, mqstat);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<MqSetAttr>::operator()(mqd_t mqdes, const mq_attr *mqstat, mq_attr *omqstat) {
	auto ret = do_syscall(SYS_mq_getsetattr, mqdes, mqstat, omqstat);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}
#endif // __MLIBC_POSIX_OPTION

#if __MLIBC_LINUX_OPTION
int Sysdeps<InotifyCreate>::operator()(int flags, int *fd) {
	auto ret = do_syscall(SYS_inotify_init1, flags);
	if (int e = sc_error(ret); e)
		return e;
	*fd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<InotifyAddWatch>::operator()(int ifd, const char *path, uint32_t mask, int *wd) {
	auto ret = do_syscall(SYS_inotify_add_watch, ifd, path, mask);
	if (int e = sc_error(ret); e)
		return e;
	*wd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<InotifyRmWatch>::operator()(int ifd, int wd) {
	auto ret = do_syscall(SYS_inotify_rm_watch, ifd, wd);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Mount>::operator()(const char *source, const char *target,
	const char *fstype, unsigned long flags, const void *data) {
	auto ret = do_syscall(SYS_mount, source, target, fstype, flags, data);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Umount2>::operator()(const char *target, int flags) {
	auto ret = do_syscall(SYS_umount2, target, flags);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Ptrace>::operator()(long req, pid_t pid, void *addr, void *data, long *out) {
	auto ret = do_syscall(SYS_ptrace, req, pid, addr, data);
	if (int e = sc_error(ret); e)
		return e;
	*out = sc_int_result<long>(ret);
	return 0;
}

int Sysdeps<Capget>::operator()(cap_user_header_t hdrp, cap_user_data_t datap) {
	auto ret = do_syscall(SYS_capget, hdrp, datap);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Capset>::operator()(cap_user_header_t hdrp, const cap_user_data_t datap) {
	auto ret = do_syscall(SYS_capset, hdrp, datap);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Prctl>::operator()(int op, va_list ap, int *out) {
	unsigned long x[4];
	for(int i = 0; i < 4; i++)
		x[i] = va_arg(ap, unsigned long);

	auto ret = do_syscall(SYS_prctl, op, x[0], x[1], x[2], x[3]);
	if (int e = sc_error(ret); e)
		return e;
	*out = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<InitModule>::operator()(void *module, unsigned long length, const char *args) {
	auto ret = do_syscall(SYS_init_module, module, length, args);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<DeleteModule>::operator()(const char *name, unsigned flags) {
	auto ret = do_syscall(SYS_delete_module, name, flags);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Klogctl>::operator()(int type, char *bufp, int len, int *out) {
	auto ret = do_syscall(SYS_syslog, type, bufp, len);
	if (int e = sc_error(ret); e)
		return e;
	*out = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Getcpu>::operator()(int *cpu) {
	auto ret = do_syscall(SYS_getcpu, cpu, NULL, NULL);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Sysinfo>::operator()(struct sysinfo *info) {
	auto ret = do_syscall(SYS_sysinfo, info);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Swapon>::operator()(const char *path, int flags) {
	auto ret = do_syscall(SYS_swapon, path, flags);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Swapoff>::operator()(const char *path) {
	auto ret = do_syscall(SYS_swapoff, path);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Setxattr>::operator()(const char *path, const char *name, const void *val,
		size_t size, int flags) {
	auto ret = do_syscall(SYS_setxattr, path, name, val, size, flags);
	return sc_error(ret);
}

int Sysdeps<Lsetxattr>::operator()(const char *path, const char *name, const void *val,
		size_t size, int flags) {
	auto ret = do_syscall(SYS_lsetxattr, path, name, val, size, flags);
	return sc_error(ret);
}

int Sysdeps<Fsetxattr>::operator()(int fd, const char *name, const void *val,
		size_t size, int flags) {
	auto ret = do_syscall(SYS_fsetxattr, fd, name, val, size, flags);
	return sc_error(ret);
}

int Sysdeps<Getxattr>::operator()(const char *path, const char *name, void *val, size_t size,
		ssize_t *nread) {
	auto ret = do_syscall(SYS_getxattr, path, name, val, size);
	if (int e = sc_error(ret); e) {
		return e;
	}

	*nread = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Lgetxattr>::operator()(const char *path, const char *name, void *val, size_t size,
		ssize_t *nread) {
	auto ret = do_syscall(SYS_lgetxattr, path, name, val, size);
	if (int e = sc_error(ret); e) {
		return e;
	}

	*nread = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Fgetxattr>::operator()(int fd, const char *name, void *val, size_t size,
		ssize_t *nread) {
	auto ret = do_syscall(SYS_fgetxattr, fd, name, val, size);
	if (int e = sc_error(ret); e) {
		return e;
	}

	*nread = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Listxattr>::operator()(const char *path, char *list, size_t size, ssize_t *nread) {
	auto ret = do_syscall(SYS_listxattr, path, list, size);
	if (int e = sc_error(ret); e) {
		return e;
	}

	*nread = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Llistxattr>::operator()(const char *path, char *list, size_t size, ssize_t *nread) {
	auto ret = do_syscall(SYS_llistxattr, path, list, size);
	if (int e = sc_error(ret); e) {
		return e;
	}

	*nread = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Flistxattr>::operator()(int fd, char *list, size_t size, ssize_t *nread) {
	auto ret = do_syscall(SYS_flistxattr, fd, list, size);
	if (int e = sc_error(ret); e) {
		return e;
	}

	*nread = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Removexattr>::operator()(const char *path, const char *name) {
	auto ret = do_syscall(SYS_removexattr, path, name);
	return sc_error(ret);
}

int Sysdeps<Lremovexattr>::operator()(const char *path, const char *name) {
	auto ret = do_syscall(SYS_lremovexattr, path, name);
	return sc_error(ret);
}

int Sysdeps<Fremovexattr>::operator()(int fd, const char *name) {
	auto ret = do_syscall(SYS_fremovexattr, fd, name);
	return sc_error(ret);
}

int Sysdeps<Statfs>::operator()(const char *path, struct statfs *buf) {
#if defined(SYS_statfs64)
	auto ret = do_cp_syscall(SYS_statfs64, path, sizeof(*buf), buf);
#else
	auto ret = do_cp_syscall(SYS_statfs, path, buf);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<Fstatfs>::operator()(int fd, struct statfs *buf) {
#if defined(SYS_fstatfs64)
	auto ret = do_cp_syscall(SYS_fstatfs64, fd, sizeof(*buf), buf);
#else
	auto ret = do_cp_syscall(SYS_fstatfs, fd, buf);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

static_assert(sizeof(struct statx) == 0x100); // Linux kernel requires it to be precisely 256 bytes.

int Sysdeps<Statx>::operator()(int dirfd, const char *path, int flags, unsigned int mask, struct statx *statxbuf) {
	auto ret = do_cp_syscall(SYS_statx, dirfd, path, flags, mask, statxbuf);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

#if !defined(MLIBC_BUILDING_RTLD)
int Sysdeps<Getifaddrs>::operator()(struct ifaddrs **out) {
	*out = nullptr;

	NetlinkHelper nl;
	bool link_ret = nl.send_request(RTM_GETLINK) && nl.recv(&getifaddrs_callback, out);
	__ensure(link_ret);
	bool addr_ret = nl.send_request(RTM_GETADDR) && nl.recv(&getifaddrs_callback, out);
	__ensure(addr_ret);

	return 0;
}

void Sysdeps<Freeifaddrs>::operator()(struct ifaddrs *ifa) {
	while (ifa != nullptr) {
		ifaddrs *current = ifa;
		ifa = ifa->ifa_next;
		frg::destruct(getAllocator(), reinterpret_cast<IfaddrHelper *>(current));
	}
}
#endif // !defined(MLIBC_BUILDING_RTLD)

int Sysdeps<Sendfile>::operator()(int outfd, int infd, off_t *offset, size_t count, ssize_t *out) {
#if __INTPTR_WIDTH__ == 32
	auto ret = do_syscall(SYS_sendfile64, outfd, infd, offset, count);
#else
	auto ret = do_syscall(SYS_sendfile, outfd, infd, offset, count);
#endif
	if(int e = sc_error(ret); e) {
		return e;
	}
	*out = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Syncfs>::operator()(int fd) {
	auto ret = do_syscall(SYS_syncfs, fd);
	if(int e = sc_error(ret); e) {
		return e;
	}
	return 0;
}

int Sysdeps<Unshare>::operator()(int flags) {
	auto ret = do_syscall(SYS_unshare, flags);
	if(int e = sc_error(ret); e) {
		return e;
	}
	return 0;
}

int Sysdeps<SetNs>::operator()(int fd, int nstype) {
	auto ret = do_syscall(SYS_setns, fd, nstype);
	if(int e = sc_error(ret); e) {
		return e;
	}
	return 0;
}

int Sysdeps<PidfdOpen>::operator()(pid_t pid, unsigned int flags, int *outfd) {
	auto ret = do_syscall(SYS_pidfd_open, pid, flags);
	if (int e = sc_error(ret); e)
		return e;
	*outfd = sc_int_result<int>(ret);
	return 0;
}

namespace {

char *pidfdGetPidLine = nullptr;
size_t pidfdGetPidLineSize = 0;

} // namespace

int Sysdeps<PidfdGetpid>::operator()(int fd, pid_t *outpid) {
	char *path = nullptr;
	asprintf(&path, "/proc/self/fdinfo/%d", fd);
	frg::scope_exit freePath{[&] {
		free(path);
	}};

	FILE *fdinfo = fopen(path, "r");
	if (!fdinfo)
		return errno;

	frg::scope_exit closeFile{[&] {
		fclose(fdinfo);
	}};

	while (getline(&pidfdGetPidLine, &pidfdGetPidLineSize, fdinfo) != -1) {
		pid_t pid;
		int ret = sscanf(pidfdGetPidLine, "Pid: %d\n", &pid);

		if(ret != 1)
			continue;

		if (pid == 0)
			return EREMOTE;
		else if (pid == -1)
			return ESRCH;

		*outpid = pid;
		return 0;
	}

	return EBADF;
}

int Sysdeps<PidfdSendSignal>::operator()(int pidfd, int sig, siginfo_t *info, unsigned int flags) {
	auto ret = do_syscall(SYS_pidfd_send_signal, pidfd, sig, info, flags);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<ProcessVmReadv>::operator()(pid_t pid,
		const struct iovec *local_iov, unsigned long liovcnt,
		const struct iovec *remote_iov, unsigned long riovcnt,
		unsigned long flags, ssize_t *out) {
	auto ret = do_syscall(SYS_process_vm_readv, pid, local_iov, liovcnt,
			remote_iov, riovcnt, flags);
	if(int e = sc_error(ret); e)
		return e;
	*out = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<ProcessVmWritev>::operator()(pid_t pid,
		const struct iovec *local_iov, unsigned long liovcnt,
		const struct iovec *remote_iov, unsigned long riovcnt,
		unsigned long flags, ssize_t *out) {
	auto ret = do_syscall(SYS_process_vm_writev, pid, local_iov, liovcnt,
			remote_iov, riovcnt, flags);
	if(int e = sc_error(ret); e)
		return e;
	*out = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Fsopen>::operator()(const char *fsname, unsigned int flags, int *outfd) {
	auto ret = do_syscall(SYS_fsopen, fsname, flags);
	if (int e = sc_error(ret); e)
		return e;
	*outfd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Fsmount>::operator()(int fsfd, unsigned int flags, unsigned int mountflags, int *outfd) {
	if (!fsfd)
		return EINVAL;
	auto ret = do_syscall(SYS_fsmount, fsfd, flags, mountflags);
	if (int e = sc_error(ret); e)
		return e;
	*outfd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Fsconfig>::operator()(int fd, unsigned int cmd, const char *key, const void *val, int aux) {
	auto ret = do_syscall(SYS_fsconfig, fd, cmd, key, val, aux);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<MoveMount>::operator()(int from_dirfd, const char *from_path, int to_dirfd, const char *to_path, unsigned int flags) {
	auto ret = do_syscall(SYS_move_mount, from_dirfd, from_path, to_dirfd, to_path, flags);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<OpenTree>::operator()(int dirfd, const char *path, unsigned int flags, int *out_fd) {
	auto ret = do_syscall(SYS_open_tree, dirfd, path, flags);
	if (int e = sc_error(ret); e)
		return e;
	*out_fd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<CopyFileRange>::operator()(int fd_in, off_t *off_in, int fd_out, off_t *off_out, size_t count, unsigned int flags, ssize_t *bytes_copied) {
	auto ret = do_syscall(SYS_copy_file_range, fd_in, off_in, fd_out, off_out, count, flags);
	if (int e = sc_error(ret); e)
		return e;
	*bytes_copied = sc_int_result<ssize_t>(ret);
	return 0;
}

int Sysdeps<Renameat2>::operator()(
    int old_dirfd, const char *old_path, int new_dirfd, const char *new_path, unsigned int flags
) {
#ifdef SYS_renameat2
	auto ret = do_syscall(SYS_renameat2, old_dirfd, old_path, new_dirfd, new_path, flags);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
#else
	return ENOSYS;
#endif /* defined(SYS_renameat2) */
}
#endif // __MLIBC_LINUX_OPTION

#if __MLIBC_LINUX_EPOLL_OPTION

int Sysdeps<EpollCreate>::operator()(int flags, int *fd) {
	auto ret = do_syscall(SYS_epoll_create1, flags);
	if (int e = sc_error(ret); e)
		return e;
	*fd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<EpollCtl>::operator()(int epfd, int mode, int fd, struct epoll_event *ev) {
	auto ret = do_syscall(SYS_epoll_ctl, epfd, mode, fd, ev);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<EpollPwait>::operator()(int epfd, struct epoll_event *ev, int n, int timeout, const sigset_t *sigmask, int *raised) {
	auto ret = do_syscall(SYS_epoll_pwait, epfd, ev, n, timeout, sigmask, NSIG / 8);
	if (int e = sc_error(ret); e)
		return e;
	*raised = sc_int_result<int>(ret);
	return 0;
}

#endif // __MLIBC_LINUX_EPOLL_OPTION

#if __MLIBC_LINUX_TIMERFD_OPTION

int Sysdeps<TimerfdCreate>::operator()(int clockid, int flags, int *fd) {
	auto ret = do_syscall(SYS_timerfd_create, clockid, flags);
	if (int e = sc_error(ret); e)
		return e;
	*fd = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<TimerfdSettime>::operator()(int fd, int flags, const struct itimerspec *value, struct itimerspec *oldvalue) {
#if __INTPTR_WIDTH__ == 64
	auto ret = do_syscall(SYS_timerfd_settime, fd, flags, value, oldvalue);
#else
	auto ret = do_syscall(SYS_timerfd_settime64, fd, flags, value, oldvalue);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

int Sysdeps<TimerfdGettime>::operator()(int fd, struct itimerspec *its) {
#if __INTPTR_WIDTH__ == 64
	auto ret = do_syscall(SYS_timerfd_gettime, fd, its);
#else
	auto ret = do_syscall(SYS_timerfd_gettime64, fd, its);
#endif
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

#endif // __MLIBC_LINUX_TIMERFD_OPTION

#if __MLIBC_LINUX_SIGNALFD_OPTION

int Sysdeps<SignalfdCreate>::operator()(const sigset_t *masks, int flags, int *fd) {
	auto ret = do_syscall(SYS_signalfd4, *fd, masks, NSIG / 8, flags);
	if (int e = sc_error(ret); e)
		return e;
	*fd = sc_int_result<int>(ret);
	return 0;
}

#endif // __MLIBC_LINUX_SIGNALFD_OPTION

#if __MLIBC_LINUX_EVENTFD_OPTION

int Sysdeps<EventfdCreate>::operator()(unsigned int initval, int flags, int *fd) {
	auto ret = do_syscall(SYS_eventfd2, initval, flags);
	if (int e = sc_error(ret); e)
		return e;
	*fd = sc_int_result<int>(ret);
	return 0;
}

#endif // __MLIBC_LINUX_EVENTFD_OPTION

#if __MLIBC_LINUX_REBOOT_OPTION

#include <linux/reboot.h>

int Sysdeps<Reboot>::operator()(int cmd) {
	auto ret = do_syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2, cmd, nullptr);
	if (int e = sc_error(ret); e)
		return e;
	return 0;
}

#endif // __MLIBC_LINUX_REBOOT_OPTION

#if __MLIBC_LINUX_WRAPPERS_OPTION

int Sysdeps<RtSigqueueinfo>::operator()(pid_t tgid, int sig, siginfo_t *uinfo) {
	auto ret = do_syscall(SYS_rt_sigqueueinfo, tgid, sig, uinfo);
	if(int e = sc_error(ret); e)
		return e;

	return 0;
}

int Sysdeps<RtTgSigqueueinfo>::operator()(pid_t tgid, pid_t tid, int sig, siginfo_t *uinfo) {
	auto ret = do_syscall(SYS_rt_tgsigqueueinfo, tgid, tid, sig, uinfo);
	if(int e = sc_error(ret); e)
		return e;

	return 0;
}

#endif // __MLIBC_LINUX_WRAPPERS_OPTION

#if __MLIBC_BSD_OPTION

int Sysdeps<Brk>::operator()(void **out) {
	auto ret = do_syscall(SYS_brk, 0);
	if(int e = sc_error(ret); e) {
		return e;
	}

	*out = (void *) sc_int_result<uintptr_t>(ret);
	return 0;
}

// getloadavg() adapted from musl
int Sysdeps<GetLoadavg>::operator()(double *samples) {
	struct sysinfo si;
	if (int e = sysdep<Sysinfo>(&si); e)
		return e;
	for (int i = 0; i < 3; i++)
		samples[i] = 1.0 / (1 << SI_LOAD_SHIFT) * si.loads[i];
	return 0;
}

#endif // __MLIBC_BSD_OPTION

#if __MLIBC_GLIBC_OPTION

int Sysdeps<Personality>::operator()(unsigned long persona, int *out) {
	auto ret = do_syscall(SYS_personality, persona);

	if(int e = sc_error(ret); e) {
		return e;
	}

	*out = sc_int_result<int>(ret);
	return 0;
}

int Sysdeps<Ioperm>::operator()(unsigned long int from, unsigned long int num, int turn_on) {
#if defined(SYS_ioperm)
	auto ret = do_syscall(SYS_ioperm, from, num, turn_on);

	if(int e = sc_error(ret); e) {
		return e;
	}

	return 0;
#else
	(void) from;
	(void) num;
	(void) turn_on;
	return ENOSYS;
#endif
}

int Sysdeps<Iopl>::operator()(int level) {
#if defined(SYS_iopl)
	auto ret = do_syscall(SYS_iopl, level);

	if(int e = sc_error(ret); e) {
		return e;
	}

	return 0;
#else
	(void) level;
	return ENOSYS;
#endif
}

#endif // __MLIBC_GLIBC_OPTION

#endif // !MLIBC_BUILDING_RTLD

} // namespace mlibc
