/*
 * cmdrun.c -- programs of the system run without a shell
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "cmdrun.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

void cmd_child_env(void)
{
	unsetenv("LANGUAGE");
	setenv("LC_ALL", "C.UTF-8", 1);
}

char *cmd_run(const char *program, const char *const *args, int want_err, int *status)
{
	char *argv[40], *buf = NULL;
	size_t len = 0, cap = 0;
	int fd[2], st = 0, i;
	pid_t pid;

	if (status)
		*status = 127;
	argv[0] = (char *)program;
	for (i = 0; args && args[i] && i < 38; i++)
		argv[i + 1] = (char *)args[i];
	argv[i + 1] = NULL;
	if (pipe(fd) != 0)
		return NULL;
	pid = fork();
	if (pid < 0) {
		close(fd[0]);
		close(fd[1]);
		return NULL;
	}
	if (pid == 0) {
		int null = open("/dev/null", O_RDWR);

		dup2(fd[1], 1);
		dup2(want_err ? fd[1] : null, 2);
		if (null >= 0)
			dup2(null, 0);
		close(fd[0]);
		close(fd[1]);
		cmd_child_env();
		execvp(program, argv);
		_exit(127);
	}
	close(fd[1]);
	for (;;) {
		ssize_t r;

		if (len + 4096 + 1 > cap) {
			char *b = realloc(buf, cap = cap ? cap * 2 : 16384);

			if (b == NULL)
				break;
			buf = b;
		}
		r = read(fd[0], buf + len, cap - len - 1);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			break;
		len += (size_t)r;
	}
	close(fd[0]);
	while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
		;
	if (status)
		*status = WIFEXITED(st) ? WEXITSTATUS(st) : 1;
	if (buf == NULL)
		return NULL;
	buf[len] = 0;
	return buf;
}

int cmd_have(const char *program)
{
	const char *path = getenv("PATH"), *p;
	char file[1024];

	if (path == NULL)
		path = "/usr/local/bin:/usr/bin:/bin";
	for (p = path; *p;) {
		const char *end = strchr(p, ':');
		size_t n = end ? (size_t)(end - p) : strlen(p);
		struct stat st;

		if (n && n + strlen(program) + 2 < sizeof(file)) {
			memcpy(file, p, n);
			snprintf(file + n, sizeof(file) - n, "/%s", program);
			if (stat(file, &st) == 0 && S_ISREG(st.st_mode) && access(file, X_OK) == 0)
				return 1;
		}
		p += n;
		if (*p == ':')
			p++;
	}
	return 0;
}

void cmd_launch(const char *program, const char *arg)
{
	pid_t pid = fork();

	if (pid == 0) {
		if (fork() == 0) {
			setsid();
			execlp(program, program, arg, (char *)NULL);
			_exit(127);
		}
		_exit(0);
	}
	if (pid > 0)
		while (waitpid(pid, NULL, 0) < 0 && errno == EINTR)
			;
}

void cmd_strip_escapes(char *text)
{
	char *r = text, *w = text;

	while (*r) {
		if (*r == 0x1b && r[1] == '[') {
			/* CSI: parameters, then a final letter */
			r += 2;
			while (*r && !((*r >= 'A' && *r <= 'Z') || (*r >= 'a' && *r <= 'z')))
				r++;
			if (*r)
				r++;
			continue;
		}
		if (*r == '\001' || *r == '\002') {	/* readline's prompt markers */
			r++;
			continue;
		}
		*w++ = *r++;
	}
	*w = 0;
}
