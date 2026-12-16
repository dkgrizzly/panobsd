/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>

#include <netinet/in.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <util.h>

#define IAC   255
#define DONT  254
#define DO    253
#define WONT  252
#define WILL  251
#define SB    250
#define SE    240

#define OPT_ECHO 1
#define OPT_SGA  3

static void
sigchld_handler(int sig)
{
	int status;
	(void)sig;
	while (waitpid(-1, &status, WNOHANG) > 0)
		;
}

static int
write_all(int fd, const u_int8_t *buf, size_t len)
{
	size_t off = 0;

	while (off < len) {
		int n = write(fd, buf + off, len - off);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			return -1;
		off += (size_t)n;
	}
	return 0;
}

static void
send_iac3(int sock, u_int8_t cmd, u_int8_t opt)
{
	u_int8_t msg[3];

	msg[0] = IAC;
	msg[1] = cmd;
	msg[2] = opt;
	(void)write_all(sock, msg, sizeof(msg));
}

static void
run_session(int sock)
{
	int master = -1, slave = -1;
	pid_t sh_pid;
	int st_iac = 0;
	u_int8_t iac_cmd = 0;
	int prev_cr = 0;

	if (openpty(&master, &slave, NULL, NULL, NULL) < 0) {
		close(sock);
		_exit(1);
	}

	sh_pid = fork();
	if (sh_pid < 0) {
		close(master);
		close(slave);
		close(sock);
		_exit(1);
	}
	if (sh_pid == 0) {
		close(sock);
		close(master);
		setsid();
		(void)ioctl(slave, TIOCSCTTY, 0);
		dup2(slave, 0);
		dup2(slave, 1);
		dup2(slave, 2);
		if (slave > 2)
			close(slave);
		setenv("TERM", "vt100", 1);
		execl("/bin/sh", "sh", "-i", (char *)NULL);
		_exit(127);
	}

	close(slave);
	send_iac3(sock, WILL, OPT_ECHO);
	send_iac3(sock, WILL, OPT_SGA);
	send_iac3(sock, DO, OPT_SGA);

	for (;;) {
		fd_set rfds;
		int maxfd, n;

		FD_ZERO(&rfds);
		FD_SET(sock, &rfds);
		FD_SET(master, &rfds);
		maxfd = (sock > master ? sock : master) + 1;

		n = select(maxfd, &rfds, NULL, NULL, NULL);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			break;
		}

		if (FD_ISSET(sock, &rfds)) {
			u_int8_t raw[256], out[256];
			int r = read(sock, raw, sizeof(raw));
			int i, o = 0;

			if (r <= 0)
				break;
			for (i = 0; i < r; i++) {
				u_int8_t c = raw[i];
				if (st_iac == 0) {
					if (c == IAC) {
						st_iac = 1;
					} else if (prev_cr && c == '\0') {
						prev_cr = 0;
					} else {
						prev_cr = (c == '\r');
						out[o++] = c;
					}
				} else if (st_iac == 1) {
					if (c == IAC) {
						out[o++] = IAC;
						st_iac = 0;
					} else if (c == WILL || c == WONT ||
					    c == DO || c == DONT) {
						iac_cmd = c;
						st_iac = 2;
					} else if (c == SB) {
						st_iac = 3;
					} else {
						st_iac = 0;
					}
				} else if (st_iac == 2) {
					if (iac_cmd == DO && c != OPT_ECHO &&
					    c != OPT_SGA)
						send_iac3(sock, WONT, c);
					else if (iac_cmd == WILL && c != OPT_SGA)
						send_iac3(sock, DONT, c);
					st_iac = 0;
				} else if (st_iac == 3) {
					if (c == IAC)
						st_iac = 4;
				} else if (st_iac == 4) {
					st_iac = (c == SE) ? 0 : 3;
				}
			}
			if (o > 0 && write_all(master, out, (size_t)o) < 0)
				break;
		}

		if (FD_ISSET(master, &rfds)) {
			u_int8_t raw[256], out[512];
			int r = read(master, raw, sizeof(raw));
			int i, o = 0;

			if (r <= 0)
				break;
			for (i = 0; i < r; i++) {
				u_int8_t c = raw[i];
				if (c == IAC) {
					out[o++] = IAC;
					out[o++] = IAC;
				} else {
					out[o++] = c;
				}
			}
			if (o > 0 && write_all(sock, out, (size_t)o) < 0)
				break;
		}
	}

	kill(sh_pid, SIGHUP);
	(void)waitpid(sh_pid, NULL, 0);
	close(master);
	close(sock);
	_exit(0);
}

int
main(int argc, char **argv)
{
	int fg = 0, port = 23, i;
	int srv, on = 1;
	struct sockaddr_in sa;

	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-d") == 0)
			fg = 1;
		else
			port = atoi(argv[i]);
	}
	if (port <= 0 || port > 65535)
		port = 23;

	if (!fg) {
		pid_t pid = fork();
		if (pid < 0) {
			perror("telnetd: fork");
			return 1;
		}
		if (pid > 0)
			return 0;
		setsid();
	}

	signal(SIGCHLD, sigchld_handler);
	signal(SIGPIPE, SIG_IGN);

	srv = socket(AF_INET, SOCK_STREAM, 0);
	if (srv < 0) {
		perror("telnetd: socket");
		return 1;
	}
	setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));

	memset(&sa, 0, sizeof(sa));
	sa.sin_len = sizeof(sa);
	sa.sin_family = AF_INET;
	sa.sin_port = htons((u_short)port);
	sa.sin_addr.s_addr = htonl(INADDR_ANY);
	if (bind(srv, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		perror("telnetd: bind");
		close(srv);
		return 1;
	}
	if (listen(srv, 4) < 0) {
		perror("telnetd: listen");
		close(srv);
		return 1;
	}

	for (;;) {
		int cli = accept(srv, NULL, NULL);
		pid_t pid;

		if (cli < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		pid = fork();
		if (pid == 0) {
			close(srv);
			run_session(cli);
		}
		close(cli);
	}

	close(srv);
	return 0;
}
