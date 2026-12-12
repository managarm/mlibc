#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK_SIGINT_IGNORED 1
#define CHECK_SIGQUIT_IGNORED 2

static volatile sig_atomic_t signals_caught;

static void handler(int s) {
	(void) s;
	signals_caught++;
}

// Invoked through system() to report the signal dispositions that the command inherited.
static int report_signal_state(void) {
	int result = 0;
	struct sigaction sa;

	sigaction(SIGINT, NULL, &sa);
	if (sa.sa_handler == SIG_IGN)
		result |= CHECK_SIGINT_IGNORED;
	sigaction(SIGQUIT, NULL, &sa);
	if (sa.sa_handler == SIG_IGN)
		result |= CHECK_SIGQUIT_IGNORED;

	return result;
}

static void test_fork_failure(void) {
#if defined(RLIMIT_NPROC) && !defined(USE_HOST_LIBC)
	// glibc reports any posix_spawn() failure as exit status 127, so only check mlibc
	pid_t pid = fork();
	assert(pid >= 0);

	if (!pid) {
		struct rlimit lim = {0, 0};
		if (setrlimit(RLIMIT_NPROC, &lim))
			_exit(0);

		// privileged processes are not subject to RLIMIT_NPROC
		pid_t probe = fork();
		if (probe == 0)
			_exit(0);
		if (probe > 0) {
			waitpid(probe, NULL, 0);
			_exit(0);
		}

		int res = system("true");
		int err = errno;
		_exit(res == -1 && err == EAGAIN ? 0 : 1);
	}

	int status;
	pid_t waited = waitpid(pid, &status, 0);
	assert(waited == pid);
	assert(WIFEXITED(status));
	assert(WEXITSTATUS(status) == 0);
#endif
}

int main(int argc, char **argv) {
	if (argc == 2 && !strcmp(argv[1], "report"))
		return report_signal_state();

	int res;

	res = system("true");
	assert(WIFEXITED(res));
	assert(WEXITSTATUS(res) == 0);

	res = system("false");
	assert(WIFEXITED(res));
	assert(WEXITSTATUS(res) == 1);

	res = system(NULL);
	assert(res == 1);

	res = system("exit 42");
	assert(WIFEXITED(res));
	assert(WEXITSTATUS(res) == 42);

	res = system("kill -TERM $$");
	assert(WIFSIGNALED(res));
	assert(WTERMSIG(res) == SIGTERM);

	// a SIGCHLD disposition of SIG_IGN makes the shell unwaitable
	signal(SIGCHLD, SIG_IGN);
	errno = 0;
	res = system("true");
	assert(res == -1);
	assert(errno == ECHILD);
	signal(SIGCHLD, SIG_DFL);

	test_fork_failure();

	// SIGINT and SIGQUIT are ignored in the caller while the command runs
	struct sigaction sa, old_sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = handler;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGQUIT, &sa, NULL);

	res = system("kill -INT $PPID && kill -QUIT $PPID");
	assert(WIFEXITED(res));
	assert(WEXITSTATUS(res) == 0);
	assert(signals_caught == 0);

	// the caller's handlers are restored afterwards
	sigaction(SIGINT, NULL, &old_sa);
	assert(old_sa.sa_handler == handler);
	sigaction(SIGQUIT, NULL, &old_sa);
	assert(old_sa.sa_handler == handler);

	// the caller's mask is restored afterwards, without SIGCHLD blocked
	sigset_t set, old_set;
	sigemptyset(&set);
	sigaddset(&set, SIGUSR1);
	sigprocmask(SIG_BLOCK, &set, &old_set);

	res = system("true");
	assert(WIFEXITED(res));
	assert(WEXITSTATUS(res) == 0);

	sigprocmask(SIG_SETMASK, NULL, &set);
	int usr1_blocked = sigismember(&set, SIGUSR1);
	int chld_blocked = sigismember(&set, SIGCHLD);
	assert(usr1_blocked == 1);
	assert(chld_blocked == 0);
	sigprocmask(SIG_SETMASK, &old_set, NULL);

	// cross builds run tests through an emulator, which the shell has to invoke as well
	const char *wrapper = getenv("MESON_EXE_WRAPPER");
	char cmd[4096];
	int len = snprintf(cmd, sizeof(cmd), "%s '%s' report", wrapper ? wrapper : "", argv[0]);
	assert(len > 0 && (size_t)len < sizeof(cmd));

	// signals that the caller ignores stay ignored in the command
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);

	res = system(cmd);
	assert(WIFEXITED(res));
	assert(WEXITSTATUS(res) == (CHECK_SIGINT_IGNORED | CHECK_SIGQUIT_IGNORED));

	sigaction(SIGINT, NULL, &old_sa);
	assert(old_sa.sa_handler == SIG_IGN);

	signal(SIGINT, SIG_DFL);
	signal(SIGQUIT, SIG_DFL);

	return 0;
}
