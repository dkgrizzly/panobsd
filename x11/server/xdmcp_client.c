/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "../common/xdmcp.h"

typedef enum {
	XDM_ST_OFF = 0,
	XDM_ST_QUERY,
	XDM_ST_COLLECT_WAIT,
	XDM_ST_REQUEST,
	XDM_ST_MANAGE,
	XDM_ST_RUN_SESSION,
	XDM_ST_KEEPALIVE
} XdmState;

static struct {
	XdmcpMode mode;
	XdmState  state;
	int       fd;
	int       port;
	int       display_num;
	int       once;
	int       retries;
	int       had_clients;
	uint32_t  session_id;
	uint32_t  local_ip_be;
	struct sockaddr_in peer_addr;
	struct sockaddr_in mgr_addr;
	uint64_t  deadline_ms;
	uint64_t  keepalive_ms;
} g_xdm;

static uint64_t mon_ms(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (uint64_t)tv.tv_sec * 1000ull + (uint64_t)(tv.tv_usec / 1000);
}

static uint32_t resolve_local_ip(const char *from_ip, const struct sockaddr_in *peer)
{
	struct in_addr ina;
	int pfd;
	struct sockaddr_in loc;
	socklen_t slen = sizeof(loc);

	if (from_ip && *from_ip && inet_aton(from_ip, &ina) != 0)
		return ina.s_addr;
	if (peer && peer->sin_addr.s_addr != htonl(INADDR_BROADCAST)) {
		pfd = socket(AF_INET, SOCK_DGRAM, 0);
		if (pfd >= 0) {
			if (connect(pfd, (const struct sockaddr *)peer, sizeof(*peer)) == 0 &&
			    getsockname(pfd, (struct sockaddr *)&loc, &slen) == 0 &&
			    loc.sin_addr.s_addr != 0) {
				close(pfd);
				return loc.sin_addr.s_addr;
			}
			close(pfd);
		}
	}
	return htonl(INADDR_LOOPBACK);
}

static void send_pkt(const uint8_t *buf, size_t len, const struct sockaddr_in *dst)
{
	if (g_xdm.fd < 0 || !buf || !len)
		return;
	(void)sendto(g_xdm.fd, buf, len, 0, (const struct sockaddr *)dst, sizeof(*dst));
}

static void send_query(void)
{
	uint8_t buf[64];
	XdmBuf b;
	uint16_t op = (g_xdm.mode == XDMCP_MODE_BROADCAST) ? XDMCP_BROADCAST_QUERY :
	    ((g_xdm.mode == XDMCP_MODE_INDIRECT) ? XDMCP_INDIRECT_QUERY : XDMCP_QUERY);
	xdm_buf_init_wr(&b, buf, sizeof(buf));
	xdm_wr_header(&b, op);
	xdm_wr8(&b, 0); /* 0 authentication names */
	xdm_wr_finish_header(&b);
	send_pkt(b.data, b.len, &g_xdm.peer_addr);
	g_xdm.state = (g_xdm.mode == XDMCP_MODE_QUERY) ? XDM_ST_QUERY : XDM_ST_COLLECT_WAIT;
	g_xdm.deadline_ms = mon_ms() + 2000ull * (uint64_t)(1 << (g_xdm.retries < 3 ? g_xdm.retries : 3));
}

static void send_request(void)
{
	static const char mfg[] = "PanoBSD-Xfbdev";
	static const char auth1[] = "XDM-AUTHORIZATION-1";
	static const char auth2[] = "MIT-MAGIC-COOKIE-1";
	uint8_t buf[256];
	uint8_t ip4[4];
	XdmBuf b;

	memcpy(ip4, &g_xdm.local_ip_be, 4);
	xdm_buf_init_wr(&b, buf, sizeof(buf));
	xdm_wr_header(&b, XDMCP_REQUEST);
	xdm_wr16(&b, (uint16_t)g_xdm.display_num);
	xdm_wr8(&b, 1);          /* connectionTypes count */
	xdm_wr16(&b, 0);         /* FamilyInternet */
	xdm_wr8(&b, 1);          /* connectionAddresses count */
	xdm_wr_array8(&b, ip4, 4);
	xdm_wr_array8(&b, NULL, 0); /* authenticationName (empty) */
	xdm_wr_array8(&b, NULL, 0); /* authenticationData (empty) */
	xdm_wr8(&b, 2);          /* authorizationNames count */
	xdm_wr_array8(&b, (const uint8_t *)auth1, (uint16_t)(sizeof(auth1) - 1u));
	xdm_wr_array8(&b, (const uint8_t *)auth2, (uint16_t)(sizeof(auth2) - 1u));
	xdm_wr_array8(&b, (const uint8_t *)mfg, (uint16_t)(sizeof(mfg) - 1u));
	xdm_wr_finish_header(&b);
	send_pkt(b.data, b.len, &g_xdm.mgr_addr);
	g_xdm.state = XDM_ST_REQUEST;
	g_xdm.deadline_ms = mon_ms() + 3000ull;
}

static void send_manage(void)
{
	static const char cls[] = "MIT-unspecified";
	uint8_t buf[128];
	XdmBuf b;
	xdm_buf_init_wr(&b, buf, sizeof(buf));
	xdm_wr_header(&b, XDMCP_MANAGE);
	xdm_wr32(&b, g_xdm.session_id);
	xdm_wr16(&b, (uint16_t)g_xdm.display_num);
	xdm_wr_array8(&b, (const uint8_t *)cls, (uint16_t)(sizeof(cls) - 1u));
	xdm_wr_finish_header(&b);
	send_pkt(b.data, b.len, &g_xdm.mgr_addr);
	g_xdm.state = XDM_ST_MANAGE;
	g_xdm.deadline_ms = mon_ms() + 4000ull;
}

static void send_keepalive(void)
{
	uint8_t buf[64];
	XdmBuf b;
	xdm_buf_init_wr(&b, buf, sizeof(buf));
	xdm_wr_header(&b, XDMCP_KEEPALIVE);
	xdm_wr16(&b, (uint16_t)g_xdm.display_num);
	xdm_wr32(&b, g_xdm.session_id);
	xdm_wr_finish_header(&b);
	send_pkt(b.data, b.len, &g_xdm.mgr_addr);
	g_xdm.state = XDM_ST_KEEPALIVE;
	g_xdm.deadline_ms = mon_ms() + 5000ull;
}

int xdmcp_client_init(XdmcpMode mode, const char *host, int port, const char *from_ip,
    int display_num, int once)
{
	struct sockaddr_in bind_sa;
	int one = 1;

	memset(&g_xdm, 0, sizeof(g_xdm));
	g_xdm.fd = -1;
	if (mode == XDMCP_MODE_NONE)
		return 0;

	g_xdm.mode = mode;
	g_xdm.port = (port > 0) ? port : XDMCP_DEFAULT_PORT;
	g_xdm.display_num = display_num;
	g_xdm.once = once;

	g_xdm.fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (g_xdm.fd < 0) {
		perror("Xfbdev: xdmcp socket");
		return -1;
	}
	if (mode == XDMCP_MODE_BROADCAST)
		setsockopt(g_xdm.fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
	fcntl(g_xdm.fd, F_SETFL, O_NONBLOCK);

	memset(&bind_sa, 0, sizeof(bind_sa));
	bind_sa.sin_family = AF_INET;
	bind_sa.sin_port = 0;
	if (from_ip && *from_ip && inet_aton(from_ip, &bind_sa.sin_addr) != 0)
		g_xdm.local_ip_be = bind_sa.sin_addr.s_addr;
	else
		bind_sa.sin_addr.s_addr = INADDR_ANY;
	(void)bind(g_xdm.fd, (struct sockaddr *)&bind_sa, sizeof(bind_sa));

	memset(&g_xdm.peer_addr, 0, sizeof(g_xdm.peer_addr));
	g_xdm.peer_addr.sin_family = AF_INET;
	g_xdm.peer_addr.sin_port = htons((uint16_t)g_xdm.port);
	if (mode == XDMCP_MODE_BROADCAST) {
		g_xdm.peer_addr.sin_addr.s_addr = htonl(INADDR_BROADCAST);
	} else {
		if (!host || !*host)
			host = "127.0.0.1";
		if (inet_aton(host, &g_xdm.peer_addr.sin_addr) == 0) {
			struct hostent *he = gethostbyname(host);
			if (he && he->h_addr_list && he->h_addr_list[0])
				memcpy(&g_xdm.peer_addr.sin_addr, he->h_addr_list[0], 4);
			else {
				fprintf(stderr, "Xfbdev: cannot resolve XDMCP host '%s'\n", host);
				close(g_xdm.fd);
				g_xdm.fd = -1;
				return -1;
			}
		}
	}

	g_xdm.local_ip_be = resolve_local_ip(from_ip, &g_xdm.peer_addr);
	g_xdm.mgr_addr = g_xdm.peer_addr;
	send_query();
	return 0;
}

int xdmcp_client_fd(void) { return g_xdm.fd; }
int xdmcp_client_is_once(void) { return g_xdm.once; }
int xdmcp_client_active(void) { return g_xdm.mode != XDMCP_MODE_NONE; }

int xdmcp_client_timeout_ms(void)
{
	uint64_t now;
	if (g_xdm.mode == XDMCP_MODE_NONE || g_xdm.state == XDM_ST_OFF)
		return 200;
	now = mon_ms();
	if (g_xdm.state == XDM_ST_RUN_SESSION) {
		if (now >= g_xdm.keepalive_ms) return 10;
		uint64_t d = g_xdm.keepalive_ms - now;
		return (d > 1000ull) ? 1000 : (int)d;
	}
	if (now >= g_xdm.deadline_ms)
		return 10;
	{
		uint64_t d = g_xdm.deadline_ms - now;
		return (d > 500ull) ? 500 : (int)d;
	}
}

void xdmcp_client_on_rx(void)
{
	uint8_t pkt[1024];
	struct sockaddr_in from;
	socklen_t flen = sizeof(from);
	ssize_t n;

	if (g_xdm.fd < 0)
		return;
	while ((n = recvfrom(g_xdm.fd, pkt, sizeof(pkt), 0, (struct sockaddr *)&from, &flen)) > 0) {
		XdmBuf b;
		uint16_t op = 0, plen = 0;
		xdm_buf_init_rd(&b, pkt, (size_t)n);
		if (xdm_rd_header(&b, &op, &plen) != 0)
			continue;

		switch (op) {
		case XDMCP_WILLING:
			if (g_xdm.state == XDM_ST_QUERY || g_xdm.state == XDM_ST_COLLECT_WAIT) {
				g_xdm.mgr_addr = from;
				g_xdm.retries = 0;
				g_xdm.had_clients = 0;
				send_request();
			}
			break;

		case XDMCP_UNWILLING:
			g_xdm.retries++;
			g_xdm.deadline_ms = mon_ms() + 5000ull;
			break;

		case XDMCP_ACCEPT:
			if (g_xdm.state == XDM_ST_REQUEST) {
				uint8_t sname[128], sdata[128], zname[128], zdata[128];
				uint16_t znl = 0, zdl = 0;
				g_xdm.session_id = xdm_rd32(&b);
				(void)xdm_rd_array8(&b, sname, sizeof(sname), NULL);
				(void)xdm_rd_array8(&b, sdata, sizeof(sdata), NULL);
				if (xdm_rd_array8(&b, zname, sizeof(zname), &znl) == 0 &&
				    xdm_rd_array8(&b, zdata, sizeof(zdata), &zdl) == 0) {
					xfbdev_auth_set_xdmcp((const char *)zname, znl, zdata, zdl);
					g_xdm.retries = 0;
					send_manage();
				}
			}
			break;

		case XDMCP_DECLINE:
		case XDMCP_REFUSE:
		case XDMCP_FAILED:
			xfbdev_reset_session();
			if (g_xdm.once && op == XDMCP_FAILED) {
				xfbdev_request_shutdown();
				return;
			}
			g_xdm.retries = 0;
			send_query();
			break;

		case XDMCP_ALIVE:
			if (g_xdm.state == XDM_ST_KEEPALIVE) {
				uint8_t running = xdm_rd8(&b);
				uint32_t sid = xdm_rd32(&b);
				if (!running || sid != g_xdm.session_id) {
					xfbdev_reset_session();
					if (g_xdm.once) {
						xfbdev_request_shutdown();
						return;
					}
					g_xdm.retries = 0;
					send_query();
				} else {
					g_xdm.state = XDM_ST_RUN_SESSION;
					g_xdm.keepalive_ms = mon_ms() + 30000ull;
				}
			}
			break;

		default:
			break;
		}
		flen = sizeof(from);
	}
}

void xdmcp_client_tick(void)
{
	uint64_t now = mon_ms();
	if (g_xdm.mode == XDMCP_MODE_NONE || g_xdm.state == XDM_ST_OFF)
		return;

	if (g_xdm.state == XDM_ST_MANAGE && g_xdm.had_clients) {
		g_xdm.state = XDM_ST_RUN_SESSION;
		g_xdm.keepalive_ms = now + 30000ull;
		return;
	}

	if (g_xdm.state == XDM_ST_RUN_SESSION) {
		if (now >= g_xdm.keepalive_ms)
			send_keepalive();
		return;
	}

	if (now < g_xdm.deadline_ms)
		return;

	g_xdm.retries++;
	if (g_xdm.state == XDM_ST_QUERY || g_xdm.state == XDM_ST_COLLECT_WAIT) {
		send_query();
	} else if (g_xdm.state == XDM_ST_REQUEST) {
		if (g_xdm.retries < 4) send_request();
		else { g_xdm.retries = 0; send_query(); }
	} else if (g_xdm.state == XDM_ST_MANAGE) {
		if (g_xdm.retries < 4) send_manage();
		else { xfbdev_reset_session(); g_xdm.retries = 0; send_query(); }
	} else if (g_xdm.state == XDM_ST_KEEPALIVE) {
		if (g_xdm.retries < 3) send_keepalive();
		else {
			xfbdev_reset_session();
			if (g_xdm.once) xfbdev_request_shutdown();
			else { g_xdm.retries = 0; send_query(); }
		}
	}
}

void xdmcp_client_notify_session_activity(int client_count)
{
	if (g_xdm.mode == XDMCP_MODE_NONE)
		return;
	if (client_count > 0) {
		g_xdm.had_clients = 1;
		if (g_xdm.state == XDM_ST_MANAGE) {
			g_xdm.state = XDM_ST_RUN_SESSION;
			g_xdm.keepalive_ms = mon_ms() + 30000ull;
		}
	}
}

void xdmcp_client_notify_session_closed(void)
{
	if (g_xdm.mode == XDMCP_MODE_NONE || !g_xdm.had_clients)
		return;
	g_xdm.had_clients = 0;
	xfbdev_reset_session();
	if (g_xdm.once) {
		xfbdev_request_shutdown();
		return;
	}
	g_xdm.retries = 0;
	send_query();
}

void xdmcp_client_shutdown(void)
{
	if (g_xdm.fd >= 0) {
		close(g_xdm.fd);
		g_xdm.fd = -1;
	}
	g_xdm.mode = XDMCP_MODE_NONE;
	g_xdm.state = XDM_ST_OFF;
}
