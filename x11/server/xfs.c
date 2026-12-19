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
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "../common/xfont.h"
#include "../fonts/xfs_proto.h"

#define XFS_MAX_CLIENTS 16
#define XFS_MAX_FONTS   64
#define XFS_MAX_DIRS    8
#define XFS_MAX_REQ     (512u * 1024u)

typedef struct {
	int       active;
	uint32_t  fid;
	int       cli;
	XFontObj *obj;
} XfsFontHandle;

typedef struct {
	int      active;
	int      fd;
	int      setup_done;
	uint16_t seq;
	uint8_t *rxbuf;
	size_t   rxlen;
	size_t   rxcap;
} XfsClient;

static volatile sig_atomic_t g_xfs_running = 1;
static int g_port = FS_DEFAULT_PORT;
static char g_cfg_path[256] = "/etc/X11/fs/config";
static char g_catalogues[XFS_MAX_DIRS][256];
static int  g_ncat = 0;

static XfsClient     g_clients[XFS_MAX_CLIENTS];
static XfsFontHandle g_fonts[XFS_MAX_FONTS];

static void sig_handler(int sig) { (void)sig; g_xfs_running = 0; }

static uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static int write_all(int fd, const void *buf, size_t n)
{
	const uint8_t *p = (const uint8_t *)buf;
	size_t off = 0;
	while (off < n) {
		ssize_t w = write(fd, p + off, n - off);
		if (w < 0) {
			if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
				usleep(1000);
				continue;
			}
			return -1;
		}
		off += (size_t)w;
	}
	return 0;
}

static void close_xfs_client(int ci)
{
	int i;
	XfsClient *c = &g_clients[ci];
	if (!c->active)
		return;
	c->active = 0;
	if (c->fd >= 0) {
		close(c->fd);
		c->fd = -1;
	}
	free(c->rxbuf);
	c->rxbuf = NULL;
	c->rxlen = c->rxcap = 0;
	for (i = 0; i < XFS_MAX_FONTS; i++) {
		if (g_fonts[i].active && g_fonts[i].cli == ci) {
			xfont_free(g_fonts[i].obj);
			g_fonts[i].obj = NULL;
			g_fonts[i].active = 0;
		}
	}
}

static void send_fs_error(int ci, uint16_t seq, uint8_t err_code)
{
	uint8_t err[16];
	memset(err, 0, sizeof(err));
	err[0] = FS_Error;
	err[1] = err_code;
	wr16(err + 2, seq);
	wr32(err + 4, 4);
	(void)write_all(g_clients[ci].fd, err, sizeof(err));
}

static XFontObj *open_catalogue_font(const char *name)
{
	int i;
	for (i = 0; i < g_ncat; i++) {
		XFontObj *f = xfont_dir_open(g_catalogues[i], name);
		if (f)
			return f;
	}
	if (strcasecmp(name, "cursor") == 0 || xfont_xlfd_match("*cursor*", name))
		return xfont_create_builtin_cursor();
	if (strcasecmp(name, "fixed") == 0 || xfont_xlfd_match("*fixed*", name))
		return xfont_create_builtin_fixed(name);
	return NULL;
}

static XfsFontHandle *find_font_handle(int ci, uint32_t fid)
{
	int i;
	for (i = 0; i < XFS_MAX_FONTS; i++) {
		if (g_fonts[i].active && g_fonts[i].cli == ci && g_fonts[i].fid == fid)
			return &g_fonts[i];
	}
	return NULL;
}

static void handle_fs_req(int ci, const uint8_t *req, size_t len)
{
	XfsClient *c = &g_clients[ci];
	uint8_t op = req[0];
	uint8_t hdr[8];
	c->seq++;
	memset(hdr, 0, sizeof(hdr));
	hdr[0] = FS_Reply;
	wr16(hdr + 2, c->seq);

	switch (op) {
	case FS_Noop:
	case FS_SetResolution:
		break;

	case FS_ListExtensions:
	case FS_GetCatalogues: {
		wr32(hdr + 4, 2);
		(void)write_all(c->fd, hdr, 8);
		break;
	}

	case FS_ListCatalogues: {
		uint8_t pay[8];
		memset(pay, 0, sizeof(pay));
		wr32(hdr + 4, 4);
		(void)write_all(c->fd, hdr, 8);
		(void)write_all(c->fd, pay, sizeof(pay));
		break;
	}

	case FS_ListFonts: {
		uint32_t max_names = (len >= 8) ? rd32(req + 4) : 256u;
		uint16_t plen = (len >= 10) ? rd16(req + 8) : 0u;
		char pat[256];
		XFontNameList lst;
		size_t slen = 0, pad_len;
		uint8_t *extra;
		int i;

		if (max_names > 512u) max_names = 512u;
		if (12u + plen > len) { send_fs_error(ci, c->seq, 1); break; }
		if (plen >= sizeof(pat)) plen = sizeof(pat) - 1u;
		memcpy(pat, req + 12, plen);
		pat[plen] = '\0';

		xfont_namelist_init(&lst);
		for (i = 0; i < g_ncat; i++)
			xfont_dir_list(g_catalogues[i], pat, &lst, (int)max_names);
		if (xfont_xlfd_match(pat, "fixed") && lst.count < (int)max_names)
			xfont_namelist_add(&lst, "-misc-fixed-medium-r-normal--16-160-75-75-c-80-iso8859-1");
		if (xfont_xlfd_match(pat, "cursor") && lst.count < (int)max_names)
			xfont_namelist_add(&lst, "cursor");

		for (i = 0; i < lst.count; i++) {
			size_t nl = strlen(lst.names[i]);
			if (nl > 255u) nl = 255u;
			slen += 1u + nl;
		}
		pad_len = (slen + 3u) & ~3u;
		extra = (uint8_t *)calloc(1, 8u + pad_len);
		if (extra) {
			size_t pos = 8u;
			wr32(extra + 0, 0); /* following */
			wr32(extra + 4, (uint32_t)lst.count);
			for (i = 0; i < lst.count; i++) {
				size_t nl = strlen(lst.names[i]);
				if (nl > 255u) nl = 255u;
				extra[pos++] = (uint8_t)nl;
				memcpy(extra + pos, lst.names[i], nl);
				pos += nl;
			}
			wr32(hdr + 4, (uint32_t)(4u + pad_len / 4u));
			(void)write_all(c->fd, hdr, 8);
			(void)write_all(c->fd, extra, 8u + pad_len);
			free(extra);
		}
		xfont_namelist_free(&lst);
		break;
	}

	case FS_OpenBitmapFont: {
		uint32_t fid = (len >= 8) ? rd32(req + 4) : 0u;
		uint8_t nlen = (len >= 17u) ? req[16] : 0u;
		char name[256];
		XFontObj *f;
		int slot = -1, i;
		uint8_t rep_pay[8];

		if (len < 17u || 17u + (size_t)nlen > len || nlen == 0) {
			send_fs_error(ci, c->seq, 6);
			break;
		}
		memcpy(name, req + 17, nlen);
		name[nlen] = '\0';

		for (i = 0; i < XFS_MAX_FONTS; i++) {
			if (!g_fonts[i].active) { slot = i; break; }
		}
		if (slot < 0) { send_fs_error(ci, c->seq, 4); break; }
		f = open_catalogue_font(name);
		if (!f) { send_fs_error(ci, c->seq, 7); break; }

		g_fonts[slot].active = 1;
		g_fonts[slot].cli = ci;
		g_fonts[slot].fid = fid;
		g_fonts[slot].obj = f;

		memset(rep_pay, 0, sizeof(rep_pay));
		rep_pay[4] = 1; /* cachable */
		wr32(hdr + 4, 4); /* 2 + 2 dwords */
		(void)write_all(c->fd, hdr, 8);
		(void)write_all(c->fd, rep_pay, sizeof(rep_pay));
		break;
	}

	case FS_QueryXInfo: {
		uint32_t fid = (len >= 8) ? rd32(req + 4) : 0u;
		XfsFontHandle *fh = find_font_handle(ci, fid);
		uint8_t xinfo[40];
		if (!fh || !fh->obj) { send_fs_error(ci, c->seq, 8); break; }
		memset(xinfo, 0, sizeof(xinfo));
		xinfo[5] = (uint8_t)fh->obj->first_char;
		xinfo[7] = (uint8_t)fh->obj->last_char;
		xinfo[10] = 0;
		xinfo[11] = (uint8_t)fh->obj->default_char;
		wr16(xinfo + 36, (uint16_t)fh->obj->ascent);
		wr16(xinfo + 38, (uint16_t)fh->obj->descent);
		wr32(hdr + 4, 2u + sizeof(xinfo) / 4u);
		(void)write_all(c->fd, hdr, 8);
		(void)write_all(c->fd, xinfo, sizeof(xinfo));
		break;
	}

	case FS_QueryXExtents8: {
		uint32_t fid = (len >= 8) ? rd32(req + 4) : 0u;
		XfsFontHandle *fh = find_font_handle(ci, fid);
		uint32_t num_ranges = (len >= 12u) ? rd32(req + 8) : 0u;
		uint16_t c0, c1;
		int n, i;
		size_t pay_len;
		uint8_t *pay;
		if (!fh || !fh->obj || len < 12u) { send_fs_error(ci, c->seq, 8); break; }
		if (req[1] && num_ranges >= 2u && len >= 14u && req[12] <= req[13]) {
			c0 = req[12];
			c1 = req[13];
		} else {
			c0 = fh->obj->first_char;
			c1 = fh->obj->last_char;
		}
		if (c1 >= XFONT_MAX_GLYPHS) c1 = XFONT_MAX_GLYPHS - 1;
		n = (c1 >= c0) ? (c1 - c0 + 1) : 0;
		pay_len = 4u + (size_t)n * 12u;
		pay = (uint8_t *)calloc(1, pay_len);
		if (!pay) break;
		wr32(pay, (uint32_t)n);
		for (i = 0; i < n; i++) {
			const XFontGlyph *g = xfont_get_glyph(fh->obj, (uint16_t)(c0 + i));
			uint8_t *e = pay + 4u + (size_t)i * 12u;
			if (g) {
				wr16(e + 0, (uint16_t)g->lbearing);
				wr16(e + 2, (uint16_t)g->rbearing);
				wr16(e + 4, (uint16_t)g->width);
				wr16(e + 6, (uint16_t)g->ascent);
				wr16(e + 8, (uint16_t)g->descent);
				wr16(e + 10, g->attributes);
			}
		}
		wr32(hdr + 4, (uint32_t)(2u + pay_len / 4u));
		(void)write_all(c->fd, hdr, 8);
		(void)write_all(c->fd, pay, pay_len);
		free(pay);
		break;
	}

	case FS_QueryXBitmaps8: {
		uint32_t fid = (len >= 8) ? rd32(req + 4) : 0u;
		XfsFontHandle *fh = find_font_handle(ci, fid);
		uint32_t num_ranges = (len >= 16u) ? rd32(req + 12) : 0u;
		uint16_t c0, c1;
		int n, i;
		size_t total_bmp = 0, pay_len, cur_off = 0;
		uint8_t *pay;
		if (!fh || !fh->obj || len < 16u) { send_fs_error(ci, c->seq, 8); break; }
		if (req[1] && num_ranges >= 2u && len >= 18u && req[16] <= req[17]) {
			c0 = req[16];
			c1 = req[17];
		} else {
			c0 = fh->obj->first_char;
			c1 = fh->obj->last_char;
		}
		if (c1 >= XFONT_MAX_GLYPHS) c1 = XFONT_MAX_GLYPHS - 1;
		n = (c1 >= c0) ? (c1 - c0 + 1) : 0;
		for (i = 0; i < n; i++) {
			const XFontGlyph *g = xfont_get_glyph(fh->obj, (uint16_t)(c0 + i));
			if (g && g->bitmap)
				total_bmp += (size_t)g->bmp_h * (size_t)g->stride;
		}
		pay_len = (12u + (size_t)n * 8u + total_bmp + 3u) & ~3u;
		pay = (uint8_t *)calloc(1, pay_len);
		if (!pay) break;
		wr32(pay + 0, 0); /* replies_hint */
		wr32(pay + 4, (uint32_t)n); /* num_chars */
		wr32(pay + 8, (uint32_t)total_bmp); /* nbytes */
		for (i = 0; i < n; i++) {
			const XFontGlyph *g = xfont_get_glyph(fh->obj, (uint16_t)(c0 + i));
			uint8_t *oe = pay + 12u + (size_t)i * 8u;
			size_t glen = (g && g->bitmap) ? ((size_t)g->bmp_h * (size_t)g->stride) : 0u;
			wr32(oe + 0, (uint32_t)cur_off);
			wr32(oe + 4, (uint32_t)glen);
			if (glen > 0) {
				memcpy(pay + 12u + (size_t)n * 8u + cur_off, g->bitmap, glen);
				cur_off += glen;
			}
		}
		wr32(hdr + 4, (uint32_t)(2u + pay_len / 4u));
		(void)write_all(c->fd, hdr, 8);
		(void)write_all(c->fd, pay, pay_len);
		free(pay);
		break;
	}

	case FS_CloseFont: {
		uint32_t fid = (len >= 8) ? rd32(req + 4) : 0u;
		XfsFontHandle *fh = find_font_handle(ci, fid);
		if (fh) {
			xfont_free(fh->obj);
			fh->obj = NULL;
			fh->active = 0;
		}
		break;
	}

	default:
		send_fs_error(ci, c->seq, 0);
		break;
	}
}

static void process_xfs_rx(int ci)
{
	XfsClient *c = &g_clients[ci];
	uint8_t tmp[4096];
	ssize_t n = read(c->fd, tmp, sizeof(tmp));
	if (n <= 0) {
		if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
			return;
		close_xfs_client(ci);
		return;
	}
	if (c->rxlen + (size_t)n > c->rxcap) {
		size_t ncap = (c->rxlen + (size_t)n) * 2u + 4096u;
		uint8_t *nb = (uint8_t *)realloc(c->rxbuf, ncap);
		if (!nb) { close_xfs_client(ci); return; }
		c->rxbuf = nb;
		c->rxcap = ncap;
	}
	memcpy(c->rxbuf + c->rxlen, tmp, (size_t)n);
	c->rxlen += (size_t)n;

	while (c->active) {
		if (!c->setup_done) {
			uint16_t auth_bytes;
			size_t total;
			uint8_t spref[12];
			uint8_t acc[20];
			if (c->rxlen < 8u)
				break;
			auth_bytes = rd16(c->rxbuf + 6);
			total = 8u + (size_t)auth_bytes;
			if (c->rxlen < total)
				break;
			memmove(c->rxbuf, c->rxbuf + total, c->rxlen - total);
			c->rxlen -= total;
			c->setup_done = 1;
			memset(spref, 0, sizeof(spref));
			wr16(spref + 2, FS_MAJOR_VERSION);
			wr16(spref + 4, FS_MINOR_VERSION);
			memset(acc, 0, sizeof(acc));
			wr32(acc + 0, 5); /* 20 bytes */
			wr16(acc + 4, 8192);
			wr16(acc + 6, 7);
			wr32(acc + 8, 1);
			memcpy(acc + 12, "PanoBSD", 7);
			if (write_all(c->fd, spref, sizeof(spref)) != 0 ||
			    write_all(c->fd, acc, sizeof(acc)) != 0)
				close_xfs_client(ci);
		} else {
			uint16_t words;
			size_t bytes;
			if (c->rxlen < 4u)
				break;
			words = rd16(c->rxbuf + 2);
			bytes = (size_t)words * 4u;
			if (bytes < 4u || bytes > XFS_MAX_REQ) {
				close_xfs_client(ci);
				break;
			}
			if (c->rxlen < bytes)
				break;
			handle_fs_req(ci, c->rxbuf, bytes);
			if (!c->active)
				break;
			memmove(c->rxbuf, c->rxbuf + bytes, c->rxlen - bytes);
			c->rxlen -= bytes;
		}
	}
}

static void load_fs_config(const char *path, int port_overridden)
{
	FILE *fp = fopen(path, "r");
	char line[512];
	if (!fp) {
		snprintf(g_catalogues[0], sizeof(g_catalogues[0]), "/usr/X11R6/lib/X11/fonts/misc");
		g_ncat = 1;
		return;
	}
	while (fgets(line, sizeof(line), fp)) {
		char *eq = strchr(line, '=');
		char *val, *tok;
		if (!eq || line[0] == '#')
			continue;
		*eq = '\0';
		val = eq + 1;
		while (*val == ' ' || *val == '\t') val++;
		{
			size_t l = strlen(val);
			while (l > 0 && (val[l - 1] == '\n' || val[l - 1] == '\r' || val[l - 1] == ' '))
				val[--l] = '\0';
		}
		if (strstr(line, "port") && !port_overridden) {
			int p = atoi(val);
			if (p > 0) g_port = p;
		} else if (strstr(line, "catalogue")) {
			tok = strtok(val, ",");
			while (tok && g_ncat < XFS_MAX_DIRS) {
				while (*tok == ' ' || *tok == '\t') tok++;
				if (*tok)
					snprintf(g_catalogues[g_ncat++], sizeof(g_catalogues[0]), "%s", tok);
				tok = strtok(NULL, ",");
			}
		}
	}
	fclose(fp);
	if (g_ncat == 0) {
		snprintf(g_catalogues[0], sizeof(g_catalogues[0]), "/usr/X11R6/lib/X11/fonts/misc");
		g_ncat = 1;
	}
}

int main(int argc, char **argv)
{
	int port_override = 0, i;
	int lfd, one = 1;
	struct sockaddr_in sin;

	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-port") == 0 && i + 1 < argc) {
			g_port = atoi(argv[++i]);
			port_override = 1;
		} else if (strcmp(argv[i], "-config") == 0 && i + 1 < argc) {
			snprintf(g_cfg_path, sizeof(g_cfg_path), "%s", argv[++i]);
		}
	}
	load_fs_config(g_cfg_path, port_override);

	signal(SIGPIPE, SIG_IGN);
	signal(SIGINT, sig_handler);
	signal(SIGTERM, sig_handler);

	lfd = socket(AF_INET, SOCK_STREAM, 0);
	if (lfd < 0) {
		perror("xfs: socket");
		return 1;
	}
	setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_port = htons((uint16_t)g_port);
	sin.sin_addr.s_addr = INADDR_ANY;
	if (bind(lfd, (struct sockaddr *)&sin, sizeof(sin)) < 0 || listen(lfd, 8) < 0) {
		perror("xfs: bind/listen");
		close(lfd);
		return 1;
	}
	fcntl(lfd, F_SETFL, O_NONBLOCK);

	while (g_xfs_running) {
		fd_set rfds;
		struct timeval tv;
		int maxfd = lfd;
		FD_ZERO(&rfds);
		FD_SET(lfd, &rfds);
		for (i = 0; i < XFS_MAX_CLIENTS; i++) {
			if (g_clients[i].active && g_clients[i].fd >= 0) {
				FD_SET(g_clients[i].fd, &rfds);
				if (g_clients[i].fd > maxfd) maxfd = g_clients[i].fd;
			}
		}
		tv.tv_sec = 0;
		tv.tv_usec = 200000;
		if (select(maxfd + 1, &rfds, NULL, NULL, &tv) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (FD_ISSET(lfd, &rfds)) {
			int cfd = accept(lfd, NULL, NULL);
			if (cfd >= 0) {
				fcntl(cfd, F_SETFL, O_NONBLOCK);
				for (i = 0; i < XFS_MAX_CLIENTS; i++) {
					if (!g_clients[i].active) {
						memset(&g_clients[i], 0, sizeof(g_clients[i]));
						g_clients[i].active = 1;
						g_clients[i].fd = cfd;
						cfd = -1;
						break;
					}
				}
				if (cfd >= 0) close(cfd);
			}
		}
		for (i = 0; i < XFS_MAX_CLIENTS; i++) {
			if (g_clients[i].active && g_clients[i].fd >= 0 &&
			    FD_ISSET(g_clients[i].fd, &rfds))
				process_xfs_rx(i);
		}
	}

	for (i = 0; i < XFS_MAX_CLIENTS; i++)
		close_xfs_client(i);
	close(lfd);
	return 0;
}
