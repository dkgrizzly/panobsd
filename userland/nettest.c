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
#include <sys/param.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/wait.h>

#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int
cfg_iface(int fd, const char *name, const char *ip_str, const char *mask_str,
    int req_flags)
{
	struct ifaliasreq ifra;
	struct ifreq ifr;
	struct sockaddr_in *sin;
	u_int32_t ip = inet_addr(ip_str);
	u_int32_t mask = inet_addr(mask_str);

	memset(&ifra, 0, sizeof(ifra));
	strncpy(ifra.ifra_name, name, IFNAMSIZ - 1);

	sin = (struct sockaddr_in *)&ifra.ifra_addr;
	sin->sin_len = sizeof(*sin);
	sin->sin_family = AF_INET;
	sin->sin_addr.s_addr = ip;

	sin = (struct sockaddr_in *)&ifra.ifra_mask;
	sin->sin_len = sizeof(*sin);
	sin->sin_family = AF_INET;
	sin->sin_addr.s_addr = mask;

	sin = (struct sockaddr_in *)&ifra.ifra_broadaddr;
	sin->sin_len = sizeof(*sin);
	sin->sin_family = AF_INET;
	sin->sin_addr.s_addr = (ip & mask) | ~mask;

	if (ioctl(fd, SIOCAIFADDR, &ifra) < 0) {
		printf("FAIL: %s SIOCAIFADDR errno=%d\n", name, errno);
		return -1;
	}

	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) < 0) {
		printf("FAIL: %s SIOCGIFFLAGS errno=%d\n", name, errno);
		return -1;
	}
	ifr.ifr_flags |= IFF_UP;
	if (ioctl(fd, SIOCSIFFLAGS, &ifr) < 0) {
		printf("FAIL: %s SIOCSIFFLAGS errno=%d\n", name, errno);
		return -1;
	}
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) < 0) {
		printf("FAIL: %s verify SIOCGIFFLAGS errno=%d\n", name, errno);
		return -1;
	}
	if ((ifr.ifr_flags & req_flags) != req_flags) {
		printf("FAIL: %s flags=0x%x (want 0x%x)\n", name,
		    (unsigned short)ifr.ifr_flags, req_flags);
		return -1;
	}
	return 0;
}

static int
test_tcp_loopback(void)
{
	static const char msg[] = "PANO_M5_TCP_OK";
	struct sockaddr_in sa;
	int srv, cli, conn, salen = sizeof(sa);
	pid_t pid;
	int status = 0;
	char buf[32];
	int n;

	srv = socket(AF_INET, SOCK_STREAM, 0);
	if (srv < 0) {
		printf("FAIL: tcp srv socket errno=%d\n", errno);
		return -1;
	}

	memset(&sa, 0, sizeof(sa));
	sa.sin_len = sizeof(sa);
	sa.sin_family = AF_INET;
	sa.sin_addr.s_addr = inet_addr("127.0.0.1");
	sa.sin_port = 0;
	if (bind(srv, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		printf("FAIL: tcp bind errno=%d\n", errno);
		close(srv);
		return -1;
	}
	if (getsockname(srv, (struct sockaddr *)&sa, &salen) < 0) {
		printf("FAIL: tcp getsockname errno=%d\n", errno);
		close(srv);
		return -1;
	}
	if (listen(srv, 1) < 0) {
		printf("FAIL: tcp listen errno=%d\n", errno);
		close(srv);
		return -1;
	}

	pid = fork();
	if (pid < 0) {
		printf("FAIL: tcp fork errno=%d\n", errno);
		close(srv);
		return -1;
	}
	if (pid == 0) {
		char cbuf[32];
		close(srv);
		cli = socket(AF_INET, SOCK_STREAM, 0);
		if (cli < 0)
			_exit(2);
		if (connect(cli, (struct sockaddr *)&sa, sizeof(sa)) < 0)
			_exit(3);
		if (write(cli, msg, 14) != 14)
			_exit(4);
		n = read(cli, cbuf, 14);
		close(cli);
		if (n != 14 || memcmp(cbuf, msg, 14) != 0)
			_exit(5);
		_exit(0);
	}

	conn = accept(srv, NULL, NULL);
	if (conn < 0) {
		printf("FAIL: tcp accept errno=%d\n", errno);
		close(srv);
		waitpid(pid, &status, 0);
		return -1;
	}
	n = read(conn, buf, 14);
	if (n != 14 || memcmp(buf, msg, 14) != 0) {
		printf("FAIL: tcp server recv n=%d\n", n);
		close(conn);
		close(srv);
		waitpid(pid, &status, 0);
		return -1;
	}
	if (write(conn, buf, 14) != 14) {
		printf("FAIL: tcp server echo errno=%d\n", errno);
		close(conn);
		close(srv);
		waitpid(pid, &status, 0);
		return -1;
	}
	close(conn);
	close(srv);

	if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) ||
	    WEXITSTATUS(status) != 0) {
		printf("FAIL: tcp child status=0x%x\n", status);
		return -1;
	}
	return 0;
}

static int
test_udp_loopback(void)
{
	static const char msg[] = "PANO_M5_UDP_OK";
	struct sockaddr_in sa_srv, sa_from;
	int s_srv, s_cli, salen, fromlen, n;
	char buf[32];

	s_srv = socket(AF_INET, SOCK_DGRAM, 0);
	s_cli = socket(AF_INET, SOCK_DGRAM, 0);
	if (s_srv < 0 || s_cli < 0) {
		printf("FAIL: udp socket errno=%d\n", errno);
		if (s_srv >= 0) close(s_srv);
		if (s_cli >= 0) close(s_cli);
		return -1;
	}

	memset(&sa_srv, 0, sizeof(sa_srv));
	sa_srv.sin_len = sizeof(sa_srv);
	sa_srv.sin_family = AF_INET;
	sa_srv.sin_addr.s_addr = inet_addr("127.0.0.1");
	sa_srv.sin_port = 0;
	if (bind(s_srv, (struct sockaddr *)&sa_srv, sizeof(sa_srv)) < 0) {
		printf("FAIL: udp bind errno=%d\n", errno);
		close(s_srv);
		close(s_cli);
		return -1;
	}
	salen = sizeof(sa_srv);
	if (getsockname(s_srv, (struct sockaddr *)&sa_srv, &salen) < 0) {
		printf("FAIL: udp getsockname errno=%d\n", errno);
		close(s_srv);
		close(s_cli);
		return -1;
	}

	if (sendto(s_cli, msg, 14, 0,
	    (struct sockaddr *)&sa_srv, sizeof(sa_srv)) != 14) {
		printf("FAIL: udp sendto srv errno=%d\n", errno);
		close(s_srv);
		close(s_cli);
		return -1;
	}
	fromlen = sizeof(sa_from);
	n = recvfrom(s_srv, buf, sizeof(buf), 0,
	    (struct sockaddr *)&sa_from, &fromlen);
	if (n != 14 || memcmp(buf, msg, 14) != 0 ||
	    sa_from.sin_addr.s_addr != inet_addr("127.0.0.1")) {
		printf("FAIL: udp srv recv n=%d\n", n);
		close(s_srv);
		close(s_cli);
		return -1;
	}
	if (sendto(s_srv, buf, 14, 0,
	    (struct sockaddr *)&sa_from, fromlen) != 14) {
		printf("FAIL: udp echo sendto errno=%d\n", errno);
		close(s_srv);
		close(s_cli);
		return -1;
	}
	n = recvfrom(s_cli, buf, sizeof(buf), 0, NULL, NULL);
	if (n != 14 || memcmp(buf, msg, 14) != 0) {
		printf("FAIL: udp cli recv n=%d\n", n);
		close(s_srv);
		close(s_cli);
		return -1;
	}

	close(s_srv);
	close(s_cli);
	return 0;
}

int
main(void)
{
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0) {
		printf("FAIL: nettest socket errno=%d\n", errno);
		return 1;
	}
	if (cfg_iface(fd, "lo0", "127.0.0.1", "255.0.0.0",
	    IFF_UP | IFF_LOOPBACK) < 0) {
		close(fd);
		return 1;
	}
	if (cfg_iface(fd, "pano0", "192.0.2.20", "255.255.255.0",
	    IFF_UP | IFF_RUNNING) < 0) {
		close(fd);
		return 1;
	}
	close(fd);

	if (test_tcp_loopback() < 0)
		return 1;
	if (test_udp_loopback() < 0)
		return 1;

	printf("M5_NET_PASS\n");
	return 0;
}
