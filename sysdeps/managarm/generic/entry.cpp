#include <pthread.h>
#include <stdlib.h>
#include <sys/auxv.h>

#include <frg/eternal.hpp>

#include <bits/ensure.h>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/debug.hpp>
#include <mlibc/elf/startup.h>
#include <mlibc/posix-pipe.hpp>

#include <protocols/posix/data.hpp>
#include <protocols/posix/supercalls.hpp>

extern "C" uintptr_t *__dlapi_entrystack();
extern "C" void __dlapi_enter(uintptr_t *);

// declared in posix-pipe.hpp
thread_local Queue globalQueue;

// TODO: clock tracker page and file table don't need to be thread-local!
thread_local HelHandle __mlibc_posix_lane;
thread_local void *__mlibc_clk_tracker_page;

namespace {
thread_local unsigned __mlibc_gsf_nesting;
thread_local posix::ThreadPage *__mlibc_cached_thread_page;
thread_local posix::FdSlot *cachedFileTable;
thread_local size_t cachedFileTableSize;

// This construction is a bit weird: Even though the variables above
// are thread_local we still protect their initialization with a pthread_once_t
// (instead of using a C++ constructor).
// We do this in order to able to clear the pthread_once_t after a fork.
thread_local pthread_once_t has_cached_infos = PTHREAD_ONCE_INIT;

void actuallyCacheInfos() {
	posix::ManagarmProcessData data;
	HEL_CHECK(
	    helSyscall2(kHelCallSuper + posix::superGetProcessData, reinterpret_cast<HelWord>(&data), sizeof(posix::ManagarmProcessData))
	);

	__mlibc_posix_lane = data.posixLane;
	__mlibc_cached_thread_page = data.threadPage;
	cachedFileTable = data.fileTable;
	cachedFileTableSize = data.fileTableSize;
	__mlibc_clk_tracker_page = data.clockTrackerPage;
}
} // namespace

SignalGuard::SignalGuard() {
	pthread_once(&has_cached_infos, &actuallyCacheInfos);
	if (!__mlibc_cached_thread_page)
		return;

	if (!__mlibc_gsf_nesting)
		__atomic_store_n(&__mlibc_cached_thread_page->globalSignalFlag, 1, __ATOMIC_RELAXED);
	__mlibc_gsf_nesting++;
}

SignalGuard::~SignalGuard() {
	pthread_once(&has_cached_infos, &actuallyCacheInfos);
	if (!__mlibc_cached_thread_page)
		return;

	__ensure(__mlibc_gsf_nesting > 0);
	__mlibc_gsf_nesting--;
	if (!__mlibc_gsf_nesting) {
		unsigned int result =
		    __atomic_exchange_n(&__mlibc_cached_thread_page->globalSignalFlag, 0, __ATOMIC_RELAXED);
		if (result == 2) {
			HEL_CHECK(helSyscall0(kHelCallSuper + posix::superSigRaise));
		} else {
			__ensure(result == 1);
		}
	}
}

SysdepsPool &getSysdepsPool() {
	// Use frg::eternal to prevent a call to __cxa_atexit().
	// This is necessary because __cxa_atexit() calls this function.
	// TODO: Investigate/fix this.
	static thread_local frg::eternal<SysdepsPool> pool;
	return pool.get();
}

constinit SysdepsAllocator sysdepsAllocator;

HelHandle getPosixLane() {
	cacheFileTable();
	return __mlibc_posix_lane;
}

posix::FdSlot *cacheFileTable() {
	// TODO: Make sure that this is signal-safe (it is called e.g. by sys_clock_get()).
	pthread_once(&has_cached_infos, &actuallyCacheInfos);
	return cachedFileTable;
}

HelHandle getHandleForFd(int fd) {
	cacheFileTable();
	if (static_cast<size_t>(fd) >= cachedFileTableSize)
		return 0;

	// Reading only the handle does not require the seqlock; a relaxed load suffices.
	return __atomic_load_n(&cachedFileTable[fd].handle, __ATOMIC_RELAXED);
}

frg::tuple<HelHandle, uint64_t> getDescriptorForFd(int fd) {
	cacheFileTable();
	if (static_cast<size_t>(fd) >= cachedFileTableSize)
		return {0, 0};

	auto slot = &cachedFileTable[fd];
	HelHandle handle;
	uint64_t fdPersonality;
	uint64_t seq;
	// Seqlock read: retry while an update is in progress or the sequence changed.
	do {
		seq = __atomic_load_n(&slot->sequence, __ATOMIC_ACQUIRE);
		handle = __atomic_load_n(&slot->handle, __ATOMIC_RELAXED);
		fdPersonality = __atomic_load_n(&slot->fdPersonality, __ATOMIC_RELAXED);
		__atomic_thread_fence(__ATOMIC_ACQUIRE);
	} while ((seq & 1) || seq != __atomic_load_n(&slot->sequence, __ATOMIC_ACQUIRE));
	return {handle, fdPersonality};
}

size_t getFileTableSize() {
	cacheFileTable();
	return cachedFileTableSize;
}

void clearCachedInfos() { has_cached_infos = PTHREAD_ONCE_INIT; }

bool cancellationRequested() {
	pthread_once(&has_cached_infos, &actuallyCacheInfos);
	if (!__mlibc_cached_thread_page)
		return false;
	auto gsf = __atomic_load_n(&__mlibc_cached_thread_page->globalSignalFlag, __ATOMIC_RELAXED);
	// Precondition: this function must only be called in a SignalGuard.
	__ensure(gsf);
	// globalSignalFlag == 2 means that this thread accepted a signal that is delivery at guard exit.
	// In-flight cancellable operations must be cancelled so the guard can end.
	return gsf == 2;
}

void setQueueHandle(HelHandle queue) {
	pthread_once(&has_cached_infos, &actuallyCacheInfos);
	if (__mlibc_cached_thread_page)
		__mlibc_cached_thread_page->queueHandle = queue;
}

namespace {
thread_local uint64_t cancellationId = 1;
} // namespace

uint64_t allocateCancellationId() { return cancellationId++; }

extern char **environ;

extern "C" void
__mlibc_entry(uintptr_t *entry_stack, int (*main_fn)(int argc, char *argv[], char *env[])) {
	__dlapi_enter(entry_stack);
	auto result = main_fn(mlibc::entry_stack.argc, mlibc::entry_stack.argv, environ);
	exit(result);
}
