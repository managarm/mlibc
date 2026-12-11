#include <aio.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifdef USE_HOST_LIBC
#define TEST_FILE_PREFIX "aio_test_file-host-libc"
#elif defined(USE_CROSS_LIBC)
#define TEST_FILE_PREFIX "aio_test_file-cross-libc"
#else
#define TEST_FILE_PREFIX "aio_test_file"
#endif

// The name includes the PID, as multiple instances of this test may run in parallel.
static char test_file[64];
#define TEST_FILE test_file

#define TEST_STR "Hello, POSIX AIO!"
#define TEST_STR_LEN (sizeof(TEST_STR) - 1)

static void wait_for_aio(struct aiocb *cb) {
	const struct aiocb *list[1] = {cb};
	while (aio_error(cb) == EINPROGRESS) {
		int res = aio_suspend(list, 1, NULL);
		assert(res == 0 || (res == -1 && errno == EINTR));
	}
}

static void test_round_trip() {
	int fd = open(TEST_FILE, O_RDWR | O_CREAT | O_TRUNC, 0666);
	assert(fd >= 0);

	struct aiocb cb;
	memset(&cb, 0, sizeof(cb));
	cb.aio_fildes = fd;
	cb.aio_buf = (void *)TEST_STR;
	cb.aio_nbytes = TEST_STR_LEN;
	cb.aio_offset = 0;

	assert(aio_write(&cb) == 0);
	wait_for_aio(&cb);
	assert(aio_error(&cb) == 0);
	assert(aio_return(&cb) == (ssize_t)TEST_STR_LEN);

	char buf[TEST_STR_LEN + 1];
	memset(buf, 0, sizeof(buf));
	cb.aio_buf = buf;
	cb.aio_offset = 0;
	assert(aio_read(&cb) == 0);
	wait_for_aio(&cb);
	assert(aio_error(&cb) == 0);
	assert(aio_return(&cb) == (ssize_t)TEST_STR_LEN);
	assert(memcmp(buf, TEST_STR, TEST_STR_LEN) == 0);

	close(fd);
	unlink(TEST_FILE);
}

static pthread_mutex_t lio_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t lio_cond = PTHREAD_COND_INITIALIZER;
static int lio_finished = 0;

static void lio_callback(union sigval val) {
	(void)val;
	pthread_mutex_lock(&lio_mutex);
	lio_finished = 1;
	pthread_cond_signal(&lio_cond);
	pthread_mutex_unlock(&lio_mutex);
}

static void test_lio() {
	int fd = open(TEST_FILE, O_RDWR | O_CREAT | O_TRUNC, 0666);
	assert(fd >= 0);

	struct aiocb cb1, cb2;
	struct aiocb *list[2] = {&cb1, &cb2};

	memset(&cb1, 0, sizeof(cb1));
	cb1.aio_fildes = fd;
	cb1.aio_buf = (void *)TEST_STR;
	cb1.aio_nbytes = TEST_STR_LEN;
	cb1.aio_offset = 0;
	cb1.aio_lio_opcode = LIO_WRITE;

	memset(&cb2, 0, sizeof(cb2));
	cb2.aio_fildes = fd;
	cb2.aio_buf = (void *)TEST_STR;
	cb2.aio_nbytes = TEST_STR_LEN;
	cb2.aio_offset = TEST_STR_LEN;
	cb2.aio_lio_opcode = LIO_WRITE;

	// LIO_WAIT
	assert(lio_listio(LIO_WAIT, list, 2, NULL) == 0);
	assert(aio_error(&cb1) == 0);
	assert(aio_error(&cb2) == 0);
	assert(aio_return(&cb1) == (ssize_t)TEST_STR_LEN);
	assert(aio_return(&cb2) == (ssize_t)TEST_STR_LEN);

	// LIO_NOWAIT with SIGEV_NONE
	cb1.aio_offset = 2 * TEST_STR_LEN;
	cb2.aio_offset = 3 * TEST_STR_LEN;
	assert(lio_listio(LIO_NOWAIT, list, 2, NULL) == 0);
	wait_for_aio(&cb1);
	wait_for_aio(&cb2);
	assert(aio_return(&cb1) == (ssize_t)TEST_STR_LEN);
	assert(aio_return(&cb2) == (ssize_t)TEST_STR_LEN);

	// LIO_NOWAIT with SIGEV_THREAD
	struct sigevent sev;
	memset(&sev, 0, sizeof(sev));
	sev.sigev_notify = SIGEV_THREAD;
	sev.sigev_notify_function = lio_callback;

	cb1.aio_offset = 4 * TEST_STR_LEN;
	cb2.aio_offset = 5 * TEST_STR_LEN;
	lio_finished = 0;
	assert(lio_listio(LIO_NOWAIT, list, 2, &sev) == 0);

	pthread_mutex_lock(&lio_mutex);
	while (!lio_finished) {
		pthread_cond_wait(&lio_cond, &lio_mutex);
	}
	pthread_mutex_unlock(&lio_mutex);

	assert(aio_error(&cb1) == 0);
	assert(aio_error(&cb2) == 0);
	assert(aio_return(&cb1) == (ssize_t)TEST_STR_LEN);
	assert(aio_return(&cb2) == (ssize_t)TEST_STR_LEN);

	close(fd);
	unlink(TEST_FILE);
}

static void test_cancel() {
	int fds[2];
	assert(pipe(fds) == 0);

	struct aiocb cb;
	memset(&cb, 0, sizeof(cb));
	cb.aio_fildes = fds[0];
	void *ptr = malloc(1);
	cb.aio_buf = ptr;
	cb.aio_nbytes = 1;

	assert(aio_read(&cb) == 0);
	int cres = aio_cancel(fds[0], &cb);
	assert(cres == AIO_CANCELED || cres == AIO_ALLDONE || cres == AIO_NOTCANCELED);

	// The outcome of the cancellation must be visible once aio_cancel() returns.
	int err = aio_error(&cb);
	if (cres == AIO_CANCELED)
		assert(err == ECANCELED);
	else if (cres == AIO_ALLDONE)
		assert(err != EINPROGRESS);

	if (cres != AIO_CANCELED)
		close(fds[1]);

	wait_for_aio(&cb);
	aio_return(&cb);
	free(ptr);
	close(fds[0]);
	if (cres == AIO_CANCELED)
		close(fds[1]);

	// Cancel per-fd
	int fd = open(TEST_FILE, O_RDWR | O_CREAT | O_TRUNC, 0666);
	assert(fd >= 0);
	memset(&cb, 0, sizeof(cb));
	cb.aio_fildes = fd;
	cb.aio_buf = (void *)TEST_STR;
	cb.aio_nbytes = TEST_STR_LEN;
	cb.aio_offset = 0;
	assert(aio_write(&cb) == 0);
	int res = aio_cancel(fd, NULL);
	assert(res == AIO_CANCELED || res == AIO_NOTCANCELED || res == AIO_ALLDONE);

	wait_for_aio(&cb);
	aio_return(&cb);

	close(fd);
	unlink(TEST_FILE);
}

static void test_suspend() {
	int fds[2];
	assert(pipe(fds) == 0);

	struct aiocb cb;
	memset(&cb, 0, sizeof(cb));
	cb.aio_fildes = fds[0];
	void *ptr = malloc(1);
	cb.aio_buf = ptr;
	cb.aio_nbytes = 1;

	assert(aio_read(&cb) == 0);

	const struct aiocb *list[1] = {&cb};
	struct timespec timeout;
	timeout.tv_sec = 0;
	timeout.tv_nsec = 100000000; // 100ms

	struct timespec start, end;
	clock_gettime(CLOCK_MONOTONIC, &start);
	int res = aio_suspend(list, 1, &timeout);
	clock_gettime(CLOCK_MONOTONIC, &end);

	assert(res == -1);
	assert(errno == EAGAIN);

	long elapsed_ms = (end.tv_sec - start.tv_sec) * 1000 + (end.tv_nsec - start.tv_nsec) / 1000000;
	assert(elapsed_ms >= 100); // Allow some margin for timing.

	aio_cancel(fds[0], &cb);
	close(fds[1]);
	wait_for_aio(&cb);
	aio_return(&cb);

	close(fds[0]);
	free(ptr);
}

static void test_errors() {
	struct aiocb cb;
	memset(&cb, 0, sizeof(cb));
	cb.aio_fildes = -1;

	assert(aio_fsync(O_SYNC, &cb) == -1);
	assert(errno == EBADF);

	assert(aio_cancel(-1, NULL) == -1);
	assert(errno == EBADF);

	// Test lio_listio with an invalid opcode in list
	struct aiocb cb_invalid;
	memset(&cb_invalid, 0, sizeof(cb_invalid));
	cb_invalid.aio_lio_opcode = -1; // invalid opcode

	struct aiocb cb_valid;
	memset(&cb_valid, 0, sizeof(cb_valid));
	cb_valid.aio_fildes = -1; // invalid fd but valid opcode LIO_WRITE
	cb_valid.aio_lio_opcode = LIO_WRITE;
	cb_valid.aio_nbytes = 10;
	cb_valid.aio_buf = malloc(10);
	cb_valid.aio_offset = 0;

	struct aiocb *list[] = {&cb_invalid, &cb_valid};
	assert(lio_listio(LIO_WAIT, list, 2, NULL) == -1);
	assert(errno == EIO);

	assert(aio_error(&cb_invalid) == EINVAL);
	assert(aio_error(&cb_valid) == EBADF);

	free((void *)cb_valid.aio_buf);
}

static int create_test_file(void) {
	int fd = open(TEST_FILE, O_RDWR | O_CREAT | O_TRUNC, 0666);
	assert(fd >= 0);
	ssize_t written = write(fd, TEST_STR, TEST_STR_LEN);
	assert(written == (ssize_t)TEST_STR_LEN);
	return fd;
}

static void test_cancel_nothing_outstanding() {
	int fd = create_test_file();

	int res = aio_cancel(fd, NULL);
	assert(res == AIO_ALLDONE);

	close(fd);
	unlink(TEST_FILE);
}

static void test_invalid_offset() {
	int fd = create_test_file();
	off_t pos = lseek(fd, 1, SEEK_SET);
	assert(pos == 1);

	char buf[TEST_STR_LEN];
	struct aiocb cb;
	memset(&cb, 0, sizeof(cb));
	cb.aio_fildes = fd;
	cb.aio_buf = buf;
	cb.aio_nbytes = sizeof(buf);
	cb.aio_offset = -1;

	// The error may be detected synchronously or asynchronously.
	int res = aio_read(&cb);
	if (res == 0) {
		wait_for_aio(&cb);
		int err = aio_error(&cb);
		assert(err == EINVAL);
		aio_return(&cb);
	} else {
		int err = errno;
		assert(res == -1);
		assert(err == EINVAL);
	}

	close(fd);
	unlink(TEST_FILE);
}

static void test_suspend_completed() {
	int fd = create_test_file();

	char buf[TEST_STR_LEN];
	struct aiocb cb;
	memset(&cb, 0, sizeof(cb));
	cb.aio_fildes = fd;
	cb.aio_buf = buf;
	cb.aio_nbytes = sizeof(buf);

	int res = aio_read(&cb);
	assert(res == 0);
	wait_for_aio(&cb);

	const struct aiocb *list[1] = {&cb};
	struct timespec timeout = {0, 0};
	res = aio_suspend(list, 1, &timeout);
	assert(res == 0);

	ssize_t ret = aio_return(&cb);
	assert(ret == (ssize_t)TEST_STR_LEN);

	// The aiocb no longer refers to an in-progress operation.
	res = aio_suspend(list, 1, NULL);
	assert(res == 0);

	close(fd);
	unlink(TEST_FILE);
}

static void test_suspend_many() {
	enum { count = 200 };
	static struct aiocb cbs[count];
	static const struct aiocb *list[count];
	static char bufs[count];

	int fds[2];
	int pipe_ret = pipe(fds);
	assert(pipe_ret == 0);

	for (int i = 0; i < count; i++) {
		memset(&cbs[i], 0, sizeof(cbs[i]));
		cbs[i].aio_fildes = fds[0];
		cbs[i].aio_buf = &bufs[i];
		cbs[i].aio_nbytes = 1;
		int res = aio_read(&cbs[i]);
		assert(res == 0);
		list[i] = &cbs[i];
	}

	struct timespec timeout = {0, 10000000}; // 10ms
	int res = aio_suspend(list, count, &timeout);
	int err = errno;
	assert(res == -1);
	assert(err == EAGAIN);

	// All reads see EOF now.
	close(fds[1]);
	for (int i = 0; i < count; i++) {
		wait_for_aio(&cbs[i]);
		ssize_t ret = aio_return(&cbs[i]);
		assert(ret == 0);
	}
	close(fds[0]);
}

static void test_many_completions() {
	enum { count = 1000 };
	static struct aiocb cbs[count];
	static char bufs[count];

	int fd = create_test_file();

	for (int i = 0; i < count; i++) {
		memset(&cbs[i], 0, sizeof(cbs[i]));
		cbs[i].aio_fildes = fd;
		cbs[i].aio_buf = &bufs[i];
		cbs[i].aio_nbytes = 1;
		cbs[i].aio_offset = i % TEST_STR_LEN;
		int res = aio_read(&cbs[i]);
		assert(res == 0);
	}

	for (int i = 0; i < count; i++) {
		const struct aiocb *list[1] = {&cbs[i]};
		struct timespec timeout = {5, 0};
		while (aio_error(&cbs[i]) == EINPROGRESS) {
			int res = aio_suspend(list, 1, &timeout);
			assert(res == 0);
		}
		ssize_t ret = aio_return(&cbs[i]);
		assert(ret == 1);
		assert(bufs[i] == TEST_STR[i % TEST_STR_LEN]);
	}

	close(fd);
	unlink(TEST_FILE);
}

static void test_large_nbytes() {
#if UINTPTR_MAX > 0xFFFFFFFF
	size_t len = (size_t)1 << 32;
	char *buf = mmap(
	    NULL,
	    len,
	    PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS
#ifdef MAP_NORESERVE
	        | MAP_NORESERVE
#endif
	    ,
	    -1,
	    0
	);
	if (buf == MAP_FAILED)
		return;

	int fd = create_test_file();

	struct aiocb cb;
	memset(&cb, 0, sizeof(cb));
	cb.aio_fildes = fd;
	cb.aio_buf = buf;
	cb.aio_nbytes = len;

	int res = aio_read(&cb);
	assert(res == 0);
	wait_for_aio(&cb);
	int err = aio_error(&cb);
	assert(err == 0);
	ssize_t ret = aio_return(&cb);
	assert(ret == (ssize_t)TEST_STR_LEN);
	assert(!memcmp(buf, TEST_STR, TEST_STR_LEN));

	close(fd);
	unlink(TEST_FILE);
	munmap(buf, len);
#endif
}

static void test_lio_wait_ignores_sigevent() {
	sigset_t set, old;
	sigemptyset(&set);
	sigaddset(&set, SIGUSR1);
	int ret = pthread_sigmask(SIG_BLOCK, &set, &old);
	assert(!ret);

	int fd = create_test_file();

	struct aiocb cb;
	memset(&cb, 0, sizeof(cb));
	cb.aio_fildes = fd;
	cb.aio_buf = (void *)TEST_STR;
	cb.aio_nbytes = TEST_STR_LEN;
	cb.aio_lio_opcode = LIO_WRITE;
	struct aiocb *list[1] = {&cb};

	struct sigevent sev;
	memset(&sev, 0, sizeof(sev));
	sev.sigev_notify = SIGEV_SIGNAL;
	sev.sigev_signo = SIGUSR1;

	int res = lio_listio(LIO_WAIT, list, 1, &sev);
	assert(res == 0);
	ssize_t written = aio_return(&cb);
	assert(written == (ssize_t)TEST_STR_LEN);

	sigset_t pending;
	ret = sigpending(&pending);
	assert(!ret);
	int is_pending = sigismember(&pending, SIGUSR1);
	assert(!is_pending);

	ret = pthread_sigmask(SIG_SETMASK, &old, NULL);
	assert(!ret);
	close(fd);
	unlink(TEST_FILE);
}

static void test_lio_only_invalid() {
	struct aiocb cb;
	memset(&cb, 0, sizeof(cb));
	cb.aio_lio_opcode = -1;
	struct aiocb *list[1] = {&cb};

	int res = lio_listio(LIO_WAIT, list, 1, NULL);
	int err = errno;
	assert(res == -1);
	assert(err == EIO);

	err = aio_error(&cb);
	assert(err == EINVAL);
}

static void test_fsync_waits_for_earlier_requests() {
	int fds[2];
	int pipe_ret = pipe(fds);
	assert(pipe_ret == 0);

	char c = 0;
	struct aiocb read_cb;
	memset(&read_cb, 0, sizeof(read_cb));
	read_cb.aio_fildes = fds[0];
	read_cb.aio_buf = &c;
	read_cb.aio_nbytes = 1;
	int res = aio_read(&read_cb);
	assert(res == 0);

	// Both fsyncs have to wait for the read, as it was queued before.
	struct aiocb fsync_cb1, fsync_cb2;
	memset(&fsync_cb1, 0, sizeof(fsync_cb1));
	fsync_cb1.aio_fildes = fds[0];
	memset(&fsync_cb2, 0, sizeof(fsync_cb2));
	fsync_cb2.aio_fildes = fds[0];
	res = aio_fsync(O_SYNC, &fsync_cb1);
	assert(res == 0);
	res = aio_fsync(O_SYNC, &fsync_cb2);
	assert(res == 0);

	const struct aiocb *list[2] = {&fsync_cb1, &fsync_cb2};
	struct timespec timeout = {0, 50000000}; // 50ms
	res = aio_suspend(list, 2, &timeout);
	int err = errno;
	assert(res == -1);
	assert(err == EAGAIN);

	// The fsync did not start yet, so it can be cancelled.
	res = aio_cancel(fds[0], &fsync_cb1);
	assert(res == AIO_CANCELED);
	err = aio_error(&fsync_cb1);
	assert(err == ECANCELED);
	aio_return(&fsync_cb1);

	ssize_t written = write(fds[1], "x", 1);
	assert(written == 1);

	wait_for_aio(&fsync_cb2);
	err = aio_error(&read_cb);
	assert(err == 0);
	aio_return(&fsync_cb2);
	ssize_t ret = aio_return(&read_cb);
	assert(ret == 1);
	assert(c == 'x');

	close(fds[0]);
	close(fds[1]);
}

enum { ordered_write_size = 256 * 1024 };
static char ordered_received[ordered_write_size + 1];
static size_t ordered_received_size;

static void *ordered_reader(void *arg) {
	int fd = *(int *)arg;
	while (ordered_received_size < sizeof(ordered_received)) {
		ssize_t n = read(
		    fd,
		    ordered_received + ordered_received_size,
		    sizeof(ordered_received) - ordered_received_size
		);
		if (n <= 0)
			break;
		ordered_received_size += n;
	}
	return NULL;
}

static void test_pipe_writes_are_ordered() {
	int fds[2];
	int pipe_ret = pipe(fds);
	assert(pipe_ret == 0);

	pthread_t reader;
	int thread_ret = pthread_create(&reader, NULL, ordered_reader, &fds[0]);
	assert(!thread_ret);

	char *data = malloc(ordered_write_size);
	assert(data);
	memset(data, 'a', ordered_write_size);

	struct aiocb cb1, cb2;
	memset(&cb1, 0, sizeof(cb1));
	cb1.aio_fildes = fds[1];
	cb1.aio_buf = data;
	cb1.aio_nbytes = ordered_write_size;
	memset(&cb2, 0, sizeof(cb2));
	cb2.aio_fildes = fds[1];
	cb2.aio_buf = "b";
	cb2.aio_nbytes = 1;

	int res = aio_write(&cb1);
	assert(res == 0);
	res = aio_write(&cb2);
	assert(res == 0);

	wait_for_aio(&cb1);
	wait_for_aio(&cb2);
	ssize_t ret1 = aio_return(&cb1);
	ssize_t ret2 = aio_return(&cb2);
	assert(ret1 > 0);
	assert(ret2 == 1);

	close(fds[1]);
	thread_ret = pthread_join(reader, NULL);
	assert(!thread_ret);

	assert(ordered_received_size == (size_t)(ret1 + ret2));
	void *b = memchr(ordered_received, 'b', ret1);
	assert(!b);
	assert(ordered_received[ret1] == 'b');

	free(data);
	close(fds[0]);
}

#if !defined(USE_HOST_LIBC) && !defined(USE_CROSS_LIBC) && defined(SIGEV_THREAD_ID)
// glibc's aio cannot be used in a forked child, as its worker threads do not exist there.
static void test_fork() {
	int fds[2];
	int pipe_ret = pipe(fds);
	assert(pipe_ret == 0);

	char c;
	struct aiocb cb;
	memset(&cb, 0, sizeof(cb));
	cb.aio_fildes = fds[0];
	cb.aio_buf = &c;
	cb.aio_nbytes = 1;
	int res = aio_read(&cb);
	assert(res == 0);

	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		test_round_trip();

		// The read of the parent is not inherited by the child.
		res = aio_cancel(fds[0], NULL);
		assert(res == AIO_ALLDONE);
		res = aio_cancel(fds[0], &cb);
		assert(res == AIO_ALLDONE);

		int err = aio_error(&cb);
		assert(err == ECANCELED);

		const struct aiocb *list[1] = {&cb};
		struct timespec timeout = {5, 0};
		res = aio_suspend(list, 1, &timeout);
		assert(res == 0);
		_exit(0);
	}

	int status;
	pid_t waited = waitpid(pid, &status, 0);
	assert(waited == pid);
	assert(WIFEXITED(status));
	assert(WEXITSTATUS(status) == 0);

	close(fds[1]);
	wait_for_aio(&cb);
	ssize_t ret = aio_return(&cb);
	assert(ret == 0);
	close(fds[0]);
}

static void test_sigevent() {
	int fd = create_test_file();

	struct aiocb cb;
	memset(&cb, 0, sizeof(cb));
	cb.aio_fildes = fd;
	cb.aio_buf = (void *)TEST_STR;
	cb.aio_nbytes = TEST_STR_LEN;
	cb.aio_sigevent.sigev_notify = 1234;

	int res = aio_write(&cb);
	int err = errno;
	assert(res == -1);
	assert(err == EINVAL);

	sigset_t set, old;
	sigemptyset(&set);
	sigaddset(&set, SIGUSR2);
	int ret = pthread_sigmask(SIG_BLOCK, &set, &old);
	assert(!ret);

	cb.aio_sigevent.sigev_notify = SIGEV_THREAD_ID;
	cb.aio_sigevent.sigev_signo = SIGUSR2;
	cb.aio_sigevent.sigev_notify_thread_id = gettid();
	cb.aio_sigevent.sigev_value.sival_int = 42;
	res = aio_write(&cb);
	assert(res == 0);

	siginfo_t info;
	struct timespec timeout = {5, 0};
	int sig = sigtimedwait(&set, &info, &timeout);
	assert(sig == SIGUSR2);
	assert(info.si_code == SI_ASYNCIO);
	assert(info.si_value.sival_int == 42);

	err = aio_error(&cb);
	assert(err == 0);
	aio_return(&cb);

	ret = pthread_sigmask(SIG_SETMASK, &old, NULL);
	assert(!ret);
	close(fd);
	unlink(TEST_FILE);
}
#endif // !defined(USE_HOST_LIBC) && !defined(USE_CROSS_LIBC)

int main() {
	snprintf(test_file, sizeof(test_file), TEST_FILE_PREFIX "-%d.tmp", (int)getpid());

	// qemu-user does not support io_uring; disable this test for !x86_64 on GHA.
#if !defined(__x86_64__)
	const char *gha = getenv("GITHUB_ACTIONS");

	if (!gha || strcmp(gha, "true")) {
#endif // !defined(__x86_64__)
	test_round_trip();
	test_lio();
	test_cancel();
	test_suspend();
	test_errors();
	test_cancel_nothing_outstanding();
	test_invalid_offset();
	test_suspend_completed();
	test_suspend_many();
	test_many_completions();
	test_large_nbytes();
	test_lio_wait_ignores_sigevent();
	test_lio_only_invalid();
	test_fsync_waits_for_earlier_requests();
	test_pipe_writes_are_ordered();
#if !defined(USE_HOST_LIBC) && !defined(USE_CROSS_LIBC) && defined(SIGEV_THREAD_ID)
	test_fork();
	test_sigevent();
#endif // !defined(USE_HOST_LIBC) && !defined(USE_CROSS_LIBC)
#if !defined(__x86_64__)
	}
#endif // !defined(__x86_64__)

	return 0;
}
