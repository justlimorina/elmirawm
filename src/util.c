// SPDX-License-Identifier: MIT
#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <wlr/backend/session.h>
#include "log.h"
#include "util.h"

void *elmira_calloc(size_t count, size_t size) {
	void *ptr = calloc(count, size);
	if (!ptr) {
		elmira_log(ELMIRA_LOG_ERROR, "out of memory allocating %zu bytes", count * size);
		exit(EXIT_FAILURE);
	}
	return ptr;
}

void elmira_spawn_cmd(const char *cmd) {
	if (!cmd || !cmd[0])
		return;
	pid_t pid = fork();
	if (pid < 0) {
		elmira_log(ELMIRA_LOG_WARN, "fork failed for command: %s", cmd);
		return;
	}
	if (pid == 0) {
		setsid();
		struct sigaction sa = {0};
		sa.sa_handler = SIG_DFL;
		sigaction(SIGCHLD, &sa, NULL);
		sigaction(SIGHUP, &sa, NULL);
		sigaction(SIGINT, &sa, NULL);
		sigaction(SIGTERM, &sa, NULL);
		execl("/bin/sh", "/bin/sh", "-c", cmd, (char *)NULL);
		_exit(127);
	}
}
