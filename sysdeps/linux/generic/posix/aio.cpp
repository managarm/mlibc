#include <linux/futex.h>
#include <linux/io_uring.h>

#include <abi-bits/fcntl.h>
#include <aio.h>
#include <bits/ensure.h>
#include <errno.h>
#include <expected>
#include <fcntl.h>
#include <frg/list.hpp>
#include <frg/scope_exit.hpp>
#include <frg/vector.hpp>
#include <limits.h>
#include <mlibc-config.h>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/allocator.hpp>
#include <mlibc/threads.hpp>
#include <mlibc/time-helpers.hpp>
#include <optional>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <type_traits>

#include "../cxx-syscall.hpp"

namespace mlibc {

enum class AioOpState : int {
	invalid,
	success,
	in_progress,
	cancelled,
};

template <typename T>
struct BasicAioCbView {
	T *cb_;

	explicit constexpr BasicAioCbView(T *cb) noexcept : cb_{cb} {}

	[[nodiscard]] inline AioOpState get_state() const noexcept {
		return AioOpState(__atomic_load_n(&cb_->__state, __ATOMIC_ACQUIRE));
	}

	// Reset the result and error fields.
	inline void reset_operation_result() const noexcept
	    requires(!std::is_const_v<T>)
	{
		cb_->__res = 0;
		cb_->__err = 0;
	}

	// Set the outcome (return value and error code) of an operation in the aiocb.
	inline void set_operation_result(std::expected<ssize_t, int> result) const noexcept
	    requires(!std::is_const_v<T>)
	{
		cb_->__res = result.value_or(-1);
		cb_->__err = result.error_or(0);
	}

	// Atomically set the state with release semantics.
	inline void set_state(AioOpState state) const noexcept
	    requires(!std::is_const_v<T>)
	{
		__atomic_store_n(&cb_->__state, std::to_underlying(state), __ATOMIC_RELEASE);
	}
};

using AioCbView = BasicAioCbView<struct aiocb>;
using ConstAioCbView = BasicAioCbView<const struct aiocb>;

namespace {

constexpr size_t maxRwLen =
    std::numeric_limits<decltype(io_uring_sqe::len)>::max() & ~size_t{0xFFF};

#if __INTPTR_WIDTH__ == 64
constexpr int futexSyscall = SYS_futex;
#else
constexpr int futexSyscall = SYS_futex_time64;
#endif

// Wait on a process-private futex. `deadline` is an absolute CLOCK_MONOTONIC time, or nullptr.
int futexWait(int *pointer, int expected, const struct timespec *deadline, bool cancellable) {
	constexpr int op = FUTEX_WAIT_BITSET | FUTEX_PRIVATE_FLAG;
	constexpr int bitset = static_cast<int>(FUTEX_BITSET_MATCH_ANY);
	sc_result_t ret;
	if (cancellable)
		ret = do_cp_syscall(futexSyscall, pointer, op, expected, deadline, nullptr, bitset);
	else
		ret = do_syscall(futexSyscall, pointer, op, expected, deadline, nullptr, bitset);
	return sc_error(ret);
}

void futexWake(int *pointer) {
	do_syscall(futexSyscall, pointer, FUTEX_WAKE | FUTEX_PRIVATE_FLAG, INT_MAX);
}

// mlibc construct to track a SQ ring
struct io_sq_ring {
	unsigned *head;
	unsigned *tail;
	unsigned *ring_mask;
	unsigned *ring_entries;
	unsigned *flags;
	unsigned *array;
};

// mlibc construct to track a CQ ring
struct io_cq_ring {
	unsigned *head;
	unsigned *tail;
	unsigned *ring_mask;
	unsigned *ring_entries;
	struct io_uring_cqe *cqes;
};

struct io_uring_instance {
	int fd;
	io_sq_ring sq;
	io_cq_ring cq;
	io_uring_sqe *sqes;

	void setup();

	void register_eventfd(int evfd) {
		auto ret = do_syscall(SYS_io_uring_register, fd, IORING_REGISTER_EVENTFD, &evfd, 1);
		__ensure(!sc_error(ret));
	}

	std::expected<int, int> enter(
	    unsigned int to_submit, unsigned int min_complete, unsigned int flags, const sigset_t *sig
	);

	// Submit a single SQE to the kernel. If this fails, the SQE was not consumed.
	std::expected<void, int> submit(const io_uring_sqe &src) {
		// Every SQE is submitted right away, hence the SQ ring is always empty here.
		unsigned tail = *sq.tail;
		__ensure(tail == __atomic_load_n(sq.head, __ATOMIC_ACQUIRE));

		unsigned index = tail & *sq.ring_mask;
		sqes[index] = src;
		sq.array[index] = index;
		__atomic_store_n(sq.tail, tail + 1, __ATOMIC_RELEASE);

		while (true) {
			auto res = enter(1, 0, 0, nullptr);
			if (!res && res.error() == EINTR)
				continue;
			if (res && *res == 1)
				return {};

			// The kernel did not consume the SQE, take it back.
			__atomic_store_n(sq.tail, tail, __ATOMIC_RELEASE);
			return std::unexpected{res ? EAGAIN : res.error()};
		}
	}

	// Whether the kernel holds back CQEs that did not fit into the CQ ring.
	bool cq_overflown() {
		return __atomic_load_n(sq.flags, __ATOMIC_ACQUIRE) & IORING_SQ_CQ_OVERFLOW;
	}

	// Ask the kernel to move CQEs that were held back into the (now drained) CQ ring.
	void flush_overflow() {
		enter(0, 0, IORING_ENTER_GETEVENTS, nullptr);
	}
};

constexpr size_t io_uring_entries = 64;

void io_uring_instance::setup() {
	struct io_uring_params p;
	memset(&p, 0, sizeof(p));

	// Note that io_uring file descriptors are always close-on-exec.
	auto syscall_ret = do_syscall(SYS_io_uring_setup, io_uring_entries, &p);
	__ensure(!sc_error(syscall_ret));
	fd = sc_int_result<int>(syscall_ret);

	// 1. Map Submission Queue SQ and SQEs
	int sq_ring_sz = p.sq_off.array + p.sq_entries * sizeof(unsigned);

	void *sq_ptr = nullptr;
	int ret = sysdep<VmMap>(
	    nullptr,
	    sq_ring_sz,
	    PROT_READ | PROT_WRITE,
	    MAP_SHARED | MAP_POPULATE,
	    fd,
	    IORING_OFF_SQ_RING,
	    &sq_ptr
	);
	__ensure(ret == 0);

	sq.head = reinterpret_cast<unsigned *>(reinterpret_cast<uintptr_t>(sq_ptr) + p.sq_off.head);
	sq.tail = reinterpret_cast<unsigned *>(reinterpret_cast<uintptr_t>(sq_ptr) + p.sq_off.tail);
	sq.ring_mask =
	    reinterpret_cast<unsigned *>(reinterpret_cast<uintptr_t>(sq_ptr) + p.sq_off.ring_mask);
	sq.ring_entries =
	    reinterpret_cast<unsigned *>(reinterpret_cast<uintptr_t>(sq_ptr) + p.sq_off.ring_entries);
	sq.flags = reinterpret_cast<unsigned *>(reinterpret_cast<uintptr_t>(sq_ptr) + p.sq_off.flags);
	sq.array = reinterpret_cast<unsigned *>(reinterpret_cast<uintptr_t>(sq_ptr) + p.sq_off.array);

	// Map the actual SQE array
	size_t sqes_sz = p.sq_entries * sizeof(struct io_uring_sqe);
	ret = sysdep<VmMap>(
	    nullptr,
	    sqes_sz,
	    PROT_READ | PROT_WRITE,
	    MAP_SHARED | MAP_POPULATE,
	    fd,
	    IORING_OFF_SQES,
	    reinterpret_cast<void **>(&sqes)
	);
	__ensure(ret == 0);

	// 2. Map Completion Queue CQ
	size_t cq_ring_sz = p.cq_off.cqes + p.cq_entries * sizeof(struct io_uring_cqe);
	void *cq_ptr = nullptr;
	ret = sysdep<VmMap>(
	    nullptr,
	    cq_ring_sz,
	    PROT_READ | PROT_WRITE,
	    MAP_SHARED | MAP_POPULATE,
	    fd,
	    IORING_OFF_CQ_RING,
	    &cq_ptr
	);
	__ensure(ret == 0);

	cq.head = reinterpret_cast<unsigned *>(reinterpret_cast<uintptr_t>(cq_ptr) + p.cq_off.head);
	cq.tail = reinterpret_cast<unsigned *>(reinterpret_cast<uintptr_t>(cq_ptr) + p.cq_off.tail);
	cq.ring_mask =
	    reinterpret_cast<unsigned *>(reinterpret_cast<uintptr_t>(cq_ptr) + p.cq_off.ring_mask);
	cq.ring_entries =
	    reinterpret_cast<unsigned *>(reinterpret_cast<uintptr_t>(cq_ptr) + p.cq_off.ring_entries);
	cq.cqes = reinterpret_cast<io_uring_cqe *>(reinterpret_cast<uintptr_t>(cq_ptr) + p.cq_off.cqes);
}

std::expected<int, int> io_uring_instance::enter(
    unsigned int to_submit, unsigned int min_complete, unsigned int flags, const sigset_t *sig
) {
	auto ret = do_syscall(SYS_io_uring_enter, fd, to_submit, min_complete, flags, sig, _NSIG / 8);
	if (int e = sc_error(ret); e)
		return std::unexpected{e};
	return sc_int_result<int>(ret);
}

struct AioListioContext {
	// Futex word that doubles as a counter for the remaining in-flight requests.
	int pending;
	// Notification delivery mechanism.
	struct sigevent sevp;
	// Set to `true` if the worker is responsible for freeing this struct.
	// Protected by the worker lock.
	bool ownedByContext;
};

enum class AioRequestKind {
	read,
	write,
	fsync,
	cancel,
};

enum class AioRequestLocation {
	none,
	// Waiting in the worker's queue to be submitted.
	queued,
	// Waiting for earlier requests on the same fd to complete before being submitted.
	parked,
	// Submitted to the io_uring.
	inFlight,
	// Completed; only kept alive while cancellation requests still refer to it.
	done,
};

// State shared between an aio_cancel() call and the cancellation requests it issued.
struct AioCancelSync {
	// Futex word counting the cancellation requests that are still outstanding.
	int pending = 0;
	// Outcome of the cancellation requests; protected by the worker lock.
	bool anyCanceled = false;
	bool anyNotCanceled = false;
};

struct AioContext {
	AioRequestKind kind = AioRequestKind::read;
	struct aiocb *parent = nullptr;
	int fildes = -1;
	// For writes: whether the write has to wait for earlier writes on the same fd.
	bool ordered = false;
	// Submission order of requests; protected by the worker lock.
	uint64_t seq = 0;
	// Protected by the worker lock.
	AioRequestLocation location = AioRequestLocation::none;
	io_uring_sqe sqe{};
	// Copy of the notification taken at submission time, as the aiocb may already be
	// reused by the time the notification is delivered.
	struct sigevent sevp{};
	AioListioContext *listioContext = nullptr;

	// The fields below are protected by the worker lock.

	// Number of cancellation requests targeting this request. While this is non-zero, the
	// context is kept alive even after completion, so that its address (which is the
	// io_uring user_data) cannot be reused by a different request in the meantime.
	unsigned cancelRefs = 0;
	// Whether the request completed with ECANCELED.
	bool canceled = false;
	// Cancellation requests that wait for the completion of this request to be processed.
	struct AioContext *deferredCancels = nullptr;

	// For cancellation requests: the targeted request and the aio_cancel() call.
	struct AioContext *cancelTarget = nullptr;
	AioCancelSync *cancelSync = nullptr;
	struct AioContext *nextDeferred = nullptr;

	frg::default_list_hook<AioContext> hook_{};
};

using AioRequestQueue = frg::intrusive_list<
    AioContext,
    frg::locate_member<AioContext, frg::default_list_hook<AioContext>, &AioContext::hook_>>;

struct SpawnThreadContext {
	void (*func)(union sigval);
	sigval val;
};

static void *invokeThreadNotification(void *context) {
	auto ctx = static_cast<SpawnThreadContext *>(context);
	ctx->func(ctx->val);
	frg::destruct<SpawnThreadContext>(getAllocator(), ctx);
	return nullptr;
}

int validateSigevent(const struct sigevent *sevp) {
	switch (sevp->sigev_notify) {
		case SIGEV_NONE:
			return 0;
		case SIGEV_SIGNAL:
		case SIGEV_THREAD_ID:
			// SIGEV_SIGNAL is 0, so zero-initialized aiocbs request signal 0, which is not sent.
			if (sevp->sigev_signo < 0 || sevp->sigev_signo >= _NSIG)
				return EINVAL;
			return 0;
		case SIGEV_THREAD:
			if (!sevp->sigev_notify_function)
				return EINVAL;
			return 0;
		default:
			return EINVAL;
	}
}

static void handleCompletionNotification(const struct sigevent *sevp) {
	if (sevp->sigev_notify == SIGEV_NONE) {
		return;
	} else if (sevp->sigev_notify == SIGEV_SIGNAL || sevp->sigev_notify == SIGEV_THREAD_ID) {
		if (!sevp->sigev_signo)
			return;

		siginfo_t si{};
		si.si_signo = sevp->sigev_signo;
		si.si_code = SI_ASYNCIO;
		si.si_value = sevp->sigev_value;
		si.si_pid = getpid();
		si.si_uid = getuid();

		if (sevp->sigev_notify == SIGEV_SIGNAL)
			do_syscall(SYS_rt_sigqueueinfo, si.si_pid, si.si_signo, &si);
		else
			do_syscall(
			    SYS_rt_tgsigqueueinfo, si.si_pid, sevp->sigev_notify_thread_id, si.si_signo, &si
			);
	} else if (sevp->sigev_notify == SIGEV_THREAD) {
		pthread_attr_t attr;
		pthread_attr_init(&attr);

		frg::scope_exit destroy_attr{[&] { pthread_attr_destroy(&attr); }};

		if (sevp->sigev_notify_attributes) {
			auto to_attr = __mlibc_threadattr::from(&attr);
			auto from_attr = __mlibc_threadattr::from(sevp->sigev_notify_attributes);
			if (to_attr && from_attr) {
				*to_attr = *from_attr;
			}
		}

		int ret = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
		__ensure(!ret);

		pthread_t pthread;
		// We construct the context here, but move ownership to the spawned thread.
		// It is up to the invokeThreadNotification function to destroy the context after use.
		auto threadContext = frg::construct<SpawnThreadContext>(getAllocator());
		threadContext->func = sevp->sigev_notify_function;
		threadContext->val = sevp->sigev_value;
		ret = pthread_create(&pthread, &attr, invokeThreadNotification, threadContext);
		if (ret) {
			mlibc::infoLogger() << frg::fmt(
			    "mlibc: failed to spawn AIO notification thread (error {})", ret
			) << frg::endlog;
			frg::destruct(getAllocator(), threadContext);
		}
	} else {
		// sigevents are validated upon submission.
		__builtin_unreachable();
	}
}

// Notifications that are due after the completion of a request.
struct PendingNotification {
	// Notification of the request itself.
	struct sigevent request{};
	// Notification of the lio_listio() call that the request was part of.
	struct sigevent listio{};

	PendingNotification() {
		request.sigev_notify = SIGEV_NONE;
		listio.sigev_notify = SIGEV_NONE;
	}

	void deliver() const {
		handleCompletionNotification(&request);
		handleCompletionNotification(&listio);
	}
};

struct AioWorkerContext {
	pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

	// The following lists are protected by lock. Every request that has not completed yet
	// is in exactly one of them, as indicated by its `location`.

	// New requests waiting to be submitted to the io_uring, in submission order.
	AioRequestQueue queue;
	// Requests that have to wait for earlier requests on the same fd to complete.
	// This is the case for aio_fsync() and for writes that must be ordered.
	AioRequestQueue parked;
	// Requests that were submitted to the io_uring.
	AioRequestQueue inFlight;

	// Sequence number for the next request; protected by lock.
	uint64_t nextSeq = 0;

	// true if the pthread is set up; protected by lock for first-one-wins semantics
	bool initialized;
	// worker pthread instance; protected by lock for first-one-wins semantics
	pthread_t pthread;

	// eventfd to ring for newly submitted aiocbs
	int submissionFd;
	// eventfd rung by io_uring
	int ringFd;
	// epoll instance for monitoring the eventfds
	int epollFd;

	// not protected by the mutex, as it is only accessed by the worker
	io_uring_instance ring;

	// Futex word that is incremented whenever a request completes; aio_suspend() waits on it.
	int completionSeq;
	// Number of threads waiting in aio_suspend().
	int suspendWaiters;

	// Whether `req` has to wait for earlier requests to complete before it may be submitted.
	bool mustWaitLocked(AioContext *req);
	// Find the next request that may be submitted and remove it from its list.
	AioContext *nextReadyLocked();

	// Submit all requests that are ready to the io_uring.
	void submitReady();
	// Handle all available CQEs on the io_uring.
	void drainIoUring();
	// Consume a single CQE. Returns the notifications that need to be delivered.
	std::optional<PendingNotification> handleCqe(uint64_t userData, int32_t res);
} aioWorker;

// Free a request context once it is not referenced anymore.
void maybeDestroyLocked(AioContext *ctx) {
	if (ctx->location == AioRequestLocation::done && !ctx->cancelRefs)
		frg::destruct(getAllocator(), ctx);
}

// Report the outcome of a cancellation request to its aio_cancel() call and free it.
void finishCancelLocked(AioContext *cancel) {
	auto target = cancel->cancelTarget;
	auto sync = cancel->cancelSync;

	if (target->location != AioRequestLocation::done)
		sync->anyNotCanceled = true;
	else if (target->canceled)
		sync->anyCanceled = true;

	target->cancelRefs--;
	frg::destruct(getAllocator(), cancel);

	if (__atomic_sub_fetch(&sync->pending, 1, __ATOMIC_RELEASE) == 0)
		futexWake(&sync->pending);
}

// Store the result of a request in its aiocb. The request must already be removed from the
// worker's lists. This does not free the context; use maybeDestroyLocked() afterwards.
PendingNotification completeLocked(AioContext *ctx, std::expected<ssize_t, int> result) {
	PendingNotification notification;

	auto aiocb = ctx->parent;
	AioCbView cbv{aiocb};

	ctx->location = AioRequestLocation::done;
	ctx->canceled = !result && result.error() == ECANCELED;
	cbv.set_operation_result(result);
	aiocb->__ctx = nullptr;
	cbv.set_state(ctx->canceled ? AioOpState::cancelled : AioOpState::success);
	notification.request = ctx->sevp;

	// Wake up aio_suspend() callers. This pairs with the seq_cst operations in aio_suspend().
	__atomic_fetch_add(&aioWorker.completionSeq, 1, __ATOMIC_SEQ_CST);
	if (__atomic_load_n(&aioWorker.suspendWaiters, __ATOMIC_SEQ_CST))
		futexWake(&aioWorker.completionSeq);

	if (auto listio = ctx->listioContext; listio) {
		// This must be read before decrementing `pending`: afterwards, the lio_listio() call may
		// free the context without taking the lock. As we hold the lock, it cannot change here.
		bool ownedByContext = listio->ownedByContext;
		if (__atomic_sub_fetch(&listio->pending, 1, __ATOMIC_ACQ_REL) == 0) {
			if (ownedByContext) {
				notification.listio = listio->sevp;
				frg::destruct(getAllocator(), listio);
			} else {
				// The lio_listio() call frees the context once it observes pending == 0.
				futexWake(&listio->pending);
			}
		}
	}

	auto deferred = ctx->deferredCancels;
	ctx->deferredCancels = nullptr;
	while (deferred) {
		auto next = deferred->nextDeferred;
		finishCancelLocked(deferred);
		deferred = next;
	}

	return notification;
}

bool requestsConflict(const AioContext *later, const AioContext *earlier) {
	if (earlier->kind == AioRequestKind::cancel || earlier->fildes != later->fildes
	    || earlier->seq >= later->seq)
		return false;

	// aio_fsync() covers all requests on the fd that were queued before it.
	if (later->kind == AioRequestKind::fsync)
		return true;
	// Writes on O_APPEND or non-seekable fds happen in the order they were queued.
	if (later->kind == AioRequestKind::write && later->ordered)
		return earlier->kind == AioRequestKind::write;
	return false;
}

bool AioWorkerContext::mustWaitLocked(AioContext *req) {
	if (req->kind != AioRequestKind::fsync && !(req->kind == AioRequestKind::write && req->ordered))
		return false;

	for (auto other : inFlight) {
		if (requestsConflict(req, other))
			return true;
	}
	for (auto other : parked) {
		if (requestsConflict(req, other))
			return true;
	}
	return false;
}

AioContext *AioWorkerContext::nextReadyLocked() {
	for (auto it = parked.begin(); it != parked.end(); ++it) {
		auto req = *it;
		if (!mustWaitLocked(req)) {
			parked.erase(it);
			return req;
		}
	}

	while (!queue.empty()) {
		auto req = queue.pop_front();
		if (mustWaitLocked(req)) {
			req->location = AioRequestLocation::parked;
			parked.push_back(req);
			continue;
		}
		return req;
	}

	return nullptr;
}

void AioWorkerContext::submitReady() {
	while (true) {
		AioContext *req = nullptr;

		{
			int ret = pthread_mutex_lock(&lock);
			__ensure(ret == 0);
			frg::scope_exit onExit{[&] { pthread_mutex_unlock(&lock); }};

			req = nextReadyLocked();
			if (!req)
				return;

			req->location = AioRequestLocation::inFlight;
			inFlight.push_back(req);
		}

		auto res = ring.submit(req->sqe);
		for (int attempt = 0; attempt < 3 && !res; attempt++) {
			if (res.error() != EBUSY && res.error() != EAGAIN)
				break;
			// Free up resources by reaping completions before retrying.
			drainIoUring();
			res = ring.submit(req->sqe);
		}

		// Complete the request as if the io_uring had failed it.
		if (!res) {
			if (auto notification = handleCqe(reinterpret_cast<uintptr_t>(req), -res.error());
			    notification)
				notification->deliver();
		}
	}
}

void AioWorkerContext::drainIoUring() {
	while (true) {
		unsigned head = *ring.cq.head;
		unsigned tail = __atomic_load_n(ring.cq.tail, __ATOMIC_ACQUIRE);

		if (head == tail) {
			// CQEs that did not fit into the CQ ring are held back until we ask for them.
			if (!ring.cq_overflown())
				return;
			ring.flush_overflow();
			continue;
		}

		while (head != tail) {
			auto cqe = &ring.cq.cqes[head & *ring.cq.ring_mask];
			auto userData = cqe->user_data;
			auto res = cqe->res;
			head++;
			__atomic_store_n(ring.cq.head, head, __ATOMIC_RELEASE);

			if (auto notification = handleCqe(userData, res); notification)
				notification->deliver();
		}
	}
}

std::optional<PendingNotification> AioWorkerContext::handleCqe(uint64_t userData, int32_t res) {
	int ret = pthread_mutex_lock(&lock);
	__ensure(ret == 0);
	frg::scope_exit onExit{[&] { pthread_mutex_unlock(&lock); }};

	auto ctx = reinterpret_cast<AioContext *>(userData);
	int err = res < 0 ? -res : 0;

	inFlight.erase(inFlight.iterator_to(ctx));

	if (ctx->kind == AioRequestKind::cancel) {
		auto target = ctx->cancelTarget;
		ctx->location = AioRequestLocation::done;

		// If the target was cancelled (or has already completed, which is indicated by ENOENT),
		// its own CQE may still be pending. Only report back once it was processed, so that
		// aio_error() no longer returns EINPROGRESS for it once aio_cancel() returns.
		if ((!err || err == ENOENT) && target->location != AioRequestLocation::done) {
			ctx->nextDeferred = target->deferredCancels;
			target->deferredCancels = ctx;
		} else {
			finishCancelLocked(ctx);
			maybeDestroyLocked(target);
		}
		return std::nullopt;
	}

	auto notification = completeLocked(
	    ctx, err ? std::unexpected{err} : std::expected<ssize_t, int>{static_cast<ssize_t>(res)}
	);
	maybeDestroyLocked(ctx);
	return notification;
}

void *aioWorkerThread(void *) {
	// Block all signals in the worker thread to avoid stealing them from the user threads
	sigset_t set;
	sigfillset(&set);
	pthread_sigmask(SIG_BLOCK, &set, nullptr);

	struct epoll_event events[2];

	while (true) {
		// poll our two eventfds for being readable
		int nfds = epoll_wait(aioWorker.epollFd, events, 2, -1);
		if (nfds < 0) {
			__ensure(errno == EINTR);
			continue;
		}

		// Reset both eventfds before looking for work, so that no wakeup can be lost.
		uint64_t val;
		read(aioWorker.submissionFd, &val, sizeof(val));
		read(aioWorker.ringFd, &val, sizeof(val));

		// Completions may unblock parked requests, so handle them first.
		aioWorker.drainIoUring();
		aioWorker.submitReady();
	}
}

// Wrapper around the fcntl sysdep to handle the va_list argument.
int fcntl_wrapper(int *result, int fd, int cmd, ...) {
	va_list args;
	va_start(args, cmd);
	int ret = sysdep_or_enosys<Fcntl>(fd, cmd, args, result);
	va_end(args);
	return ret;
}

void prepareFork() {
	pthread_mutex_lock(&aioWorker.lock);
}

void parentAfterFork() {
	pthread_mutex_unlock(&aioWorker.lock);
}

void childAfterFork() {
	// Asynchronous I/O operations are not inherited by the child, and the worker thread
	// does not exist in the child either. Forget about the parent's requests.
	if (aioWorker.initialized) {
		close(aioWorker.submissionFd);
		close(aioWorker.ringFd);
		close(aioWorker.epollFd);
		close(aioWorker.ring.fd);
	}

	// The aiocbs of these requests are still marked as in progress and refer to the contexts,
	// which would make aio_cancel() and aio_suspend() wait for them forever. Instead, report
	// them as cancelled. The contexts themselves are leaked.
	auto detach = [](AioRequestQueue &requests) {
		while (!requests.empty()) {
			auto req = requests.pop_front();
			if (req->kind == AioRequestKind::cancel)
				continue;

			AioCbView cbv{req->parent};
			cbv.set_operation_result(std::unexpected{ECANCELED});
			req->parent->__ctx = nullptr;
			cbv.set_state(AioOpState::cancelled);
		}
	};
	detach(aioWorker.queue);
	detach(aioWorker.parked);
	detach(aioWorker.inFlight);
	aioWorker.suspendWaiters = 0;
	__atomic_store_n(&aioWorker.initialized, false, __ATOMIC_RELEASE);
	pthread_mutex_init(&aioWorker.lock, nullptr);
}

void setupObserverThread() {
	if (__atomic_load_n(&aioWorker.initialized, __ATOMIC_ACQUIRE))
		return;

	// This needs to happen without holding the lock, as fork() takes it via prepareFork().
	static pthread_once_t atforkOnce = PTHREAD_ONCE_INIT;
	pthread_once(&atforkOnce, [] {
		int ret = pthread_atfork(prepareFork, parentAfterFork, childAfterFork);
		__ensure(ret == 0);
	});

	int ret = pthread_mutex_lock(&aioWorker.lock);
	__ensure(ret == 0);
	frg::scope_exit onExit{[&] { pthread_mutex_unlock(&aioWorker.lock); }};

	if (__atomic_load_n(&aioWorker.initialized, __ATOMIC_ACQUIRE))
		return;

	// setup worker thread
	aioWorker.submissionFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
	__ensure(aioWorker.submissionFd != -1);
	aioWorker.ringFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
	__ensure(aioWorker.ringFd != -1);
	aioWorker.epollFd = epoll_create1(EPOLL_CLOEXEC);
	__ensure(aioWorker.epollFd != -1);
	aioWorker.ring.setup();
	aioWorker.ring.register_eventfd(aioWorker.ringFd);

	struct epoll_event ev{};
	ev.events = EPOLLIN;
	ev.data.fd = aioWorker.submissionFd;
	ret = epoll_ctl(aioWorker.epollFd, EPOLL_CTL_ADD, aioWorker.submissionFd, &ev);
	__ensure(ret == 0);
	ev.data.fd = aioWorker.ringFd;
	ret = epoll_ctl(aioWorker.epollFd, EPOLL_CTL_ADD, aioWorker.ringFd, &ev);
	__ensure(ret == 0);

	ret = pthread_create(&aioWorker.pthread, nullptr, aioWorkerThread, nullptr);
	__ensure(ret == 0);

	__atomic_store_n(&aioWorker.initialized, true, __ATOMIC_RELEASE);
}

void wakeWorker() {
	uint64_t plusOne = 1;
	auto written = write(aioWorker.submissionFd, &plusOne, sizeof(plusOne));
	__ensure(written == sizeof(plusOne));
}

// Hand the requests over to the worker, preserving their order.
void enqueueRequests(AioRequestQueue &requests) {
	setupObserverThread();

	{
		int ret = pthread_mutex_lock(&aioWorker.lock);
		__ensure(ret == 0);
		frg::scope_exit onExit{[&] { pthread_mutex_unlock(&aioWorker.lock); }};

		while (!requests.empty()) {
			auto req = requests.pop_front();
			req->seq = aioWorker.nextSeq++;
			req->location = AioRequestLocation::queued;
			req->parent->__ctx = req;
			aioWorker.queue.push_back(req);
		}
	}

	wakeWorker();
}

// Writes to O_APPEND or non-seekable fds have to happen in the order they were queued.
std::expected<bool, int> writeNeedsOrdering(int fd) {
	int flags = 0;
	if (fcntl_wrapper(&flags, fd, F_GETFL, 0) || (flags & O_ACCMODE) == O_RDONLY)
		return std::unexpected{EBADF};
	if (flags & O_APPEND)
		return true;

	off_t offset;
	return sysdep<Seek>(fd, 0, SEEK_CUR, &offset) == ESPIPE;
}

// Validate an aiocb and build the request for it. On success, the aiocb is marked as in progress.
std::expected<AioContext *, int>
prepareRequest(struct aiocb *cb, AioRequestKind kind, int fsyncFlags = 0) {
	__ensure(kind != AioRequestKind::cancel);

	if (int e = validateSigevent(&cb->aio_sigevent); e)
		return std::unexpected{e};

	bool ordered = false;
	if (kind == AioRequestKind::read || kind == AioRequestKind::write) {
		// io_uring would interpret an offset of -1 as "use the file position".
		if (cb->aio_nbytes > SSIZE_MAX || cb->aio_offset < 0)
			return std::unexpected{EINVAL};
	}
	if (kind == AioRequestKind::write) {
		auto needsOrdering = writeNeedsOrdering(cb->aio_fildes);
		if (!needsOrdering)
			return std::unexpected{needsOrdering.error()};
		ordered = *needsOrdering;
	}

	auto ctx = frg::construct<AioContext>(getAllocator());
	ctx->kind = kind;
	ctx->parent = cb;
	ctx->fildes = cb->aio_fildes;
	ctx->ordered = ordered;
	ctx->sevp = cb->aio_sigevent;

	auto sqe = &ctx->sqe;
	sqe->fd = cb->aio_fildes;
	sqe->user_data = reinterpret_cast<uintptr_t>(ctx);
	if (kind == AioRequestKind::fsync) {
		sqe->opcode = IORING_OP_FSYNC;
		sqe->fsync_flags = fsyncFlags;
	} else {
		sqe->opcode = (kind == AioRequestKind::read) ? IORING_OP_READ : IORING_OP_WRITE;
		sqe->addr = reinterpret_cast<uintptr_t>(cb->aio_buf);
		sqe->len = (cb->aio_nbytes > maxRwLen) ? maxRwLen : cb->aio_nbytes;
		sqe->off = cb->aio_offset;
		// TODO: handle ioprio
	}

	AioCbView cbv{cb};
	cb->__ctx = nullptr;
	cbv.reset_operation_result();
	cbv.set_state(AioOpState::in_progress);
	return ctx;
}

int submitSingle(struct aiocb *cb, AioRequestKind kind, int fsyncFlags = 0) {
	auto ctx = prepareRequest(cb, kind, fsyncFlags);
	if (!ctx)
		return ctx.error();

	AioRequestQueue requests;
	requests.push_back(*ctx);
	enqueueRequests(requests);
	return 0;
}

} // namespace

int Sysdeps<AioRead>::operator()(struct aiocb *cb) {
	return submitSingle(cb, AioRequestKind::read);
}

int Sysdeps<AioWrite>::operator()(struct aiocb *cb) {
	return submitSingle(cb, AioRequestKind::write);
}

int Sysdeps<AioFsync>::operator()(int op, struct aiocb *cb) {
	AioCbView cbv{cb};

	int fsync_flags = 0;
	if (op == O_DSYNC)
		fsync_flags = IORING_FSYNC_DATASYNC;
	else if (op == O_SYNC)
		fsync_flags = 0;
	else
		return EINVAL;

	// we must detect EBADF conditions synchronously
	int dummy = 0;
	if (fcntl_wrapper(&dummy, cb->aio_fildes, F_GETFL, 0)) {
		cbv.set_operation_result(std::unexpected{EBADF});
		cbv.set_state(AioOpState::success);
		return EBADF;
	}

	return submitSingle(cb, AioRequestKind::fsync, fsync_flags);
}

int Sysdeps<AioListio>::operator()(
    int mode, struct aiocb *__restrict const list[], int n, struct sigevent *__restrict sevp
) {
	if (mode != LIO_WAIT && mode != LIO_NOWAIT)
		return EINVAL;

	// The sigevent is ignored for LIO_WAIT.
	const struct sigevent *notification = (mode == LIO_NOWAIT) ? sevp : nullptr;
	if (notification) {
		if (int e = validateSigevent(notification); e)
			return e;
	}

	bool hasErrors = false;
	int count = 0;
	AioRequestQueue requests;

	for (int i = 0; i < n; i++) {
		struct aiocb *cb = list[i];
		if (!cb || cb->aio_lio_opcode == LIO_NOP)
			continue;

		std::expected<AioContext *, int> ctx = std::unexpected{EINVAL};
		if (cb->aio_lio_opcode == LIO_READ)
			ctx = prepareRequest(cb, AioRequestKind::read);
		else if (cb->aio_lio_opcode == LIO_WRITE)
			ctx = prepareRequest(cb, AioRequestKind::write);

		if (!ctx) {
			AioCbView cbv{cb};
			cbv.set_operation_result(std::unexpected{ctx.error()});
			cbv.set_state(AioOpState::success);
			hasErrors = true;
			continue;
		}

		requests.push_back(*ctx);
		count++;
	}

	if (!count) {
		if (notification)
			handleCompletionNotification(notification);
		return hasErrors ? EIO : 0;
	}

	AioListioContext *listioContext = nullptr;
	if (mode == LIO_WAIT || (notification && notification->sigev_notify != SIGEV_NONE)) {
		listioContext = frg::construct<AioListioContext>(getAllocator());
		__atomic_store_n(&listioContext->pending, count, __ATOMIC_RELAXED);
		if (mode == LIO_NOWAIT)
			listioContext->sevp = *notification;
		else
			listioContext->sevp.sigev_notify = SIGEV_NONE;
		listioContext->ownedByContext = (mode == LIO_NOWAIT);

		for (auto req : requests)
			req->listioContext = listioContext;
	}

	enqueueRequests(requests);

	if (mode == LIO_NOWAIT)
		return hasErrors ? EIO : 0;

	// Wait for the `pending` futex word to be zeroed by the completion of the last request
	while (true) {
		int pending = __atomic_load_n(&listioContext->pending, __ATOMIC_ACQUIRE);
		if (!pending)
			break;

		if (futexWait(&listioContext->pending, pending, nullptr, true) == EINTR) {
			// Hand the context over to the worker, unless all requests have completed.
			bool done = false;
			{
				int ret = pthread_mutex_lock(&aioWorker.lock);
				__ensure(ret == 0);
				frg::scope_exit onExit{[&] { pthread_mutex_unlock(&aioWorker.lock); }};

				done = !__atomic_load_n(&listioContext->pending, __ATOMIC_ACQUIRE);
				if (!done)
					listioContext->ownedByContext = true;
			}
			if (!done)
				return EINTR;
		}
	}
	frg::destruct(getAllocator(), listioContext);

	// Check if any operation failed (either initially invalid or completed with error)
	for (int i = 0; i < n; i++) {
		if (!list[i] || list[i]->aio_lio_opcode == LIO_NOP)
			continue;
		auto state = ConstAioCbView(list[i]).get_state();
		if (state == AioOpState::success && list[i]->__err != 0)
			hasErrors = true;
		else if (state == AioOpState::cancelled)
			hasErrors = true;
	}

	return hasErrors ? EIO : 0;
}

// This function is async-signal-safe, as required by POSIX.
int Sysdeps<AioSuspend>::operator()(
    const struct aiocb *const list[], int n, const struct timespec *ts
) {
	struct timespec deadline{};
	if (ts && !time_relative_to_absolute(CLOCK_MONOTONIC, ts, &deadline))
		return EINVAL;

	__atomic_fetch_add(&aioWorker.suspendWaiters, 1, __ATOMIC_SEQ_CST);
	frg::scope_exit onExit{[] {
		__atomic_fetch_sub(&aioWorker.suspendWaiters, 1, __ATOMIC_SEQ_CST);
	}};

	while (true) {
		// Read the sequence number before looking at the requests, such that we cannot miss
		// a completion that happens in between.
		int seq = __atomic_load_n(&aioWorker.completionSeq, __ATOMIC_SEQ_CST);

		bool anyInProgress = false;
		for (int i = 0; i < n; i++) {
			if (!list[i])
				continue;

			// Anything that is not in progress counts as completed.
			if (ConstAioCbView(list[i]).get_state() != AioOpState::in_progress)
				return 0;
			anyInProgress = true;
		}

		if (!anyInProgress)
			return 0;

		int e = futexWait(&aioWorker.completionSeq, seq, ts ? &deadline : nullptr, true);
		if (e == ETIMEDOUT)
			return EAGAIN;
		else if (e == EINTR)
			return EINTR;
		// Otherwise, a request completed (or the wakeup was spurious); check again.
	}
}

int Sysdeps<AioCancel>::operator()(int fildes, struct aiocb *cb, int *result) {
	if (cb && fildes != cb->aio_fildes)
		return EINVAL;

	// we must detect EBADF conditions synchronously
	int dummy = 0;
	if (fcntl_wrapper(&dummy, fildes, F_GETFL, 0))
		return EBADF;

	// Without a worker, no request can be outstanding.
	if (!__atomic_load_n(&aioWorker.initialized, __ATOMIC_ACQUIRE)) {
		*result = AIO_ALLDONE;
		return 0;
	}

	AioCancelSync sync;
	frg::vector<AioContext *, MemoryAllocator> targets{getAllocator()};
	frg::vector<PendingNotification, MemoryAllocator> notifications{getAllocator()};

	{
		int ret = pthread_mutex_lock(&aioWorker.lock);
		__ensure(ret == 0);
		frg::scope_exit onExit{[&] { pthread_mutex_unlock(&aioWorker.lock); }};

		if (cb) {
			if (ConstAioCbView(cb).get_state() == AioOpState::in_progress && cb->__ctx)
				targets.push_back(static_cast<AioContext *>(cb->__ctx));
		} else {
			auto collect = [&](AioRequestQueue &requests) {
				for (auto req : requests) {
					if (req->kind != AioRequestKind::cancel && req->fildes == fildes)
						targets.push_back(req);
				}
			};
			collect(aioWorker.queue);
			collect(aioWorker.parked);
			collect(aioWorker.inFlight);
		}

		for (auto target : targets) {
			if (target->location == AioRequestLocation::inFlight) {
				auto cancel = frg::construct<AioContext>(getAllocator());
				cancel->kind = AioRequestKind::cancel;
				cancel->fildes = fildes;
				cancel->cancelTarget = target;
				cancel->cancelSync = &sync;
				cancel->sqe.opcode = IORING_OP_ASYNC_CANCEL;
				cancel->sqe.addr = reinterpret_cast<uintptr_t>(target);
				cancel->sqe.user_data = reinterpret_cast<uintptr_t>(cancel);
				cancel->seq = aioWorker.nextSeq++;
				cancel->location = AioRequestLocation::queued;
				target->cancelRefs++;
				__atomic_fetch_add(&sync.pending, 1, __ATOMIC_RELAXED);
				aioWorker.queue.push_back(cancel);
			} else {
				// The request was not submitted to the io_uring yet, so it can be completed here.
				auto &requests = (target->location == AioRequestLocation::queued)
				                     ? aioWorker.queue
				                     : aioWorker.parked;
				requests.erase(requests.iterator_to(target));
				notifications.push_back(completeLocked(target, std::unexpected{ECANCELED}));
				maybeDestroyLocked(target);
				sync.anyCanceled = true;
			}
		}
	}

	if (targets.empty()) {
		*result = AIO_ALLDONE;
		return 0;
	}

	// Submit the cancellation requests; completed requests might also unblock parked ones.
	wakeWorker();

	for (auto &notification : notifications)
		notification.deliver();

	// `sync` lives on our stack, so this must not be a cancellation point.
	while (true) {
		int pending = __atomic_load_n(&sync.pending, __ATOMIC_ACQUIRE);
		if (!pending)
			break;
		futexWait(&sync.pending, pending, nullptr, false);
	}

	if (sync.anyNotCanceled)
		*result = AIO_NOTCANCELED;
	else if (sync.anyCanceled)
		*result = AIO_CANCELED;
	else
		*result = AIO_ALLDONE;
	return 0;
}

int Sysdeps<AioError>::operator()(const struct aiocb *cb, int *out) {
	switch (ConstAioCbView{cb}.get_state()) {
		case AioOpState::success:
			*out = cb->__err;
			return 0;
		case AioOpState::in_progress:
			*out = EINPROGRESS;
			return 0;
		case AioOpState::cancelled:
			*out = ECANCELED;
			return 0;
		default:
			return EINVAL;
	}
}

int Sysdeps<AioReturn>::operator()(struct aiocb *cb, ssize_t *out) {
	AioCbView cbv{cb};

	auto state = cbv.get_state();
	if (state != AioOpState::success && state != AioOpState::cancelled)
		return EINVAL;

	// invalidate the state so that aio_return can only be called once
	cbv.set_state(AioOpState::invalid);
	*out = cb->__res;
	cbv.reset_operation_result();
	return 0;
}

} // namespace mlibc
