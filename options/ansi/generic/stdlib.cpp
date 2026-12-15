#include <utility>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <stdio.h>
#include <wchar.h>
#include <setjmp.h>
#include <limits.h>

#include <frg/random.hpp>
#include <frg/vector.hpp>
#include <mlibc/debug.hpp>
#include <bits/ensure.h>
#include <bits/sigset_t.h>

#include <mlibc/all-sysdeps.hpp>
#include <mlibc/allocator.hpp>
#include <mlibc/charcode.hpp>
#include <mlibc/strtofp.hpp>
#include <mlibc/strtol.hpp>
#include <mlibc/threads.hpp>
#include <mlibc/global-config.hpp>
#include <mlibc/exit.hpp>

#if __MLIBC_POSIX_OPTION
#include <pthread.h>
#include <spawn.h>
#endif // __MLIBC_POSIX_OPTION

extern "C" int __cxa_atexit(void (*function)(void *), void *argument, void *dso_tag);
void __mlibc_do_finalize();

namespace {
	// According to the first paragraph of [C11 7.22.7],
	// mblen(), mbtowc() and wctomb() have an internal state.
	// The string functions mbstowcs() and wcstombs() do *not* have this state.
	thread_local __mlibc_mbstate mblen_state = __MLIBC_MBSTATE_INITIALIZER;
	thread_local __mlibc_mbstate mbtowc_state = __MLIBC_MBSTATE_INITIALIZER;

	__mlibc_mutex exit_mutex{};
} // namespace

double atof(const char *string) {
	return strtod(string, nullptr);
}
int atoi(const char *string) {
	return strtol(string, nullptr, 10);
}
long atol(const char *string) {
	return strtol(string, nullptr, 10);
}
long long atoll(const char *string) {
	return strtoll(string, nullptr, 10);
}

// POSIX extensions but are here for simplicities sake. Forward declaration is here
// to avoid exporting sigprocmask when posix is disabled.
int sigprocmask(int, const sigset_t *__restrict, sigset_t *__restrict);
extern "C" {
	[[gnu::visibility("hidden")]]
	int __sigsetjmp(sigjmp_buf buffer, int savesigs) {
		buffer[0].__savesigs = savesigs;
		if (savesigs)
			sigprocmask(0, nullptr, &buffer[0].__sigset);
		return 0;
	}
}

__attribute__((__noreturn__)) void siglongjmp(sigjmp_buf buffer, int value) {
	if (buffer[0].__savesigs)
		sigprocmask(SIG_SETMASK, &buffer[0].__sigset, nullptr);
	longjmp(buffer, value);
}

double strtod(const char *__restrict string, char **__restrict end) {
	return mlibc::strtofp<double>(string, end, mlibc::getActiveLocale());
}
float strtof(const char *__restrict string, char **__restrict end) {
	return mlibc::strtofp<float>(string, end, mlibc::getActiveLocale());
}
long double strtold(const char *__restrict string, char **__restrict end) {
	return mlibc::strtofp<long double>(string, end, mlibc::getActiveLocale());
}

long strtol(const char *__restrict string, char **__restrict end, int base) {
	return mlibc::stringToInteger<long, char>(string, end, base);
}
long long strtoll(const char *__restrict string, char **__restrict end, int base) {
	return mlibc::stringToInteger<long long, char>(string, end, base);
}
unsigned long strtoul(const char *__restrict string, char **__restrict end, int base) {
	return mlibc::stringToInteger<unsigned long, char>(string, end, base);
}
unsigned long long strtoull(const char *__restrict string, char **__restrict end, int base) {
	return mlibc::stringToInteger<unsigned long long, char>(string, end, base);
}

frg::mt19937 __mlibc_rand_engine;

int rand() {
	// rand() is specified to return a positive number so we discard the MSB.
	return static_cast<int>(__mlibc_rand_engine() & 0x7FFFFFFF);
}

static unsigned temper(unsigned x) {
	x ^= x >> 11;
	x ^= x << 7 & 0x9D2C5680;
	x ^= x << 15 & 0xEFC60000;
	x ^= x >> 18;
	return x;
}

int rand_r(unsigned *seed) {
	return temper(*seed = *seed * 1103515245 + 12345) / 2;
}

void srand(unsigned int s) {
	__mlibc_rand_engine.seed(s);
}

void *aligned_alloc(size_t alignment, size_t size) {
	// alignment must be a power of two, and size % alignment must be 0
	if (alignment & (alignment - 1) || size & (alignment - 1)) {
		errno = EINVAL;
		return nullptr;
	}
	auto p = getAllocator().allocate(size, alignment);
	if (!p) {
		errno = ENOMEM;
		return nullptr;
	}
	return p;
}
void *calloc(size_t count, size_t size) {
	// we want to ensure that count*size > SIZE_MAX doesn't happen
	// to prevent overflowing, we divide both sides of the inequality by size and check with that
	if(size && count > (SIZE_MAX / size)) {
		errno = ENOMEM;
		return nullptr;
	}

	// TODO: this could be done more efficient if the OS gives us already zero'd pages
	void *ptr = malloc(count * size);
	if(!ptr)
		return nullptr;
	memset(ptr, 0, count * size);
	return ptr;
}
// free() is provided by the platform
// malloc() is provided by the platform
// realloc() is provided by the platform

void abort(void) {
	sigset_t set;
	sigemptyset(&set);
	sigaddset(&set, SIGABRT);
	if constexpr (mlibc::IsImplemented<Sigprocmask>)
		mlibc::sysdep_or_panic<Sigprocmask>(SIG_UNBLOCK, &set, nullptr);

	raise(SIGABRT);

	sigfillset(&set);
	sigdelset(&set, SIGABRT);
	if constexpr (mlibc::IsImplemented<Sigprocmask>)
		mlibc::sysdep_or_panic<Sigprocmask>(SIG_SETMASK, &set, nullptr);

	struct sigaction sa;
	sa.sa_handler = SIG_DFL;
	sa.sa_flags = 0;
	sigemptyset(&sa.sa_mask);

	if (mlibc::sysdep_or_enosys<Sigaction>(SIGABRT, &sa, nullptr))
		mlibc::panicLogger() << "mlibc: sigaction failed in abort" << frg::endlog;

	if (raise(SIGABRT))
		mlibc::panicLogger() << "mlibc: raise failed in abort" << frg::endlog;

	__builtin_trap();
}

int atexit(void (*func)(void)) {
	// TODO: the function pointer types are not compatible;
	// the conversion here is undefined behavior. its fine to do
	// this on the x86_64 abi though.
	__cxa_atexit((void (*) (void *))func, nullptr, nullptr);
	return 0;
}

namespace {

using QuickExitQueue = frg::vector<void (*)(void), MemoryAllocator>;

// Wrapper so that lazy_eternal, which default-constructs, can pass the
// allocator. Same pattern as the exit queue in options/lsb/generic/dso_exit.cpp.
struct QuickExitQueueWrapper {
	QuickExitQueueWrapper() : queue{getAllocator()} { }
	QuickExitQueue queue;
};

// Built on first use: initialising from .init_array would run after the
// program's constructors, so at_quick_exit() from one faulted on a null allocator.
constinit mlibc::lazy_eternal<QuickExitQueueWrapper> quickExitQueueInstance;

QuickExitQueue &quickExitQueue() {
	return quickExitQueueInstance.get().queue;
}

__mlibc_mutex quickExitQueueMutex{};

} // namespace

int at_quick_exit(void (*func)(void)) {
	mlibc::thread_mutex_lock(&quickExitQueueMutex);
	quickExitQueue().push(func);
	mlibc::thread_mutex_unlock(&quickExitQueueMutex);

	return 0;
}

void exit(int status) {
	// for concurrent calls to exit() or quick_exit(), all but the first shall block until termination
	// see https://austingroupbugs.net/view.php?id=1845
	mlibc::thread_mutex_lock(&exit_mutex);

	mlibc::processIsExiting.store(true, std::memory_order_relaxed);

	__mlibc_do_finalize();
	mlibc::sysdep<Exit>(status);
}

void _Exit(int status) {
	mlibc::sysdep<Exit>(status);
}

// getenv() is provided by POSIX
void quick_exit(int status) {
	mlibc::thread_mutex_lock(&quickExitQueueMutex);

	while (!quickExitQueue().empty()) {
		auto func = quickExitQueue().pop();
		func();
	}

	mlibc::sysdep<Exit>(status);
}

extern char **environ;

int system(const char *command) {
#if __MLIBC_POSIX_OPTION
	// with the POSIX option, the shell always runs through posix_spawn()
	MLIBC_CHECK_OR_ENOSYS(
	    (mlibc::IsImplemented<PosixSpawn>
	     || (mlibc::IsImplemented<Fork> && mlibc::IsImplemented<Execve>))
	        && mlibc::IsImplemented<Waitpid> && mlibc::IsImplemented<Sigprocmask>
	        && mlibc::IsImplemented<Sigaction>,
	    -1
	);

	if (!command)
		return 1;

	// save the caller's current state and then ignore SIGINT/SIGQUIT and
	// block SIGCHLD to protect it while the command runs
	struct sigaction new_sa, old_int, old_quit;
	sigset_t new_mask, old_mask;

	new_sa.sa_handler = SIG_IGN;
	new_sa.sa_flags = 0;
	sigemptyset(&new_sa.sa_mask);
	mlibc::sysdep_or_panic<Sigaction>(SIGINT, &new_sa, &old_int);
	mlibc::sysdep_or_panic<Sigaction>(SIGQUIT, &new_sa, &old_quit);

	sigemptyset(&new_mask);
	sigaddset(&new_mask, SIGCHLD);
	mlibc::sysdep_or_panic<Sigprocmask>(SIG_BLOCK, &new_mask, &old_mask);

	// build the child's state: use the caller's original mask, and
	// SIGINT and SIGQUIT go back to defaults unless the caller was already ignoring them
	sigset_t defaults;
	sigemptyset(&defaults);
	if (old_int.sa_handler != SIG_IGN)
		sigaddset(&defaults, SIGINT);
	if (old_quit.sa_handler != SIG_IGN)
		sigaddset(&defaults, SIGQUIT);

	posix_spawnattr_t attr;
	posix_spawnattr_init(&attr);
	posix_spawnattr_setsigmask(&attr, &old_mask);
	posix_spawnattr_setsigdefault(&attr, &defaults);
	posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);

	const char *args[] = {"sh", "-c", "--", command, nullptr};

	int status = -1;
	pid_t child;
	// start shell and wait for it to exit
	int ret = posix_spawn(&child, "/bin/sh", nullptr, &attr, const_cast<char **>(args), environ);
	if (ret) {
		if (ret == ENOENT || ret == ENOTDIR || ret == EACCES || ret == ENOEXEC || ret == E2BIG) {
			// a shell that could not be executed reports exit status 127
			status = W_EXITCODE(127, 0);
		} else {
			// the child process could not be created
			errno = ret;
			status = -1;
		}
	} else {
		int e;
		pid_t unused;
		while ((e = mlibc::sysdep_or_panic<Waitpid>(child, &status, 0, nullptr, &unused)) == EINTR)
			;
		if (e) {
			errno = e;
			status = -1;
		}
	}
	posix_spawnattr_destroy(&attr);

	// restore the caller's old state and return
	mlibc::sysdep_or_panic<Sigaction>(SIGINT, &old_int, nullptr);
	mlibc::sysdep_or_panic<Sigaction>(SIGQUIT, &old_quit, nullptr);
	mlibc::sysdep_or_panic<Sigprocmask>(SIG_SETMASK, &old_mask, nullptr);

	return status;
#else
	int status = -1;
	pid_t child;

	MLIBC_CHECK_OR_ENOSYS(
	    mlibc::IsImplemented<Fork> && mlibc::IsImplemented<Waitpid> && mlibc::IsImplemented<Execve>
	        && mlibc::IsImplemented<Sigprocmask> && mlibc::IsImplemented<Sigaction>,
	    -1
	);

	if (!command) {
		return 1;
	}

	struct sigaction new_sa, old_int, old_quit;
	sigset_t new_mask, old_mask;

	new_sa.sa_handler = SIG_IGN;
	new_sa.sa_flags = 0;
	sigemptyset(&new_sa.sa_mask);
	mlibc::sysdep_or_panic<Sigaction>(SIGINT, &new_sa, &old_int);
	mlibc::sysdep_or_panic<Sigaction>(SIGQUIT, &new_sa, &old_quit);

	sigemptyset(&new_mask);
	sigaddset(&new_mask, SIGCHLD);
	mlibc::sysdep_or_panic<Sigprocmask>(SIG_BLOCK, &new_mask, &old_mask);

	if (int e = mlibc::sysdep_or_panic<Fork>(&child)) {
		errno = e;
	} else if (!child) {
		// update the cached TID in the TCB
		auto self = mlibc::get_current_tcb();
		__atomic_store_n(&self->tid, mlibc::refetch_tid(), __ATOMIC_RELAXED);

		mlibc::sysdep_or_panic<Sigaction>(SIGINT, &old_int, nullptr);
		mlibc::sysdep_or_panic<Sigaction>(SIGQUIT, &old_quit, nullptr);
		mlibc::sysdep_or_panic<Sigprocmask>(SIG_SETMASK, &old_mask, nullptr);

		const char *args[] = {"sh", "-c", "--", command, nullptr};

		mlibc::sysdep_or_panic<Execve>("/bin/sh", const_cast<char **>(args), environ);
		_Exit(127);
	} else {
		int err;
		pid_t unused;

		while ((err = mlibc::sysdep_or_panic<Waitpid>(child, &status, 0, nullptr, &unused))
		       == EINTR)
			;
		if (err) {
			errno = err;
			status = -1;
		}
	}

	mlibc::sysdep_or_panic<Sigaction>(SIGINT, &old_int, nullptr);
	mlibc::sysdep_or_panic<Sigaction>(SIGQUIT, &old_quit, nullptr);
	mlibc::sysdep_or_panic<Sigprocmask>(SIG_SETMASK, &old_mask, nullptr);

	return status;
#endif // __MLIBC_POSIX_OPTION
}

char *mktemp(char *) {
	__ensure(!"Not implemented");
	__builtin_unreachable();
}

void *bsearch(const void *key, const void *base, size_t count, size_t size,
		int (*compare)(const void *, const void *)) {
	// Invariant: Element is in the interval [i, j).
	size_t i = 0;
	size_t j = count;

	while(i < j) {
		size_t k = (j - i) / 2;
		auto element = reinterpret_cast<const char *>(base) + (i + k) * size;
		auto res = compare(key, element);
		if(res < 0) {
			j = i + k;
		}else if(res > 0) {
			i = i + k + 1;
		}else{
			return const_cast<char *>(element);
		}
	}
	__ensure(i == j);

	return nullptr;
}

template<typename Compare>
static void qsort_impl(void *base, size_t count, size_t size, Compare compare) {
	auto compare_idx = [&] (size_t i, size_t j) -> int {
		auto *pi = reinterpret_cast<uint8_t *>(base) + i * size;
		auto *pj = reinterpret_cast<uint8_t *>(base) + j * size;
		return compare(pi, pj);
	};

	auto swap_idx = [&] (size_t i, size_t j) {
		auto *pi = reinterpret_cast<uint8_t *>(base) + i * size;
		auto *pj = reinterpret_cast<uint8_t *>(base) + j * size;
		for (size_t k = 0; k < size; ++k) {
			std::swap(pi[k], pj[k]);
		}
	};

	// Partition the range [begin, end) and return the position of the pivot.
	auto partition = [&] (size_t begin, size_t end) -> size_t {
		__ensure(begin < end);
		// Invariant: every element before i is compares smaller or equal to the pivot.
		auto pivot = end - 1;
		size_t i = begin;
		for (size_t j = begin; j < pivot; ++j) {
			if (compare_idx(j, pivot) <= 0) {
				swap_idx(i, j);
				++i;
			}
		}
		swap_idx(i, pivot);
		return i;
	};

	// Sort the range [begin, end).
	// TODO: If we are doing more than C * log_2(n) iterations for some C,
	//       fall back to a guaranteed O(log n) implementation.
	auto quick_sort = [&] (this auto self, size_t begin, size_t end) {
		__ensure(begin <= end);
		if (end - begin <= 1)
			return;
		auto pivot = partition(begin, end);
		self(begin, pivot);
		self(pivot + 1, end);
	};

	quick_sort(0, count);
}

void qsort(void *base, size_t count, size_t size,
		int (*compare)(const void *, const void *)) {
	qsort_impl(base, count, size, [compare] (const void *a, const void *b) {
		return compare(a, b);
	});
}

void qsort_r(void *base, size_t count, size_t size,
		int (*compare)(const void *, const void *, void *),
		void *arg) {
	qsort_impl(base, count, size, [compare, arg] (const void *a, const void *b) {
		return compare(a, b, arg);
	});
}

int abs(int num) {
	return num < 0 ? -num : num;
}

long labs(long num) {
	return num < 0 ? -num : num;
}

long long llabs(long long num) {
	return num < 0 ? -num : num;
}

div_t div(int number, int denom) {
	div_t r;
	r.quot = number / denom;
	r.rem = number % denom;
	return r;
}

ldiv_t ldiv(long number, long denom) {
	ldiv_t r;
	r.quot = number / denom;
	r.rem = number % denom;
	return r;
}

lldiv_t lldiv(long long number, long long denom) {
	lldiv_t r;
	r.quot = number / denom;
	r.rem = number % denom;
	return r;
}

int mblen(const char *mbs, size_t mb_limit) {
	auto cc = mlibc::current_charcode();
	wchar_t wc;
	mlibc::code_seq<const char> nseq{mbs, mbs + mb_limit};
	mlibc::code_seq<wchar_t> wseq{&wc, &wc + 1};

	if(!mbs) {
		mblen_state = __MLIBC_MBSTATE_INITIALIZER;
		return cc->has_shift_states;
	}

	auto e = cc->decode_wtranscode(nseq, wseq, mblen_state);
	if(e == mlibc::transcode_status::input_exhausted || e == mlibc::transcode_status::output_exhausted) {
		return nseq.it - mbs;
	} else if(e == mlibc::transcode_status::null_terminator) {
		return 0;
	} else {
		__ensure(e == mlibc::transcode_status::illegal_input || e == mlibc::transcode_status::input_underflow);
		errno = EILSEQ;
		return -1;
	}
}

int mbtowc(wchar_t *__restrict wc, const char *__restrict mb, size_t max_size) {
	auto cc = mlibc::current_charcode();

	// If wc is NULL, decode into a single local character which we discard
	// to obtain the length.
	wchar_t tmp_wc;
	if (!wc)
		wc = &tmp_wc;

	if (mb) {
		if (*mb) {
			if (max_size == 0) {
				errno = EILSEQ;
				return -1;
			}

			mlibc::code_seq<wchar_t> wseq{wc, wc + 1};
			mlibc::code_seq<const char> nseq{mb, mb + frg::min(max_size, MB_CUR_MAX)};
			auto e = cc->decode_wtranscode(nseq, wseq, mbtowc_state);
			switch(e) {
				// We keep the state, so we can simply return here.
				case mlibc::transcode_status::input_underflow:
				case mlibc::transcode_status::input_exhausted:
				case mlibc::transcode_status::output_exhausted:
				case mlibc::transcode_status::null_terminator: {
					return nseq.it - mb;
				}
				case mlibc::transcode_status::illegal_input: {
					errno = EILSEQ;
					return -1;
				}
				case mlibc::transcode_status::output_overflow: {
					__ensure(!"unexpected transcode error");
				}
			}
			__builtin_unreachable();
		} else {
			*wc = L'\0';
			return 0; // When mbs is a null byte, return 0
		}
	} else {
		mblen_state = __MLIBC_MBSTATE_INITIALIZER;
		return cc->has_shift_states;
	}
}

int wctomb(char *s, wchar_t wc) {
	static mbstate_t state;

	if (s == nullptr) {
		memset(&state, 0, sizeof(state));
		return 0;
	}

    return wcrtomb(s, wc, &state);
}

size_t mbstowcs(wchar_t *__restrict wcs, const char *__restrict mbs, size_t wc_limit) {
	auto cc = mlibc::current_charcode();
	__mlibc_mbstate st = __MLIBC_MBSTATE_INITIALIZER;
	mlibc::code_seq<const char> nseq{mbs, nullptr};
	mlibc::code_seq<wchar_t> wseq{wcs, wcs + wc_limit};

	if(!wcs) {
		size_t size;
		if(auto e = cc->decode_wtranscode_length(nseq, &size, st); e != mlibc::transcode_status::null_terminator && e != mlibc::transcode_status::input_exhausted) {
			__ensure(e == mlibc::transcode_status::illegal_input || e == mlibc::transcode_status::input_underflow);
			errno = EILSEQ;
			return static_cast<size_t>(-1);
		}
		return size;
	}

	auto e = cc->decode_wtranscode(nseq, wseq, st);
	if(e != mlibc::transcode_status::null_terminator && e != mlibc::transcode_status::output_exhausted) {
		__ensure(e != mlibc::transcode_status::input_exhausted);
		errno = EILSEQ;
		return size_t(-1);
	}else{
		size_t n = wseq.it - wcs;
		if(n < wc_limit) // Null-terminate resulting wide string.
			wcs[n] = 0;
		return n;
	}
}

size_t wcstombs(char *__restrict mb_string, const wchar_t *__restrict wc_string, size_t max_size) {
	const wchar_t *wcs = wc_string;
	return wcsrtombs(mb_string, &wcs, max_size, nullptr);
}

void free(void *ptr) {
	// TODO: Print PID only if POSIX option is enabled.
	if (mlibc::globalConfig().debugMalloc) {
		mlibc::infoLogger() << "mlibc (PID ?): free() on "
				<< ptr << frg::endlog;
		if((uintptr_t)ptr & 1)
			mlibc::infoLogger() << __builtin_return_address(0) << frg::endlog;
	}
	getAllocator().free(ptr);
}

void *malloc(size_t size) {
	auto nptr = getAllocator().allocate(size);
	if (!nptr)
		errno = ENOMEM;
	// TODO: Print PID only if POSIX option is enabled.
	if (mlibc::globalConfig().debugMalloc)
		mlibc::infoLogger() << "mlibc (PID ?): malloc() returns "
				<< nptr << frg::endlog;
	return nptr;
}

void *realloc(void *ptr, size_t size) {
	auto nptr = getAllocator().reallocate(ptr, size);
	if (!nptr && size)
		errno = ENOMEM;
	// TODO: Print PID only if POSIX option is enabled.
	if (mlibc::globalConfig().debugMalloc)
		mlibc::infoLogger() << "mlibc (PID ?): realloc() on "
				<< ptr << " returns " << nptr << frg::endlog;
	return nptr;
}

int posix_memalign(void **out, size_t align, size_t size) {
	if(align < sizeof(void *))
		return EINVAL;
	if(align & (align - 1)) // Make sure that align is a power of two.
		return EINVAL;
	auto p = getAllocator().allocate(size, align);
	if(!p)
		return ENOMEM;
	*out = p;
	return 0;
}
