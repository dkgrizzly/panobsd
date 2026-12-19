/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int wait_for_x_socket(int disp)
{
	struct sockaddr_un sa;
	int i;
	memset(&sa, 0, sizeof(sa));
	sa.sun_family = AF_UNIX;
	snprintf(sa.sun_path, sizeof(sa.sun_path), "/tmp/.X11-unix/X%d", disp);
#if !defined(__linux__)
	sa.sun_len = (unsigned char)sizeof(sa);
#endif
	for (i = 0; i < 100; i++) {
		int fd = socket(AF_UNIX, SOCK_STREAM, 0);
		if (fd >= 0) {
			if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0) {
				close(fd);
				return 0;
			}
			close(fd);
		}
		usleep(50000);
	}
	return -1;
}

int main(int argc, char **argv)
{
	const char *srv = "/usr/X11R6/bin/Xfbdev";
	const char *rc = NULL;
	char home_rc[256];
	pid_t srv_pid, cli_pid;
	int status = 0;

	if (argc > 1 && argv[1][0] != '-')
		rc = argv[1];
	else {
		const char *home = getenv("HOME");
		if (home) {
			snprintf(home_rc, sizeof(home_rc), "%s/.xinitrc", home);
			if (access(home_rc, X_OK) == 0 || access(home_rc, R_OK) == 0)
				rc = home_rc;
		}
	}

	srv_pid = fork();
	if (srv_pid == 0) {
		const char *auth = getenv("XAUTHORITY");
		if (auth && *auth && access(auth, R_OK) == 0)
			execl(srv, "Xfbdev", ":0", "-auth", auth, (char *)NULL);
		else
			execl(srv, "Xfbdev", ":0", (char *)NULL);
		perror("xinit: exec Xfbdev");
		_exit(127);
	}
	if (wait_for_x_socket(0) != 0) {
		fprintf(stderr, "xinit: Xfbdev failed to start\n");
		kill(srv_pid, SIGTERM);
		waitpid(srv_pid, NULL, 0);
		return 1;
	}

	setenv("DISPLAY", ":0", 1);
	cli_pid = fork();
	if (cli_pid == 0) {
		if (rc) {
			execl("/bin/sh", "sh", rc, (char *)NULL);
		} else {
			execl("/bin/sh", "sh", "-c",
			    "/usr/X11R6/bin/xsetroot -solid darkslategray; "
			    "/usr/X11R6/bin/xterm & "
			    "exec /usr/X11R6/bin/twm", (char *)NULL);
		}
		_exit(127);
	}

	for (;;) {
		pid_t done = wait(&status);
		if (done == cli_pid || done == srv_pid || done < 0)
			break;
	}
	kill(cli_pid, SIGTERM);
	kill(srv_pid, SIGTERM);
	waitpid(srv_pid, NULL, 0);
	return 0;
}
