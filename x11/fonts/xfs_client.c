/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netdb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "../common/xfont.h"
#include "xfs_proto.h"

#define MAX_XFS_CONNS 8

typedef struct {
	int      active;
	char     host[128];
	int      port;
	int      fd;
	uint16_t seq;
	uint32_t next_fid;
} XfsConn;

static XfsConn g_xfs_conns[MAX_XFS_CONNS];
static int g_xfs_conns_inited = 0;

static void fs_init_conns(void)
{
	int i;
	if (g_xfs_conns_inited)
		return;
	for (i = 0; i < MAX_XFS_CONNS; i++)
		g_xfs_conns[i].fd = -1;
	g_xfs_conns_inited = 1;
}

static void fs_wr16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)(v >> 8);
}

static void fs_wr32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static uint16_t fs_rd16(const uint8_t *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t fs_rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int fs_write_all(int fd, const void *buf, size_t n)
{
	const uint8_t *p = (const uint8_t *)buf;
	size_t off = 0;
	while (off < n) {
		ssize_t w = write(fd, p + off, n - off);
		if (w < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		off += (size_t)w;
	}
	return 0;
}

static int fs_read_all(int fd, void *buf, size_t n)
{
	uint8_t *p = (uint8_t *)buf;
	size_t off = 0;
	while (off < n) {
		ssize_t r = read(fd, p + off, n - off);
		if (r <= 0) {
			if (r < 0 && errno == EINTR)
				continue;
			return -1;
		}
		off += (size_t)r;
	}
	return 0;
}

int xfs_parse_spec(const char *spec, char *host_out, size_t hcap, int *port_out)
{
	const char *p, *colon;
	int port = FS_DEFAULT_PORT;

	if (!spec || strncmp(spec, "tcp/", 4) != 0)
		return -1;
	p = spec + 4;
	colon = strchr(p, ':');
	if (colon) {
		size_t hl = (size_t)(colon - p);
		if (hl == 0 || hl >= hcap)
			return -1;
		memcpy(host_out, p, hl);
		host_out[hl] = '\0';
		port = atoi(colon + 1);
		if (port <= 0) port = FS_DEFAULT_PORT;
	} else {
		if (!*p || strlen(p) >= hcap)
			return -1;
		snprintf(host_out, hcap, "%s", p);
	}
	if (port_out)
		*port_out = port;
	return 0;
}

static void fs_drop_conn(XfsConn *xc)
{
	if (xc->fd >= 0) {
		close(xc->fd);
		xc->fd = -1;
	}
	xc->active = 0;
}

static XfsConn *fs_get_conn(const char *spec)
{
	char host[128];
	int port = FS_DEFAULT_PORT;
	int i, free_slot = -1;
	struct sockaddr_in sin;
	struct hostent *he;
	int fd;
	uint8_t cpref[8], spref[12];
	uint32_t alt_len;

	fs_init_conns();
	if (xfs_parse_spec(spec, host, sizeof(host), &port) != 0)
		return NULL;
	for (i = 0; i < MAX_XFS_CONNS; i++) {
		if (g_xfs_conns[i].active && g_xfs_conns[i].port == port &&
		    strcmp(g_xfs_conns[i].host, host) == 0 && g_xfs_conns[i].fd >= 0)
			return &g_xfs_conns[i];
		if (!g_xfs_conns[i].active && free_slot < 0)
			free_slot = i;
	}
	if (free_slot < 0)
		free_slot = 0;
	fs_drop_conn(&g_xfs_conns[free_slot]);

	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		return NULL;
	{
		struct timeval tv;
		tv.tv_sec = 5;
		tv.tv_usec = 0;
		(void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		(void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	}
	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_port = htons((uint16_t)port);
	if (inet_aton(host, &sin.sin_addr) == 0) {
		he = gethostbyname(host);
		if (he && he->h_addr_list && he->h_addr_list[0])
			memcpy(&sin.sin_addr, he->h_addr_list[0], 4);
		else {
			close(fd);
			return NULL;
		}
	}
	if (connect(fd, (struct sockaddr *)&sin, sizeof(sin)) < 0) {
		close(fd);
		return NULL;
	}

	memset(cpref, 0, sizeof(cpref));
	cpref[0] = 'l';
	cpref[1] = 0; /* num_auths = 0 */
	fs_wr16(cpref + 2, FS_MAJOR_VERSION);
	fs_wr16(cpref + 4, FS_MINOR_VERSION);
	if (fs_write_all(fd, cpref, 8) != 0 || fs_read_all(fd, spref, 12) != 0) {
		close(fd);
		return NULL;
	}
	/* fsConnSetup: status(2) == 0 means success; alternate_len at +8, auth_len at +10 */
	if (fs_rd16(spref + 0) != 0) {
		close(fd);
		return NULL;
	}
	{
		uint16_t auth_len = fs_rd16(spref + 10);
		size_t skip = ((size_t)fs_rd16(spref + 8) + (size_t)auth_len) * 4u;
		alt_len = spref[1];
		(void)alt_len;
		if (skip > 65536u) {
			close(fd);
			return NULL;
		}
		if (skip > 0) {
			uint8_t *tmp = (uint8_t *)malloc(skip);
			if (!tmp || fs_read_all(fd, tmp, skip) != 0) {
				free(tmp);
				close(fd);
				return NULL;
			}
			free(tmp);
		}
	}

	/* Read fsConnSetupAccept (12B header + (length - 3) * 4B vendor string) */
	{
		uint8_t acc[12];
		uint32_t acc_dwords;
		size_t vskip;
		if (fs_read_all(fd, acc, 12) != 0) {
			close(fd);
			return NULL;
		}
		acc_dwords = fs_rd32(acc + 0);
		if (acc_dwords < 3u || acc_dwords > 16384u) {
			close(fd);
			return NULL;
		}
		vskip = (size_t)(acc_dwords - 3u) * 4u;
		if (vskip > 0) {
			uint8_t *tmp = (uint8_t *)malloc(vskip);
			if (!tmp || fs_read_all(fd, tmp, vskip) != 0) {
				free(tmp);
				close(fd);
				return NULL;
			}
			free(tmp);
		}
	}

	/* Set a default 75x75 dpi, 12pt resolution for scalable font servers (xfstt/xfs) */
	{
		uint8_t res_req[12];
		memset(res_req, 0, sizeof(res_req));
		res_req[0] = FS_SetResolution;
		res_req[1] = 1; /* num_resolutions */
		fs_wr16(res_req + 2, 3);
		fs_wr16(res_req + 4, 75);
		fs_wr16(res_req + 6, 75);
		fs_wr16(res_req + 8, 120);
		if (fs_write_all(fd, res_req, sizeof(res_req)) != 0) {
			close(fd);
			return NULL;
		}
	}

	{
		XfsConn *xc = &g_xfs_conns[free_slot];
		xc->active = 1;
		snprintf(xc->host, sizeof(xc->host), "%s", host);
		xc->port = port;
		xc->fd = fd;
		xc->seq = 1;
		xc->next_fid = 1;
		return xc;
	}
}

/* Read an XFS reply packet: 8-byte fsGenericReply header with length in 4-byte units at offset 4 */
static int fs_read_reply(XfsConn *xc, uint8_t hdr[8], uint8_t **payload_out, size_t *len_out)
{
	*payload_out = NULL;
	*len_out = 0;
	for (;;) {
		uint32_t dwords;
		size_t extra;
		uint8_t *buf = NULL;

		memset(hdr, 0xff, 8);
		if (fs_read_all(xc->fd, hdr, 8) != 0)
			return -1;
		dwords = fs_rd32(hdr + 4);
		if (dwords < 2u || dwords > (512u * 1024u)) {
			hdr[0] = 0xff;
			return -1;
		}
		extra = (size_t)(dwords - 2u) * 4u;
		if (extra > 0) {
			buf = (uint8_t *)malloc(extra);
			if (!buf || fs_read_all(xc->fd, buf, extra) != 0) {
				free(buf);
				hdr[0] = 0xff;
				return -1;
			}
		}
		if (hdr[0] == FS_Event) {
			free(buf);
			continue;
		}
		*payload_out = buf;
		*len_out = extra;
		return (hdr[0] == FS_Reply) ? 0 : -1;
	}
}

int xfs_list_fonts(const char *spec, const char *pattern, int max_names, XFontNameList *out)
{
	XfsConn *xc = fs_get_conn(spec);
	size_t plen = pattern ? strlen(pattern) : 0;
	size_t tot = 12u + ((plen + 3u) & ~3u);
	uint8_t *req;
	uint8_t hdr[8];
	uint8_t *pay = NULL;
	size_t pay_len = 0, off = 0;
	uint32_t nfonts, i;

	if (!xc || !pattern || !out)
		return -1;
	req = (uint8_t *)calloc(1, tot);
	if (!req)
		return -1;
	req[0] = FS_ListFonts;
	req[1] = 0;
	fs_wr16(req + 2, (uint16_t)(tot / 4u));
	fs_wr32(req + 4, (uint32_t)max_names);
	fs_wr16(req + 8, (uint16_t)plen);
	if (plen > 0)
		memcpy(req + 12, pattern, plen);
	xc->seq++;
	if (fs_write_all(xc->fd, req, tot) != 0) {
		free(req);
		fs_drop_conn(xc);
		return -1;
	}
	free(req);

	if (fs_read_reply(xc, hdr, &pay, &pay_len) != 0) {
		free(pay);
		if (hdr[0] == FS_Error)
			return 0;
		fs_drop_conn(xc);
		return -1;
	}
	if (pay_len < 8u) {
		free(pay);
		return 0;
	}
	nfonts = fs_rd32(pay + 4);
	off = 8u;
	for (i = 0; i < nfonts && off < pay_len && out->count < max_names; i++) {
		uint8_t l = pay[off++];
		if (off + l > pay_len)
			break;
		{
			char name[256];
			size_t cp = (l < sizeof(name) - 1u) ? l : (sizeof(name) - 1u);
			memcpy(name, pay + off, cp);
			while (cp > 0 && name[cp - 1u] == '\0')
				cp--;
			name[cp] = '\0';
			if (cp > 0)
				xfont_namelist_add(out, name);
		}
		off += l;
	}
	free(pay);
	return 0;
}

static void fs_send_close_font(XfsConn *xc, uint32_t fid)
{
	uint8_t req[8];
	memset(req, 0, sizeof(req));
	req[0] = FS_CloseFont;
	fs_wr16(req + 2, 2);
	fs_wr32(req + 4, fid);
	xc->seq++;
	if (fs_write_all(xc->fd, req, sizeof(req)) != 0)
		fs_drop_conn(xc);
}

static XFontObj *fs_open_font_once(XfsConn *xc, const char *name, int *conn_dead)
{
	size_t nlen = name ? strlen(name) : 0;
	size_t str_bytes = 1u + nlen;
	size_t tot = 16u + ((str_bytes + 3u) & ~3u);
	uint8_t *req;
	uint8_t hdr[8];
	uint8_t *pay = NULL;
	size_t pay_len = 0;
	uint32_t fid;
	XFontObj *f;
	int16_t asc = 13, desc = 3;
	uint16_t first_c = 32, last_c = 126, def_c = 32;
	uint8_t range_req[16];
	uint32_t nextents, count = 0, i;

	*conn_dead = 0;
	if (!xc || nlen == 0 || nlen > 255u)
		return NULL;

	fid = xc->next_fid++;
	if (fid == 0) fid = xc->next_fid++;
	req = (uint8_t *)calloc(1, tot);
	if (!req)
		return NULL;
	req[0] = FS_OpenBitmapFont;
	fs_wr16(req + 2, (uint16_t)(tot / 4u));
	fs_wr32(req + 4, fid);
	fs_wr32(req + 8, FS_CANONICAL_MASK);
	fs_wr32(req + 12, FS_CANONICAL_FORMAT);
	req[16] = (uint8_t)nlen;
	memcpy(req + 17, name, nlen);
	xc->seq++;
	if (fs_write_all(xc->fd, req, tot) != 0) {
		free(req);
		fs_drop_conn(xc);
		*conn_dead = 1;
		return NULL;
	}
	free(req);

	if (fs_read_reply(xc, hdr, &pay, &pay_len) != 0) {
		free(pay);
		if (hdr[0] != FS_Error) {
			fs_drop_conn(xc);
			*conn_dead = 1;
		}
		return NULL;
	}
	free(pay);
	pay = NULL;

	/* QueryXInfo: 8B req -> 8B fsGenericReply + >=40B fsXFontInfoHeader */
	memset(range_req, 0, sizeof(range_req));
	range_req[0] = FS_QueryXInfo;
	fs_wr16(range_req + 2, 2);
	fs_wr32(range_req + 4, fid);
	xc->seq++;
	if (fs_write_all(xc->fd, range_req, 8) != 0 ||
	    fs_read_reply(xc, hdr, &pay, &pay_len) != 0 || pay_len < 40u) {
		free(pay);
		if (hdr[0] == FS_Error) {
			fs_send_close_font(xc, fid);
		} else {
			fs_drop_conn(xc);
			*conn_dead = 1;
		}
		return NULL;
	}
	{
		uint8_t min_hi = pay[4], min_lo = pay[5];
		uint8_t max_hi = pay[6], max_lo = pay[7];
		uint8_t def_hi = pay[10], def_lo = pay[11];
		first_c = (min_hi == 0) ? min_lo : 0u;
		last_c = (max_hi == 0) ? max_lo : (XFONT_MAX_GLYPHS - 1u);
		if (last_c >= XFONT_MAX_GLYPHS) last_c = XFONT_MAX_GLYPHS - 1u;
		if (first_c > last_c) { first_c = 32; last_c = 126; }
		def_c = (def_hi == 0 && def_lo >= first_c && def_lo <= last_c) ? def_lo : first_c;
		asc = (int16_t)fs_rd16(pay + 36);
		desc = (int16_t)fs_rd16(pay + 38);
	}
	free(pay);
	pay = NULL;

	/* QueryXExtents8 with range=1, num_ranges=0 (entire font) */
	memset(range_req, 0, sizeof(range_req));
	range_req[0] = FS_QueryXExtents8;
	range_req[1] = 1;
	fs_wr16(range_req + 2, 3);
	fs_wr32(range_req + 4, fid);
	fs_wr32(range_req + 8, 0);
	xc->seq++;
	if (fs_write_all(xc->fd, range_req, 12) != 0 ||
	    fs_read_reply(xc, hdr, &pay, &pay_len) != 0 || pay_len < 4u) {
		free(pay);
		if (hdr[0] == FS_Error) {
			fs_send_close_font(xc, fid);
		} else {
			fs_drop_conn(xc);
			*conn_dead = 1;
		}
		return NULL;
	}

	f = (XFontObj *)calloc(1, sizeof(XFontObj));
	if (!f) {
		free(pay);
		fs_send_close_font(xc, fid);
		return NULL;
	}
	snprintf(f->xlfd, sizeof(f->xlfd), "%s", name);
	f->first_char = first_c;
	f->last_char = last_c;
	f->default_char = def_c;
	f->ascent = asc;
	f->descent = desc;
	f->refcnt = 1;

	nextents = fs_rd32(pay + 0);
	{
		size_t avail = (pay_len - 4u) / 12u;
		count = (nextents < avail) ? nextents : (uint32_t)avail;
		if (first_c + count > XFONT_MAX_GLYPHS)
			count = XFONT_MAX_GLYPHS - first_c;
		if (count > 0)
			f->last_char = (uint16_t)(first_c + count - 1u);
		if (f->default_char > f->last_char)
			f->default_char = f->first_char;
	}
	for (i = 0; i < count; i++) {
		const uint8_t *e = pay + 4u + (size_t)i * 12u;
		XFontGlyph *g = &f->glyphs[first_c + i];
		int bw, bh;
		g->lbearing   = (int16_t)fs_rd16(e + 0);
		g->rbearing   = (int16_t)fs_rd16(e + 2);
		g->width      = (int16_t)fs_rd16(e + 4);
		g->ascent     = (int16_t)fs_rd16(e + 6);
		g->descent    = (int16_t)fs_rd16(e + 8);
		g->attributes = fs_rd16(e + 10);
		bw = (int)g->rbearing - (int)g->lbearing;
		bh = (int)g->ascent + (int)g->descent;
		g->bmp_w = (bw > 0 && bw <= 256) ? (uint16_t)bw : 0u;
		g->bmp_h = (bh > 0 && bh <= 256) ? (uint16_t)bh : 0u;
		g->stride = (uint16_t)((g->bmp_w + 7u) / 8u);
		if (g->stride == 0) g->stride = 1;
		if (g->width > f->max_width) f->max_width = g->width;
	}
	free(pay);
	pay = NULL;

	/* QueryXBitmaps8 with range=1, format=FS_CANONICAL_FORMAT, num_ranges=0 */
	memset(range_req, 0, sizeof(range_req));
	range_req[0] = FS_QueryXBitmaps8;
	range_req[1] = 1;
	fs_wr16(range_req + 2, 4);
	fs_wr32(range_req + 4, fid);
	fs_wr32(range_req + 8, FS_CANONICAL_FORMAT);
	fs_wr32(range_req + 12, 0);
	xc->seq++;
	if (fs_write_all(xc->fd, range_req, 16) != 0 ||
	    fs_read_reply(xc, hdr, &pay, &pay_len) != 0 || pay_len < 12u) {
		free(pay);
		xfont_free(f);
		if (hdr[0] == FS_Error) {
			fs_send_close_font(xc, fid);
		} else {
			fs_drop_conn(xc);
			*conn_dead = 1;
		}
		return NULL;
	}

	{
		uint32_t num_chars = fs_rd32(pay + 4);
		if (num_chars <= 65536u && pay_len >= 12u + (size_t)num_chars * 8u) {
			size_t bmp_base = 12u + (size_t)num_chars * 8u;
			size_t bmp_avail = pay_len - bmp_base;
			uint32_t limit = (count < num_chars) ? count : num_chars;
			for (i = 0; i < limit; i++) {
				const uint8_t *oe = pay + 12u + (size_t)i * 8u;
				uint32_t goff = fs_rd32(oe + 0);
				uint32_t glen = fs_rd32(oe + 4);
				XFontGlyph *g = &f->glyphs[first_c + i];
				uint16_t min_stride = (uint16_t)((g->bmp_w + 7u) / 8u);
				if (min_stride == 0u) min_stride = 1u;
				if (g->bmp_w > 0u && g->bmp_h > 0u &&
				    glen > 0u && glen <= bmp_avail && goff <= bmp_avail - glen &&
				    glen >= (size_t)g->bmp_h * (size_t)min_stride) {
					size_t row_bytes = glen / (size_t)g->bmp_h;
					size_t need;
					if ((glen % (size_t)g->bmp_h) == 0u &&
					    row_bytes >= (size_t)min_stride && row_bytes <= 64u)
						g->stride = (uint16_t)row_bytes;
					else
						g->stride = min_stride;
					need = (size_t)g->bmp_h * (size_t)g->stride;
					if (glen >= need) {
						g->bitmap = (uint8_t *)malloc(need);
						if (g->bitmap)
							memcpy(g->bitmap, pay + bmp_base + goff, need);
						else
							g->bmp_w = g->bmp_h = 0u;
					} else {
						g->bmp_w = g->bmp_h = 0u;
					}
				} else {
					g->bmp_w = 0u;
					g->bmp_h = 0u;
				}
			}
		}
	}
	free(pay);

	fs_send_close_font(xc, fid);
	return f;
}

static int rewrite_zero_xlfd_size(const char *in, char *out, size_t out_cap)
{
	const char *z = strstr(in, "-0-0-0-0-");
	size_t pre;
	if (!z)
		return 0;
	pre = (size_t)(z - in);
	if (pre + 14u + strlen(z + 9) >= out_cap)
		return 0;
	memcpy(out, in, pre);
	memcpy(out + pre, "-16-160-75-75-", 14);
	snprintf(out + pre + 14, out_cap - (pre + 14), "%s", z + 9);
	return 1;
}

XFontObj *xfs_open_font(const char *spec, const char *name)
{
	XfsConn *xc = fs_get_conn(spec);
	int conn_dead = 0;
	XFontObj *f;

	if (!xc || !name || !*name)
		return NULL;
	f = fs_open_font_once(xc, name, &conn_dead);
	if (f || conn_dead)
		return f;

	if (name[0] == '-') {
		int hyphens = 0;
		const char *p, *h2 = NULL, *h3 = NULL, *h4 = NULL;
		for (p = name; *p; p++) {
			if (*p == '-') {
				hyphens++;
				if (hyphens == 2) h2 = p;
				else if (hyphens == 3) h3 = p;
				else if (hyphens == 4) h4 = p;
			}
		}
		if (hyphens == 15 && h2 && h3 && h4) {
			const char *tail = h3 + 1;
			const char *sp;
			char alt[256], sized[256];
			size_t fprefix = (size_t)(h2 - name) + 1u;
			for (sp = h3 + 1; sp < h4; sp++) {
				if (*sp == ' ' && sp + 1 < h4)
					tail = sp + 1;
			}
			if (fprefix < 64u && (size_t)(h4 - tail) < 64u) {
				snprintf(alt, sizeof(alt), "%.*s*%.*s%s",
				    (int)fprefix, name, (int)(h4 - tail), tail, h4);
				if (rewrite_zero_xlfd_size(alt, sized, sizeof(sized))) {
					f = fs_open_font_once(xc, sized, &conn_dead);
				} else {
					f = fs_open_font_once(xc, alt, &conn_dead);
				}
				if (f) {
					snprintf(f->xlfd, sizeof(f->xlfd), "%s", name);
					return f;
				}
			}
		} else if (hyphens == 14) {
			char sized[256];
			if (rewrite_zero_xlfd_size(name, sized, sizeof(sized))) {
				f = fs_open_font_once(xc, sized, &conn_dead);
				if (f) {
					snprintf(f->xlfd, sizeof(f->xlfd), "%s", name);
					return f;
				}
			}
		}
	}
	return NULL;
}

void xfs_client_close_all(void)
{
	int i;
	fs_init_conns();
	for (i = 0; i < MAX_XFS_CONNS; i++)
		fs_drop_conn(&g_xfs_conns[i]);
}
