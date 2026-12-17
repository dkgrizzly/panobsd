/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <X11/Xauth.h>
#include <X11/XdmWrap.h>
#include "xfbdev_internal.h"
#include "../common/xdmcp.h"

#define MAX_AUTH_RECORDS 32
#define MAX_HOSTS        32
#define MAX_REPLAY_CACHE 32

typedef struct {
	int      active;
	char     proto[32];
	uint8_t  data[64];
	uint16_t dlen;
} AuthRecord;

typedef struct {
	int      active;
	uint16_t family;
	uint16_t len;
	uint8_t  addr[16];
} HostEntry;

typedef struct {
	uint8_t  rho[8];
	uint32_t addr_be;
	uint16_t port_be;
	uint32_t ts;
} ReplayEntry;

static char       g_auth_file[256];
static AuthRecord g_file_recs[MAX_AUTH_RECORDS];
static int        g_has_file_auth = 0;

static int        g_has_xdmcp_auth = 0;
static char       g_xdmcp_proto[32];
static uint8_t    g_xdmcp_data[64];
static uint16_t   g_xdmcp_dlen = 0;

static HostEntry  g_hosts[MAX_HOSTS];
static int        g_access_enabled = 1;

static ReplayEntry g_replays[MAX_REPLAY_CACHE];
static int         g_replay_idx = 0;

static uint16_t rd16_le(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static void wr16_le(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static void wr32_le(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

static int ct_memcmp(const void *a, const void *b, size_t n)
{
	const uint8_t *pa = (const uint8_t *)a;
	const uint8_t *pb = (const uint8_t *)b;
	uint8_t diff = 0;
	size_t i;
	for (i = 0; i < n; i++)
		diff |= (uint8_t)(pa[i] ^ pb[i]);
	return diff != 0;
}

static void load_auth_file(void)
{
	FILE *fp;
	Xauth *au;
	int i = 0;

	memset(g_file_recs, 0, sizeof(g_file_recs));
	g_has_file_auth = 0;
	if (!g_auth_file[0])
		return;
	fp = fopen(g_auth_file, "rb");
	if (!fp) {
		/* Missing auth file with -auth still enforces authorization! */
		g_has_file_auth = 1;
		return;
	}
	g_has_file_auth = 1;
	while (i < MAX_AUTH_RECORDS && (au = XauReadAuth(fp)) != NULL) {
		if (au->name_length > 0 && au->name_length < sizeof(g_file_recs[i].proto) &&
		    au->data_length <= sizeof(g_file_recs[i].data)) {
			g_file_recs[i].active = 1;
			memcpy(g_file_recs[i].proto, au->name, au->name_length);
			g_file_recs[i].proto[au->name_length] = '\0';
			if (au->data_length > 0 && au->data)
				memcpy(g_file_recs[i].data, au->data, au->data_length);
			g_file_recs[i].dlen = au->data_length;
			i++;
		}
		XauDisposeAuth(au);
	}
	fclose(fp);
}

void xfbdev_auth_set_file(const char *path)
{
	if (!path || !*path)
		return;
	snprintf(g_auth_file, sizeof(g_auth_file), "%s", path);
	load_auth_file();
}

void xfbdev_auth_set_xdmcp(const char *proto, uint16_t plen, const uint8_t *data, uint16_t dlen)
{
	g_has_xdmcp_auth = 0;
	memset(g_xdmcp_proto, 0, sizeof(g_xdmcp_proto));
	memset(g_xdmcp_data, 0, sizeof(g_xdmcp_data));
	g_xdmcp_dlen = 0;
	if (!proto || plen == 0 || plen >= sizeof(g_xdmcp_proto) || dlen > sizeof(g_xdmcp_data))
		return;
	memcpy(g_xdmcp_proto, proto, plen);
	g_xdmcp_proto[plen] = '\0';
	if (dlen > 0 && data)
		memcpy(g_xdmcp_data, data, dlen);
	g_xdmcp_dlen = dlen;
	g_has_xdmcp_auth = 1;
}

void xfbdev_auth_reset_xdmcp(void)
{
	g_has_xdmcp_auth = 0;
	memset(g_xdmcp_proto, 0, sizeof(g_xdmcp_proto));
	memset(g_xdmcp_data, 0, sizeof(g_xdmcp_data));
	g_xdmcp_dlen = 0;
	memset(g_replays, 0, sizeof(g_replays));
}

static int verify_xdm_packet(const uint8_t *key16, const uint8_t *pkt24, uint32_t peer_ip)
{
	uint32_t now_s = (uint32_t)time(NULL);
	uint32_t addr_be = 0, ts = 0;
	uint16_t port_be = 0;
	int i;

	if (XdmAuthVerifyClientPacket(key16, pkt24, peer_ip, now_s, 1200u,
	    &addr_be, &port_be, &ts) != 0)
		return 0;

	/* Reject exact replay of previously presented {rho, addr, port, ts} */
	for (i = 0; i < MAX_REPLAY_CACHE; i++) {
		if (g_replays[i].ts == ts && g_replays[i].addr_be == addr_be &&
		    g_replays[i].port_be == port_be &&
		    memcmp(g_replays[i].rho, key16, 8) == 0) {
			return 0;
		}
	}
	memcpy(g_replays[g_replay_idx].rho, key16, 8);
	g_replays[g_replay_idx].addr_be = addr_be;
	g_replays[g_replay_idx].port_be = port_be;
	g_replays[g_replay_idx].ts = ts;
	g_replay_idx = (g_replay_idx + 1) % MAX_REPLAY_CACHE;
	return 1;
}

static int match_record(const char *rec_proto, const uint8_t *rec_data, uint16_t rec_dlen,
    const char *cli_proto, uint16_t cli_plen, const uint8_t *cli_data, uint16_t cli_dlen,
    uint32_t peer_ip)
{
	if (strlen(rec_proto) != cli_plen || memcmp(rec_proto, cli_proto, cli_plen) != 0)
		return 0;
	if (strcmp(rec_proto, "MIT-MAGIC-COOKIE-1") == 0) {
		return (cli_dlen == rec_dlen && ct_memcmp(rec_data, cli_data, rec_dlen) == 0);
	}
	if (strcmp(rec_proto, "XDM-AUTHORIZATION-1") == 0) {
		if (rec_dlen != 16 || cli_dlen != 24)
			return 0;
		return verify_xdm_packet(rec_data, cli_data, peer_ip);
	}
	return 0;
}

static int peer_in_host_list(const SClient *c)
{
	int i;
	if (c->is_local) {
		for (i = 0; i < MAX_HOSTS; i++) {
			if (g_hosts[i].active && g_hosts[i].family == FamilyLocal)
				return 1;
		}
		return 0;
	}
	for (i = 0; i < MAX_HOSTS; i++) {
		if (g_hosts[i].active && g_hosts[i].family == FamilyInternet &&
		    g_hosts[i].len == 4 && memcmp(g_hosts[i].addr, &c->peer_ip_be, 4) == 0)
			return 1;
	}
	return 0;
}

int xfbdev_auth_check_connect(int ci, const char *proto, uint16_t plen,
    const uint8_t *data, uint16_t dlen, char *reason_out, size_t rcap)
{
	const SClient *c = &g_clients[ci];
	int i;

	if (g_has_file_auth)
		load_auth_file();

	/* Check credentials if supplied */
	if (plen > 0) {
		if (g_has_xdmcp_auth &&
		    match_record(g_xdmcp_proto, g_xdmcp_data, g_xdmcp_dlen,
		        proto, plen, data, dlen, c->is_local ? 0 : c->peer_ip_be)) {
			return 0;
		}
		for (i = 0; i < MAX_AUTH_RECORDS; i++) {
			if (g_file_recs[i].active &&
			    match_record(g_file_recs[i].proto, g_file_recs[i].data, g_file_recs[i].dlen,
			        proto, plen, data, dlen, c->is_local ? 0 : c->peer_ip_be)) {
				return 0;
			}
		}
		if (g_has_file_auth || g_has_xdmcp_auth) {
			snprintf(reason_out, rcap, "Invalid X11 authorization");
			return -1;
		}
	}

	/* No valid cookie supplied: check host access control and default local policy */
	if (!g_access_enabled)
		return 0;
	if (peer_in_host_list(c))
		return 0;
	if (!g_has_file_auth && !g_has_xdmcp_auth &&
	    (c->is_local || c->peer_ip_be == htonl(INADDR_LOOPBACK))) {
		return 0;
	}

	snprintf(reason_out, rcap, "No protocol specified / authorization required");
	return -1;
}

void xfbdev_handle_change_hosts(int ci, const uint8_t *req, size_t len)
{
	uint8_t mode;
	uint8_t fam;
	uint16_t alen;
	int i;
	(void)ci;
	if (len < 8u)
		return;
	mode = req[1]; /* 0 = Insert, 1 = Delete */
	fam = req[4];
	alen = rd16_le(req + 6);
	if (8u + alen > len || alen > 16u)
		return;

	if (mode == 0) {
		for (i = 0; i < MAX_HOSTS; i++) {
			if (g_hosts[i].active && g_hosts[i].family == fam &&
			    g_hosts[i].len == alen &&
			    (alen == 0 || memcmp(g_hosts[i].addr, req + 8, alen) == 0))
				return;
		}
		for (i = 0; i < MAX_HOSTS; i++) {
			if (!g_hosts[i].active) {
				g_hosts[i].active = 1;
				g_hosts[i].family = fam;
				g_hosts[i].len = alen;
				if (alen > 0)
					memcpy(g_hosts[i].addr, req + 8, alen);
				return;
			}
		}
	} else {
		for (i = 0; i < MAX_HOSTS; i++) {
			if (g_hosts[i].active && g_hosts[i].family == fam &&
			    g_hosts[i].len == alen &&
			    (alen == 0 || memcmp(g_hosts[i].addr, req + 8, alen) == 0)) {
				g_hosts[i].active = 0;
			}
		}
	}
}

void xfbdev_handle_list_hosts(int ci)
{
	uint8_t rep[32];
	uint16_t count = 0;
	size_t extra_bytes = 0, pos = 0;
	uint8_t *extra;
	int i;

	for (i = 0; i < MAX_HOSTS; i++) {
		if (g_hosts[i].active) {
			count++;
			extra_bytes += 4u + ((g_hosts[i].len + 3u) & ~3u);
		}
	}
	memset(rep, 0, sizeof(rep));
	rep[0] = 1;
	rep[1] = (uint8_t)(g_access_enabled ? 1 : 0);
	wr16_le(rep + 2, g_clients[ci].seq);
	wr32_le(rep + 4, (uint32_t)(extra_bytes / 4u));
	wr16_le(rep + 8, count);
	xfbdev_send_pkt(ci, rep);

	if (extra_bytes > 0) {
		extra = (uint8_t *)calloc(1, extra_bytes);
		if (!extra)
			return;
		for (i = 0; i < MAX_HOSTS; i++) {
			if (!g_hosts[i].active)
				continue;
			extra[pos] = (uint8_t)g_hosts[i].family;
			wr16_le(extra + pos + 2, g_hosts[i].len);
			if (g_hosts[i].len > 0)
				memcpy(extra + pos + 4, g_hosts[i].addr, g_hosts[i].len);
			pos += 4u + ((g_hosts[i].len + 3u) & ~3u);
		}
		if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, extra, extra_bytes) != 0)
			xfbdev_close_client(ci);
		free(extra);
	}
}

void xfbdev_handle_set_access(int ci, const uint8_t *req)
{
	(void)ci;
	g_access_enabled = (req[1] != 0);
}
