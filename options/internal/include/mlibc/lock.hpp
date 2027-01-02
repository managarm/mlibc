#ifndef MLIBC_LOCK_HPP
#define MLIBC_LOCK_HPP

#include <errno.h>
#include <stdint.h>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/debug.hpp>
#include <mlibc/tid.hpp>
#include <bits/ensure.h>

// alignas(4) is specified for the benefit of m68k, where default alignment is
// 2 bytes for a uint32_t, while the futex syscall requires 4-byte alignment.
// It is a no-op on any other architecture.

template<bool Recursive>
struct alignas(4) FutexLockImpl {
	constexpr FutexLockImpl() : _state{0}, _recursion{0} { }

	FutexLockImpl(const FutexLockImpl &) = delete;

	FutexLockImpl &operator= (const FutexLockImpl &) = delete;

	static constexpr uint32_t waitersBit = (1 << 31);
	static constexpr uint32_t ownerMask = (static_cast<uint32_t>(1) << 30) - 1;

	void lock() {
		unsigned int this_tid = mlibc::this_tid();
		unsigned int expected = 0;
		// unlock() only wakes a single waiter. Once we have waited, there may be others that still
		// sleep, so we need to take the lock with the waiters flag set.
		unsigned int waited = 0;

		while(true) {
			if(!expected) {
				// Try to take the mutex here.
				if (__atomic_compare_exchange_n(
				        &_state,
				        &expected,
				        this_tid | waited,
				        false,
				        __ATOMIC_ACQUIRE,
				        __ATOMIC_ACQUIRE
				    )) {
					if constexpr (Recursive) {
						__ensure(!_recursion);
						_recursion = 1;
					}
					return;
				}
			}else{
				// If this (recursive) mutex is already owned by us, increment the recursion level.
				if((expected & ownerMask) == this_tid) {
					if constexpr (Recursive)
						++_recursion;
					else
						mlibc::panicLogger() << "mlibc: FutexLock deadlock detected!" << frg::endlog;
					return;
				}

				// Wait on the futex if the waiters flag is set.
				if(expected & waitersBit) {
					int e = mlibc::sysdep<FutexWait>((int *)&_state, expected, nullptr);

					// If the wait returns EAGAIN, that means that the waitersBit was just unset by
					// some other thread. In this case, we should loop back around.
					// Also loop around in case of a signal interrupting the wait
					if (e && e != EAGAIN && e != EINTR)
						mlibc::panicLogger() << "sys_futex_wait() failed with error code " << e << frg::endlog;

					// Opportunistically try to take the lock after we wake up.
					expected = 0;
					waited = waitersBit;
				}else{
					// Otherwise we have to set the waiters flag first.
					unsigned int desired = expected | waitersBit;
					if(__atomic_compare_exchange_n((int *)&_state,
							reinterpret_cast<int*>(&expected), desired, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
						expected = desired;
				}
			}
		}
	}

	bool try_lock() {
		unsigned int this_tid = mlibc::this_tid();
		unsigned int expected = __atomic_load_n(&_state, __ATOMIC_RELAXED);

		if(!expected) {
			// Try to take the mutex here.
			if(__atomic_compare_exchange_n(&_state,
							&expected, this_tid, false, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE)) {
				if constexpr (Recursive)
					_recursion = 1;
				return true;
			}
		} else {
			// If this (recursive) mutex is already owned by us, increment the recursion level.
			if((expected & ownerMask) == this_tid) {
				if constexpr (Recursive) {
					__ensure(_recursion);
					++_recursion;
					return true;
				} else {
					return false;
				}
			}
		}

		return false;
	}

	void unlock() {
		// Decrement the recursion level and unlock if we hit zero.
		if constexpr (Recursive) {
			__ensure(_recursion);
			if(--_recursion)
				return;
		}

		// Reset the mutex to the unlocked state.
		auto state = __atomic_exchange_n(&_state, 0, __ATOMIC_RELEASE);
		__ensure((state & ownerMask) == mlibc::this_tid());

		if(state & waitersBit) {
			// Wake one thread if there were waiters. Since the mutex might not exist at this
			// location anymore, we must conservatively ignore EACCES and EINVAL which may occur as
			// a result.
			int e = mlibc::sysdep<FutexWake>((int *)&_state, false);
			__ensure(e >= 0 || e == EACCES || e == EINVAL);
		}
	}

	// Only valid in the single-threaded child immediately after fork().
	void reset_after_fork() {
		_recursion = 0;
		__atomic_store_n(&_state, 0, __ATOMIC_RELAXED);
	}

	// Only valid in the single-threaded child immediately after fork().
	// Preserve ownership if the surviving thread held this lock before fork().
	void rebind_after_fork(unsigned int parent_tid) {
		auto state = __atomic_load_n(&_state, __ATOMIC_RELAXED);
		if((state & ownerMask) != parent_tid) {
			reset_after_fork();
			return;
		}

		if constexpr (Recursive)
			__ensure(_recursion);
		__atomic_store_n(&_state, mlibc::this_tid(), __ATOMIC_RELAXED);
	}
private:
	uint32_t _state;
	uint32_t _recursion;
};

using FutexLock = FutexLockImpl<false>;
using RecursiveFutexLock = FutexLockImpl<true>;

#endif
