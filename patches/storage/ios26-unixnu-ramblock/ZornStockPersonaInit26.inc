/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Run the stock session bootstrap after the owner has mounted persistent Data. */

#ifndef ZORN_STOCK_PERSONA_DATA_MODE
#define ZORN_STOCK_PERSONA_DATA_MODE 2
#endif

enum {
	zorn_wait_nohang = 1,
	zorn_interrupted = 4,
	zorn_kill_signal = 9,
	zorn_kill_syscall = 37,
	zorn_poll_usec = 100000,
};

static int
poll_stock_persona_child(pid_t child, int *status, unsigned polls)
{
	for (unsigned poll = 0; poll < polls; ++poll) {
		const pid_t reaped = wait4(child, status, zorn_wait_nohang, NULL);
		if (reaped == child)
			return 1;
		if (reaped != 0 && !(reaped < 0 && errno == zorn_interrupted))
			return -1;
		usleep(zorn_poll_usec);
	}
	return 0;
}

/* Return false only if the child could still be using Data. */
static int
init_stock_persona(void)
{
	int mode;
	size_t size = sizeof(mode);
	if (sysctlbyname("kern.zorn26_data_mode", &mode, &size, NULL, 0) != 0 ||
	    size != sizeof(mode) || mode != ZORN_STOCK_PERSONA_DATA_MODE)
		return 1;

	static char executable[] = "/usr/libexec/usermanagerd";
	static char init[] = "--init";
	static char home[] = "HOME=/var/root";
	static char path[] = "PATH=/usr/bin:/bin:/usr/sbin:/sbin";
	char *argv[] = {executable, init, NULL};
	char *envp[] = {home, path, NULL};
	const pid_t child = fork();
	if (child == 0) {
		execve(executable, argv, envp);
		printf("K80 persona bootstrap: exec failed (%d)\n", errno);
		_exit(127);
	}
	if (child < 2) {
		printf("K80 persona bootstrap: fork failed (%d)\n", errno);
		return 1;
	}

	int status;
	const int completed = poll_stock_persona_child(child, &status, 100);
	if (completed > 0) {
		if (WIFEXITED(status))
			printf("K80 persona bootstrap: exited %d\n", WEXITSTATUS(status));
		else
			printf("K80 persona bootstrap: signal %d\n", WTERMSIG(status));
		return 1;
	}
	if (completed < 0) {
		printf("K80 persona bootstrap: wait failed (%d)\n", errno);
		return 0;
	}
	printf("K80 persona bootstrap: timed out\n");
	/* Only the unreaped child launched by PID 1 can receive this signal. */
	mini_syscall(zorn_kill_syscall, child, zorn_kill_signal, 1, 0, 0, 0);
	return poll_stock_persona_child(child, &status, 20) > 0;
}
