#include <assert.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

// Every thread needs a stack and allocates memory of its own. This many threads only fit into
// the address space limit below if the resources of exited threads are reclaimed.
#define ITERATIONS 4000
#define ADDRESS_SPACE_LIMIT ((rlim_t)512 * 1024 * 1024)

static sem_t worker_done;

static void *worker(void *arg) {
	(void)arg;

	// The main thread frees this after we exited.
	char *p = malloc(64);
	assert(p);
	memset(p, 0x5a, 64);

	assert(!sem_post(&worker_done));
	return p;
}

static void check_and_free(void *res) {
	char *p = res;
	assert(p);
	for (int i = 0; i < 64; i++)
		assert(p[i] == 0x5a);
	free(p);
}

static pthread_t forker_thread;

static void *joiner(void *arg) {
	(void)arg;
	assert(!pthread_join(forker_thread, NULL));
	_exit(0);
}

// A thread that forks can still be joined (and hence reclaimed) in the child.
static void *forker(void *arg) {
	(void)arg;

	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		pthread_t thread;
		assert(!pthread_create(&thread, NULL, &joiner, NULL));
		pthread_exit(NULL);
	}

	int status;
	assert(waitpid(pid, &status, 0) == pid);
	assert(WIFEXITED(status) && !WEXITSTATUS(status));
	return NULL;
}

int main() {
#if defined(__linux__)
	// Other systems might not free the stacks of exited threads yet.
	struct rlimit limit = {ADDRESS_SPACE_LIMIT, ADDRESS_SPACE_LIMIT};
	assert(!setrlimit(RLIMIT_AS, &limit));
#endif

	assert(!sem_init(&worker_done, 0, 0));

	pthread_attr_t detached_attr;
	assert(!pthread_attr_init(&detached_attr));
	assert(!pthread_attr_setdetachstate(&detached_attr, PTHREAD_CREATE_DETACHED));

	for (int i = 0; i < ITERATIONS; i++) {
		pthread_t thread;
		void *res;

		switch (i % 3) {
			case 0:
				// Join the thread.
				assert(!pthread_create(&thread, NULL, &worker, NULL));
				assert(!pthread_join(thread, &res));
				assert(!sem_wait(&worker_done));
				check_and_free(res);
				break;
			case 1:
				// Create the thread detached.
				assert(!pthread_create(&thread, &detached_attr, &worker, NULL));
				assert(!sem_wait(&worker_done));
				break;
			case 2:
				// Detach the thread when it is about to exit (or already did).
				assert(!pthread_create(&thread, NULL, &worker, NULL));
				assert(!sem_wait(&worker_done));
				assert(!pthread_detach(thread));
				break;
		}
	}

	assert(!pthread_attr_destroy(&detached_attr));
	assert(!sem_destroy(&worker_done));

	assert(!pthread_create(&forker_thread, NULL, &forker, NULL));
	assert(!pthread_join(forker_thread, NULL));
	return 0;
}
