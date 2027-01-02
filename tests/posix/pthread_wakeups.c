#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <time.h>

// This test hangs if a wakeup gets lost.
#define NUM_THREADS 8
#define ITERATIONS 20000

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t not_empty = PTHREAD_COND_INITIALIZER;
static pthread_cond_t not_full = PTHREAD_COND_INITIALIZER;
static long counter;
static int queued;

static struct timespec deadline_in(long nanos) {
	struct timespec ts;
	assert(!clock_gettime(CLOCK_REALTIME, &ts));
	ts.tv_nsec += nanos;
	ts.tv_sec += ts.tv_nsec / 1000000000;
	ts.tv_nsec %= 1000000000;
	return ts;
}

static void run_threads(void *(*fn)(void *)) {
	pthread_t threads[NUM_THREADS];
	for (size_t i = 0; i < NUM_THREADS; i++)
		assert(!pthread_create(&threads[i], NULL, fn, (void *)i));
	for (size_t i = 0; i < NUM_THREADS; i++)
		assert(!pthread_join(threads[i], NULL));
}

static void *lock_worker(void *arg) {
	(void)arg;
	for (int i = 0; i < ITERATIONS; i++) {
		assert(!pthread_mutex_lock(&mutex));
		counter++;
		assert(!pthread_mutex_unlock(&mutex));
	}
	return NULL;
}

// Threads that give up must not take the wakeup of another waiter with them.
static void *timedlock_worker(void *arg) {
	long locked = 0;
	for (int i = 0; i < ITERATIONS / 10; i++) {
		if ((size_t)arg % 2) {
			struct timespec ts = deadline_in(20000);
			int e = pthread_mutex_timedlock(&mutex, &ts);
			if (e) {
				assert(e == ETIMEDOUT);
				continue;
			}
		} else {
			assert(!pthread_mutex_lock(&mutex));
		}

		locked++;
		counter++;
		for (volatile int j = 0; j < 1000; j++)
			;
		assert(!pthread_mutex_unlock(&mutex));
	}
	return (void *)locked;
}

// Half of the threads produce, the other half consumes.
static void *queue_worker(void *arg) {
	size_t id = (size_t)arg;
	for (int i = 0; i < ITERATIONS; i++) {
		assert(!pthread_mutex_lock(&mutex));
		if (id % 2) {
			while (queued == 2)
				assert(!pthread_cond_wait(&not_full, &mutex));
			queued++;
			assert(!pthread_cond_signal(&not_empty));
		} else {
			while (!queued) {
				int e;
				if (id % 4) {
					struct timespec ts = deadline_in(20000);
					e = pthread_cond_timedwait(&not_empty, &mutex, &ts);
				} else {
					e = pthread_cond_wait(&not_empty, &mutex);
				}
				assert(!e || (id % 4 && e == ETIMEDOUT));
			}
			queued--;
			counter++;
			assert(!pthread_cond_signal(&not_full));
		}
		assert(!pthread_mutex_unlock(&mutex));
	}
	return NULL;
}

static int generation;
static int arrived;

// The last thread wakes everyone else without holding the mutex.
static void *broadcast_worker(void *arg) {
	(void)arg;
	for (int i = 0; i < ITERATIONS / 10; i++) {
		assert(!pthread_mutex_lock(&mutex));
		int current = generation;
		int last = ++arrived == NUM_THREADS;
		if (last) {
			arrived = 0;
			generation++;
		} else {
			while (generation == current)
				assert(!pthread_cond_wait(&not_empty, &mutex));
		}
		assert(!pthread_mutex_unlock(&mutex));
		if (last)
			assert(!pthread_cond_broadcast(&not_empty));
	}
	return NULL;
}

static pthread_barrier_t *shared_barrier;

static void *barrier_worker(void *arg) {
	(void)arg;
	pthread_barrier_wait(shared_barrier);
	return NULL;
}

// The barrier can be destroyed as soon as pthread_barrier_wait() returns in one of the threads.
static void test_barrier_destroy(void) {
	for (int i = 0; i < 500; i++) {
		pthread_barrier_t barrier;
		pthread_t threads[3];
		assert(!pthread_barrier_init(&barrier, NULL, 4));
		shared_barrier = &barrier;
		for (int j = 0; j < 3; j++)
			assert(!pthread_create(&threads[j], NULL, barrier_worker, NULL));

		pthread_barrier_wait(&barrier);
		assert(!pthread_barrier_destroy(&barrier));
		for (int j = 0; j < 3; j++)
			assert(!pthread_join(threads[j], NULL));
	}
}

int main() {
	run_threads(lock_worker);
	assert(counter == (long)NUM_THREADS * ITERATIONS);

	counter = 0;
	run_threads(timedlock_worker);
	assert(counter >= NUM_THREADS / 2 * (ITERATIONS / 10));

	counter = 0;
	run_threads(queue_worker);
	assert(!queued);
	assert(counter == (long)NUM_THREADS / 2 * ITERATIONS);

	run_threads(broadcast_worker);
	assert(generation == ITERATIONS / 10);

	test_barrier_destroy();

	assert(!pthread_mutex_destroy(&mutex));
	return 0;
}
