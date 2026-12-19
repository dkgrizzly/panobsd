/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <X11/Xatom.h>
#include "xfbdev_internal.h"
#include "../fonts/xfs_proto.h"

#define MAX_FONT_PATH 16
#define MAX_OPEN_FONTS 64
#define MAX_CURSORS    64
#define MAX_X11_FONTS_LIST 256

typedef struct {
	int       active;
	Font      id;
	int       owner_cli;
	XFontObj *obj;
} SFont;

typedef struct {
	int      active;
	Cursor   id;
	int      owner_cli;
	uint16_t fg_r, fg_g, fg_b;
	uint16_t bg_r, bg_g, bg_b;
} SCursor;

static char      g_font_path[MAX_FONT_PATH][256];
static int       g_nfont_path = 0;
static SFont     g_fonts[MAX_OPEN_FONTS];
static XFontObj *g_default_fixed = NULL;
static SCursor   g_cursors[MAX_CURSORS];
uint32_t         g_cmap[256];
static uint8_t   g_cmap_rw[256];
static uint8_t   g_cmap_lut_val[32768];
static uint16_t  g_cmap_lut_gen[32768];
static uint16_t  g_cmap_gen = 1;

static void cmap_lut_invalidate(void)
{
	if (++g_cmap_gen == 0u) {
		memset(g_cmap_lut_gen, 0, sizeof(g_cmap_lut_gen));
		g_cmap_gen = 1u;
	}
}

static uint16_t fc_rd16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint32_t fc_rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void     fc_wr16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static void     fc_wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static size_t   fc_pad4(size_t n) { return (n + 3u) & ~3u; }

void xfbdev_fontpath_init(const char *initial_fp)
{
	const char *spec = (initial_fp && *initial_fp) ? initial_fp :
	    "/usr/X11R6/lib/X11/fonts/misc,built-ins";
	char tmp[1024];
	char *tok;

	g_nfont_path = 0;
	snprintf(tmp, sizeof(tmp), "%s", spec);
	tok = strtok(tmp, ",");
	while (tok && g_nfont_path < MAX_FONT_PATH) {
		while (*tok == ' ' || *tok == '\t') tok++;
		if (*tok)
			snprintf(g_font_path[g_nfont_path++], sizeof(g_font_path[0]), "%s", tok);
		tok = strtok(NULL, ",");
	}
	if (g_nfont_path == 0) {
		snprintf(g_font_path[0], sizeof(g_font_path[0]), "built-ins");
		g_nfont_path = 1;
	}
	if (!g_default_fixed)
		g_default_fixed = xfont_create_builtin_fixed(NULL);
}

static SFont *find_font_slot(Font fid)
{
	int i;
	for (i = 0; i < MAX_OPEN_FONTS; i++) {
		if (g_fonts[i].active && g_fonts[i].id == fid)
			return &g_fonts[i];
	}
	return NULL;
}

XFontObj *xfbdev_font_resolve(Font fid)
{
	SFont *sf = find_font_slot(fid);
	if (sf && sf->obj)
		return sf->obj;
	if (!g_default_fixed)
		g_default_fixed = xfont_create_builtin_fixed(NULL);
	return g_default_fixed;
}

static XFontObj *open_font_along_path(const char *name)
{
	int i;
	if (!name || !*name)
		return NULL;
	for (i = 0; i < g_nfont_path; i++) {
		const char *fp = g_font_path[i];
		if (strncmp(fp, "tcp/", 4) == 0) {
			XFontObj *f = xfs_open_font(fp, name);
			if (f) return f;
		} else if (strcmp(fp, "built-ins") == 0) {
			if (strcasecmp(name, "cursor") == 0 || xfont_xlfd_match("*cursor*", name))
				return xfont_create_builtin_cursor();
			if (strcasecmp(name, "fixed") == 0 || strcasecmp(name, "8x16") == 0 ||
			    xfont_xlfd_match("*fixed*", name) || strcmp(name, "*") == 0)
				return xfont_create_builtin_fixed(name);
		} else {
			XFontObj *f = xfont_dir_open(fp, name);
			if (f) return f;
		}
	}
	/* Fallback for core cursor/fixed requests */
	if (strcasecmp(name, "cursor") == 0)
		return xfont_create_builtin_cursor();
	if (strcasecmp(name, "fixed") == 0 || strcmp(name, "*") == 0)
		return xfont_create_builtin_fixed(name);
	return NULL;
}

void xfbdev_free_client_fonts_cursors(int ci)
{
	int i;
	for (i = 0; i < MAX_OPEN_FONTS; i++) {
		if (g_fonts[i].active && g_fonts[i].owner_cli == ci) {
			xfont_free(g_fonts[i].obj);
			g_fonts[i].obj = NULL;
			g_fonts[i].active = 0;
		}
	}
	for (i = 0; i < MAX_CURSORS; i++) {
		if (g_cursors[i].active && g_cursors[i].owner_cli == ci)
			g_cursors[i].active = 0;
	}
}

void xfbdev_reset_fonts_cursors(void)
{
	int i;
	for (i = 0; i < MAX_OPEN_FONTS; i++) {
		if (g_fonts[i].active) {
			xfont_free(g_fonts[i].obj);
			g_fonts[i].obj = NULL;
			g_fonts[i].active = 0;
		}
	}
	memset(g_cursors, 0, sizeof(g_cursors));
	xfs_client_close_all();
}

void xfbdev_shutdown_fonts_cursors(void)
{
	xfbdev_reset_fonts_cursors();
	xfont_free(g_default_fixed);
	g_default_fixed = NULL;
}

void xfbdev_handle_open_font(int ci, const uint8_t *req, size_t len)
{
	Font fid;
	uint16_t nlen;
	char name[256];
	XFontObj *obj;
	int i, slot = -1;

	if (len < 12u)
		return;
	fid = fc_rd32(req + 4);
	nlen = fc_rd16(req + 8);
	if (12u + nlen > len)
		return;
	if (nlen >= sizeof(name)) nlen = sizeof(name) - 1u;
	memcpy(name, req + 12, nlen);
	name[nlen] = '\0';

	obj = open_font_along_path(name);
	if (!obj && name[0] == '-') {
		const char *fb = "8x16";
		if (strstr(name, "-bold-"))
			fb = "9x15";
		else if (strstr(name, "--10-") || strstr(name, "--11-") ||
		    strstr(name, "--12-") || strstr(name, "--13-") ||
		    strstr(name, "-100-") || strstr(name, "-110-") || strstr(name, "-120-"))
			fb = "6x13";
		obj = open_font_along_path(fb);
		if (obj)
			snprintf(obj->xlfd, sizeof(obj->xlfd), "%s", name);
	}
	if (!obj)
		obj = xfont_create_builtin_fixed(name);

	for (i = 0; i < MAX_OPEN_FONTS; i++) {
		if (g_fonts[i].active && g_fonts[i].id == fid) {
			xfont_free(g_fonts[i].obj);
			g_fonts[i].obj = obj;
			return;
		}
		if (!g_fonts[i].active && slot < 0)
			slot = i;
	}
	if (slot >= 0) {
		g_fonts[slot].active = 1;
		g_fonts[slot].id = fid;
		g_fonts[slot].owner_cli = ci;
		g_fonts[slot].obj = obj;
	} else {
		xfont_free(obj);
	}
}

void xfbdev_handle_close_font(int ci, const uint8_t *req, size_t len)
{
	Font fid;
	int i;
	(void)ci;
	if (len < 8u)
		return;
	fid = fc_rd32(req + 4);
	for (i = 0; i < MAX_OPEN_FONTS; i++) {
		if (g_fonts[i].active && g_fonts[i].id == fid) {
			xfont_free(g_fonts[i].obj);
			g_fonts[i].obj = NULL;
			g_fonts[i].active = 0;
			return;
		}
	}
}

static void fill_xcharinfo(uint8_t *p, const XFontGlyph *g)
{
	fc_wr16(p + 0,  (uint16_t)g->lbearing);
	fc_wr16(p + 2,  (uint16_t)g->rbearing);
	fc_wr16(p + 4,  (uint16_t)g->width);
	fc_wr16(p + 6,  (uint16_t)g->ascent);
	fc_wr16(p + 8,  (uint16_t)g->descent);
	fc_wr16(p + 10, g->attributes);
}

void xfbdev_handle_query_font(int ci, const uint8_t *req, size_t len)
{
	XFontObj *f;
	uint8_t hdr[60];
	uint8_t *extra;
	size_t nchars, extra_bytes;
	uint16_t i, nprops = 0;
	Atom font_atom = None;
	XFontGlyph minb, maxb;

	if (len < 8u)
		return;
	f = xfbdev_font_resolve(fc_rd32(req + 4));
	memset(hdr, 0, sizeof(hdr));
	hdr[0] = 1;
	fc_wr16(hdr + 2, g_clients[ci].seq);

	if (!f) {
		xfbdev_send_pkt(ci, hdr);
		return;
	}
	nchars = (f->last_char >= f->first_char) ? (size_t)(f->last_char - f->first_char + 1) : 0u;
	if (f->xlfd[0] != '\0') {
		font_atom = xfbdev_intern_atom(f->xlfd, strlen(f->xlfd), 0);
		if (font_atom != None)
			nprops = 1u;
	}
	/* xQueryFontReply is 60 bytes (32B header + 28B trailing) + nFontProps * 8 + nCharInfos * 12 */
	extra_bytes = 28u + (size_t)nprops * 8u + nchars * 12u;

	minb.lbearing = 0; minb.rbearing = f->max_width; minb.width = f->max_width;
	minb.ascent = f->ascent; minb.descent = f->descent; minb.attributes = 0;
	maxb = minb;
	if (nchars > 0) {
		const XFontGlyph *g0 = xfont_get_glyph(f, f->first_char);
		if (g0) { minb = *g0; maxb = *g0; }
		for (i = f->first_char; i <= f->last_char; i++) {
			const XFontGlyph *g = xfont_get_glyph(f, i);
			if (!g) continue;
			if (g->lbearing < minb.lbearing) minb.lbearing = g->lbearing;
			if (g->rbearing < minb.rbearing) minb.rbearing = g->rbearing;
			if (g->width    < minb.width)    minb.width    = g->width;
			if (g->ascent   < minb.ascent)   minb.ascent   = g->ascent;
			if (g->descent  < minb.descent)  minb.descent  = g->descent;
			if (g->lbearing > maxb.lbearing) maxb.lbearing = g->lbearing;
			if (g->rbearing > maxb.rbearing) maxb.rbearing = g->rbearing;
			if (g->width    > maxb.width)    maxb.width    = g->width;
			if (g->ascent   > maxb.ascent)   maxb.ascent   = g->ascent;
			if (g->descent  > maxb.descent)  maxb.descent  = g->descent;
		}
	}

	fc_wr32(hdr + 4, (uint32_t)(extra_bytes / 4u));
	fill_xcharinfo(hdr + 8, &minb);
	fill_xcharinfo(hdr + 24, &maxb);
	/* Offsets 32..59 = trailing 28B of 60-byte X11R6 xQueryFontReply */
	fc_wr16(hdr + 40, f->first_char);   /* min_char_or_byte2 */
	fc_wr16(hdr + 42, f->last_char);    /* max_char_or_byte2 */
	fc_wr16(hdr + 44, f->default_char); /* default_char */
	fc_wr16(hdr + 46, nprops);          /* nFontProps */
	hdr[48] = 0;                        /* drawDirection = LeftToRight */
	hdr[49] = 0;                        /* minByte1 */
	hdr[50] = 0;                        /* maxByte1 */
	hdr[51] = 1;                        /* allCharsExist */
	fc_wr16(hdr + 52, (uint16_t)f->ascent);
	fc_wr16(hdr + 54, (uint16_t)f->descent);
	fc_wr32(hdr + 56, (uint32_t)nchars);

	extra = (uint8_t *)calloc(1, extra_bytes);
	if (!extra)
		return;
	memcpy(extra, hdr + 32, 28);
	if (nprops == 1u) {
		fc_wr32(extra + 28u, XA_FONT);
		fc_wr32(extra + 32u, font_atom);
	}
	for (i = 0; i < (uint16_t)nchars; i++) {
		const XFontGlyph *g = xfont_get_glyph(f, (uint16_t)(f->first_char + i));
		if (g) fill_xcharinfo(extra + 28u + (size_t)nprops * 8u + (size_t)i * 12u, g);
	}
	xfbdev_send_pkt(ci, hdr);
	if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, extra, extra_bytes) != 0)
		xfbdev_close_client(ci);
	free(extra);
}

void xfbdev_handle_query_text_extents(int ci, const uint8_t *req, size_t len)
{
	XFontObj *f;
	uint8_t rep[32];
	int odd_len, nchars, i;
	int32_t overall_w = 0, overall_lb = 0, overall_rb = 0;

	if (len < 8u)
		return;
	odd_len = req[1] ? 1 : 0;
	f = xfbdev_font_resolve(fc_rd32(req + 4));
	nchars = (int)((len - 8u) / 2u);
	if (odd_len && nchars > 0)
		nchars = nchars * 2 - 1;
	else
		nchars *= 2;
	/* Request carries 16-bit chars if caller counts 2B per char; support ASCII-packed CHAR2B */
	{
		const uint8_t *cp = req + 8;
		int cnt2 = (int)((len - 8u) / 2u);
		if (odd_len && cnt2 > 0) cnt2--;
		(void)nchars;
		for (i = 0; i < cnt2; i++) {
			uint16_t ch = ((uint16_t)cp[i * 2] << 8) | cp[i * 2 + 1];
			const XFontGlyph *g = xfont_get_glyph(f, ch ? ch : ' ');
			if (g) {
				if (i == 0) overall_lb = g->lbearing;
				overall_rb = overall_w + g->rbearing;
				overall_w += g->width;
			}
		}
	}

	memset(rep, 0, sizeof(rep));
	rep[0] = 1;
	fc_wr16(rep + 2, g_clients[ci].seq);
	fc_wr16(rep + 8, (uint16_t)(f ? f->ascent : 13));
	fc_wr16(rep + 10, (uint16_t)(f ? f->descent : 3));
	fc_wr16(rep + 12, (uint16_t)(f ? f->ascent : 13));
	fc_wr16(rep + 14, (uint16_t)(f ? f->descent : 3));
	fc_wr32(rep + 16, (uint32_t)overall_w);
	fc_wr32(rep + 20, (uint32_t)overall_lb);
	fc_wr32(rep + 24, (uint32_t)overall_rb);
	xfbdev_send_pkt(ci, rep);
}

static int synthesize_xlfd(const char *pat, char *out, size_t cap)
{
	static const char *const defs[14] = {
		"misc", "fixed", "medium", "r", "normal", "", "13",
		"120", "75", "75", "c", "60", "iso8859", "1"
	};
	char copy[256];
	const char *fields[14];
	char *p;
	int f = 0;

	if (!pat || pat[0] != '-' || !out || cap < 32u)
		return 0;
	snprintf(copy, sizeof(copy), "%s", pat + 1);
	p = copy;
	while (f < 14) {
		char *dash = strchr(p, '-');
		if (dash)
			*dash = '\0';
		if (p[0] == '\0' || strchr(p, '*') != NULL || strchr(p, '?') != NULL) {
			/* Strip wildcards if concrete prefix/suffix exists, else use default */
			if (p[0] != '\0' && strcmp(p, "*") != 0 && strchr(p, '?') == NULL) {
				char *s = p, *d = p;
				while (*s) {
					if (*s != '*') *d++ = *s;
					s++;
				}
				*d = '\0';
				fields[f] = (*p) ? p : defs[f];
			} else {
				fields[f] = (f == 5 && p[0] == '\0') ? "" : defs[f];
			}
		} else {
			fields[f] = p;
		}
		f++;
		if (!dash)
			break;
		p = dash + 1;
	}
	while (f < 14) {
		fields[f] = defs[f];
		f++;
	}
	snprintf(out, cap, "-%s-%s-%s-%s-%s-%s-%s-%s-%s-%s-%s-%s-%s-%s",
	    fields[0], fields[1], fields[2], fields[3], fields[4], fields[5], fields[6],
	    fields[7], fields[8], fields[9], fields[10], fields[11], fields[12], fields[13]);
	return xfont_xlfd_match(pat, out);
}

void xfbdev_handle_list_fonts(int ci, const uint8_t *req, size_t len, int with_info)
{
	static const char *const k_builtin_xlfds[] = {
		"-misc-fixed-medium-r-normal--13-120-75-75-c-60-iso8859-1",
		"-misc-fixed-medium-r-normal--13-120-75-75-c-60-iso10646-1",
		"-misc-fixed-medium-r-normal--16-160-75-75-c-80-iso8859-1",
		"-misc-fixed-medium-r-normal--16-160-75-75-c-80-iso10646-1",
		"-misc-fixed-bold-r-normal--15-140-75-75-c-90-iso8859-1",
		"-misc-fixed-bold-r-normal--15-140-75-75-c-90-iso10646-1",
		"-adobe-helvetica-medium-r-normal--12-120-75-75-p-67-iso8859-1",
		"-adobe-helvetica-medium-r-normal--12-120-75-75-p-67-iso10646-1",
		"-adobe-helvetica-bold-r-normal--12-120-75-75-p-70-iso8859-1",
		"-adobe-helvetica-bold-r-normal--12-120-75-75-p-70-iso10646-1",
		"cursor",
	};
	uint16_t max_names, plen;
	char pat[256];
	XFontNameList lst;
	uint8_t rep[32];
	int i;

	if (len < 8u)
		return;
	max_names = fc_rd16(req + 4);
	plen = fc_rd16(req + 6);
	if (max_names > MAX_X11_FONTS_LIST) max_names = MAX_X11_FONTS_LIST;
	if (8u + plen > len)
		return;
	if (plen >= sizeof(pat)) plen = sizeof(pat) - 1u;
	memcpy(pat, req + 8, plen);
	pat[plen] = '\0';

	xfont_namelist_init(&lst);
	for (i = 0; i < g_nfont_path && lst.count < (int)max_names; i++) {
		const char *fp = g_font_path[i];
		if (strncmp(fp, "tcp/", 4) == 0) {
			(void)xfs_list_fonts(fp, pat, (int)max_names, &lst);
		} else if (strcmp(fp, "built-ins") == 0) {
			int bi;
			if (xfont_xlfd_match(pat, "fixed"))
				xfont_namelist_add(&lst, "-misc-fixed-medium-r-normal--13-120-75-75-c-60-iso8859-1");
			for (bi = 0; bi < (int)(sizeof(k_builtin_xlfds) / sizeof(k_builtin_xlfds[0])) && lst.count < (int)max_names; bi++) {
				if (xfont_xlfd_match(pat, k_builtin_xlfds[bi]))
					xfont_namelist_add(&lst, k_builtin_xlfds[bi]);
			}
		} else {
			xfont_dir_list(fp, pat, &lst, (int)max_names);
		}
	}
	if (lst.count == 0 && max_names > 0 && pat[0] == '-') {
		char synth[256];
		if (synthesize_xlfd(pat, synth, sizeof(synth)))
			xfont_namelist_add(&lst, synth);
	}

	if (!with_info) {
		size_t slen = 0, pad, pos = 0;
		uint8_t *extra;
		for (i = 0; i < lst.count; i++) {
			size_t nl = strlen(lst.names[i]);
			if (nl > 255u) nl = 255u;
			slen += 1u + nl;
		}
		pad = fc_pad4(slen);
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		fc_wr16(rep + 2, g_clients[ci].seq);
		fc_wr32(rep + 4, (uint32_t)(pad / 4u));
		fc_wr16(rep + 8, (uint16_t)lst.count);
		xfbdev_send_pkt(ci, rep);
		if (pad > 0) {
			extra = (uint8_t *)calloc(1, pad);
			if (extra) {
				for (i = 0; i < lst.count; i++) {
					size_t nl = strlen(lst.names[i]);
					if (nl > 255u) nl = 255u;
					extra[pos++] = (uint8_t)nl;
					memcpy(extra + pos, lst.names[i], nl);
					pos += nl;
				}
				if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, extra, pad) != 0)
					xfbdev_close_client(ci);
				free(extra);
			}
		}
	} else {
		/* X_ListFontsWithInfo sends one reply per font followed by terminal reply with nameLength=0 */
		for (i = 0; i < lst.count; i++) {
			size_t nl = strlen(lst.names[i]);
			size_t npad = fc_pad4(nl);
			const char *xlfd;
			Atom font_atom;
			uint16_t nprops;
			size_t extra_sz;
			uint8_t irep[60];
			uint8_t *extra;

			if (lst.names[i][0] == '-')
				xlfd = lst.names[i];
			else if (strcmp(lst.names[i], "cursor") == 0)
				xlfd = "-adobe-cursor-medium-r-normal--16-160-75-75-p-160-sun-fontspecific";
			else if (strcmp(lst.names[i], "9x15") == 0 ||
			         strcmp(lst.names[i], "10x20") == 0 ||
			         strcmp(lst.names[i], "variable") == 0)
				xlfd = "-misc-fixed-bold-r-normal--15-140-75-75-c-90-iso8859-1";
			else if (strcmp(lst.names[i], "8x16") == 0 ||
			         strcmp(lst.names[i], "7x14") == 0)
				xlfd = "-misc-fixed-medium-r-normal--16-160-75-75-c-80-iso8859-1";
			else
				xlfd = "-misc-fixed-medium-r-normal--13-120-75-75-c-60-iso8859-1";

			font_atom = xfbdev_intern_atom(xlfd, strlen(xlfd), 0);
			nprops = (font_atom != None) ? 1u : 0u;
			extra_sz = 28u + (size_t)nprops * 8u + npad;
			extra = (uint8_t *)calloc(1, extra_sz);
			if (!extra) break;
			memset(irep, 0, sizeof(irep));
			irep[0] = 1;
			irep[1] = (uint8_t)(nl & 0xffu);
			fc_wr16(irep + 2, g_clients[ci].seq);
			fc_wr32(irep + 4, (uint32_t)(extra_sz / 4u));
			fc_wr16(irep + 40, 32);
			fc_wr16(irep + 42, 126);
			fc_wr16(irep + 44, 32);
			fc_wr16(irep + 46, nprops);
			irep[51] = 1;
			fc_wr16(irep + 52, 13);
			fc_wr16(irep + 54, 3);
			fc_wr32(irep + 56, (uint32_t)(lst.count - i - 1));
			memcpy(extra, irep + 32, 28);
			if (nprops == 1u) {
				fc_wr32(extra + 28, (uint32_t)XA_FONT);
				fc_wr32(extra + 32, (uint32_t)font_atom);
			}
			memcpy(extra + 28u + (size_t)nprops * 8u, lst.names[i], nl);
			xfbdev_send_pkt(ci, irep);
			if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, extra, extra_sz) != 0)
				xfbdev_close_client(ci);
			free(extra);
		}
		{
			uint8_t end_rep[60];
			memset(end_rep, 0, sizeof(end_rep));
			end_rep[0] = 1;
			fc_wr16(end_rep + 2, g_clients[ci].seq);
			fc_wr32(end_rep + 4, 7);
			xfbdev_send_pkt(ci, end_rep);
			if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, end_rep + 32, 28) != 0)
				xfbdev_close_client(ci);
		}
	}
	xfont_namelist_free(&lst);
}

void xfbdev_handle_set_font_path(int ci, const uint8_t *req, size_t len)
{
	uint16_t nfonts;
	size_t off = 8u;
	int i;
	(void)ci;
	if (len < 8u)
		return;
	nfonts = fc_rd16(req + 4);
	if (nfonts == 0) {
		xfbdev_fontpath_init(NULL);
		return;
	}
	g_nfont_path = 0;
	for (i = 0; i < (int)nfonts && off < len && g_nfont_path < MAX_FONT_PATH; i++) {
		uint8_t l = req[off++];
		size_t cp;
		if (off + l > len) break;
		cp = (l < sizeof(g_font_path[0]) - 1u) ? l : (sizeof(g_font_path[0]) - 1u);
		memcpy(g_font_path[g_nfont_path], req + off, cp);
		g_font_path[g_nfont_path][cp] = '\0';
		if (cp > 0)
			g_nfont_path++;
		off += l;
	}
	if (g_nfont_path == 0)
		xfbdev_fontpath_init(NULL);
}

void xfbdev_handle_get_font_path(int ci)
{
	uint8_t rep[32];
	size_t slen = 0, pad, pos = 0;
	uint8_t *extra;
	int i;

	for (i = 0; i < g_nfont_path; i++)
		slen += 1u + strlen(g_font_path[i]);
	pad = fc_pad4(slen);
	memset(rep, 0, sizeof(rep));
	rep[0] = 1;
	fc_wr16(rep + 2, g_clients[ci].seq);
	fc_wr32(rep + 4, (uint32_t)(pad / 4u));
	fc_wr16(rep + 8, (uint16_t)g_nfont_path);
	xfbdev_send_pkt(ci, rep);
	if (pad > 0) {
		extra = (uint8_t *)calloc(1, pad);
		if (extra) {
			for (i = 0; i < g_nfont_path; i++) {
				size_t nl = strlen(g_font_path[i]);
				if (nl > 255u) nl = 255u;
				extra[pos++] = (uint8_t)nl;
				memcpy(extra + pos, g_font_path[i], nl);
				pos += nl;
			}
			if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, extra, pad) != 0)
				xfbdev_close_client(ci);
			free(extra);
		}
	}
}

/* Standard X11 named color palette */
static int lookup_named_rgb8(const char *name, uint8_t *r, uint8_t *g, uint8_t *b)
{
	static const struct { const char *n; uint8_t r, g, b; } cols[] = {
		{ "black", 0, 0, 0 }, { "white", 255, 255, 255 },
		{ "red", 255, 0, 0 }, { "green", 0, 255, 0 }, { "blue", 0, 0, 255 },
		{ "yellow", 255, 255, 0 }, { "cyan", 0, 255, 255 }, { "magenta", 255, 0, 255 },
		{ "gray", 190, 190, 190 }, { "grey", 190, 190, 190 },
		{ "darkgray", 169, 169, 169 }, { "darkgrey", 169, 169, 169 },
		{ "lightgray", 211, 211, 211 }, { "lightgrey", 211, 211, 211 },
		{ "dimgray", 105, 105, 105 }, { "dimgrey", 105, 105, 105 },
		{ "gray50", 127, 127, 127 }, { "grey50", 127, 127, 127 },
		{ "gray75", 191, 191, 191 }, { "grey75", 191, 191, 191 },
		{ "gray25", 64, 64, 64 }, { "grey25", 64, 64, 64 },
		{ "navy", 0, 0, 128 }, { "darkblue", 0, 0, 139 }, { "lightblue", 173, 216, 230 },
		{ "skyblue", 135, 206, 235 }, { "steelblue", 70, 130, 180 },
		{ "midnightblue", 25, 25, 112 }, { "royalblue", 65, 105, 225 },
		{ "darkgreen", 0, 100, 0 }, { "lightgreen", 144, 238, 144 },
		{ "forestgreen", 34, 139, 34 }, { "olive", 128, 128, 0 },
		{ "darkred", 139, 0, 0 }, { "brown", 165, 42, 42 }, { "maroon", 128, 0, 0 },
		{ "orange", 255, 165, 0 }, { "pink", 255, 192, 203 }, { "purple", 160, 32, 240 },
		{ "violet", 238, 130, 238 }, { "gold", 255, 215, 0 }, { "wheat", 245, 222, 179 },
		{ "ivory", 255, 255, 240 }, { "linen", 250, 240, 230 }, { "snow", 255, 250, 250 },
		{ "slate", 112, 128, 144 }, { "slategray", 112, 128, 144 },
	};
	int i;
	if (!name || !*name)
		return 0;
	if (name[0] == '#') {
		unsigned v = 0;
		size_t nl = strlen(name + 1);
		if (nl == 6 && sscanf(name + 1, "%06x", &v) == 1) {
			*r = (uint8_t)((v >> 16) & 0xffu);
			*g = (uint8_t)((v >> 8) & 0xffu);
			*b = (uint8_t)(v & 0xffu);
			return 1;
		}
		if (nl == 12) {
			unsigned r16 = 0, g16 = 0, b16 = 0;
			if (sscanf(name + 1, "%04x%04x%04x", &r16, &g16, &b16) == 3) {
				*r = (uint8_t)(r16 >> 8);
				*g = (uint8_t)(g16 >> 8);
				*b = (uint8_t)(b16 >> 8);
				return 1;
			}
		}
		return 0;
	}
	if (strncmp(name, "rgb:", 4) == 0) {
		unsigned r8 = 0, g8 = 0, b8 = 0;
		if (sscanf(name + 4, "%x/%x/%x", &r8, &g8, &b8) == 3) {
			*r = (uint8_t)((r8 > 255) ? (r8 >> 8) : r8);
			*g = (uint8_t)((g8 > 255) ? (g8 >> 8) : g8);
			*b = (uint8_t)((b8 > 255) ? (b8 >> 8) : b8);
			return 1;
		}
	}
	for (i = 0; i < (int)(sizeof(cols) / sizeof(cols[0])); i++) {
		if (strcasecmp(name, cols[i].n) == 0) {
			*r = cols[i].r; *g = cols[i].g; *b = cols[i].b;
			return 1;
		}
	}
	return 0;
}

void xfbdev_cmap_init(void)
{
	static const uint32_t ansi16[16] = {
		0x00000000u, 0x00AA0000u, 0x0000AA00u, 0x00AA5500u,
		0x000000AAu, 0x00AA00AAu, 0x0000AAAAu, 0x00AAAAAAu,
		0x00555555u, 0x00FF5555u, 0x0055FF55u, 0x00FFFF55u,
		0x005555FFu, 0x00FF55FFu, 0x0055FFFFu, 0x00FFFFFFu,
	};
	static const uint8_t steps[6] = { 0u, 51u, 102u, 153u, 204u, 255u };
	uint32_t i, r, g, b;

	for (i = 0; i < 16u; i++)
		g_cmap[i] = ansi16[i];
	for (r = 0; r < 6u; r++) {
		for (g = 0; g < 6u; g++) {
			for (b = 0; b < 6u; b++) {
				uint32_t idx = 16u + r * 36u + g * 6u + b;
				g_cmap[idx] = ((uint32_t)steps[r] << 16) |
				    ((uint32_t)steps[g] << 8) | (uint32_t)steps[b];
			}
		}
	}
	for (i = 0; i < 24u; i++) {
		uint32_t v = (i == 23u) ? 255u : (8u + i * 10u);
		g_cmap[232u + i] = (v << 16) | (v << 8) | v;
	}
	memset(g_cmap_rw, 0, sizeof(g_cmap_rw));
	cmap_lut_invalidate();
	xfbdev_hw_set_palette(0u, 256u, g_cmap);
}

uint8_t xfbdev_cmap_nearest(uint8_t r, uint8_t g, uint8_t b)
{
	uint16_t key = (uint16_t)(((uint16_t)(r >> 3) << 10) |
	    ((uint16_t)(g >> 3) << 5) | (uint16_t)(b >> 3));
	uint32_t best_dist = 0x7FFFFFFFu;
	uint8_t best_idx = 0u;
	uint32_t i;

	if (g_cmap_lut_gen[key] == g_cmap_gen)
		return g_cmap_lut_val[key];

	for (i = 0; i < 256u; i++) {
		uint32_t c;
		int dr, dg, db;
		uint32_t d;
		if (g_cmap_rw[i])
			continue;
		c = g_cmap[i];
		dr = (int)r - (int)((c >> 16) & 0xFFu);
		dg = (int)g - (int)((c >> 8) & 0xFFu);
		db = (int)b - (int)(c & 0xFFu);
		d = (uint32_t)(dr * dr + dg * dg + db * db);
		if (d == 0u) {
			best_idx = (uint8_t)i;
			break;
		}
		if (d < best_dist) {
			best_dist = d;
			best_idx = (uint8_t)i;
		}
	}
	g_cmap_lut_val[key] = best_idx;
	g_cmap_lut_gen[key] = g_cmap_gen;
	return best_idx;
}

void xfbdev_handle_alloc_color(int ci, const uint8_t *req, size_t len)
{
	uint8_t rep[32];
	uint16_t r16, g16, b16;
	uint32_t px;
	if (len < 16u)
		return;
	r16 = fc_rd16(req + 8);
	g16 = fc_rd16(req + 10);
	b16 = fc_rd16(req + 12);
	px = xfbdev_argb_to_pixel((uint8_t)(r16 >> 8), (uint8_t)(g16 >> 8),
	    (uint8_t)(b16 >> 8), g_scr_bpp);

	if (g_scr_bpp == 8) {
		uint32_t c = g_cmap[px & 0xFFu];
		r16 = (uint16_t)(((c >> 16) & 0xFFu) * 257u);
		g16 = (uint16_t)(((c >> 8) & 0xFFu) * 257u);
		b16 = (uint16_t)((c & 0xFFu) * 257u);
	}

	memset(rep, 0, sizeof(rep));
	rep[0] = 1;
	fc_wr16(rep + 2, g_clients[ci].seq);
	fc_wr16(rep + 8, r16);
	fc_wr16(rep + 10, g16);
	fc_wr16(rep + 12, b16);
	fc_wr32(rep + 16, px);
	xfbdev_send_pkt(ci, rep);
}

void xfbdev_handle_alloc_named_color(int ci, const uint8_t *req, size_t len)
{
	uint16_t nlen;
	char name[128];
	uint8_t r = 0, g = 0, b = 0;
	uint8_t vr, vg, vb;
	uint32_t px;
	uint8_t rep[32];

	if (len < 12u)
		return;
	nlen = fc_rd16(req + 8);
	if (12u + nlen > len)
		return;
	if (nlen >= sizeof(name)) nlen = sizeof(name) - 1u;
	memcpy(name, req + 12, nlen);
	name[nlen] = '\0';

	(void)lookup_named_rgb8(name, &r, &g, &b);
	px = xfbdev_argb_to_pixel(r, g, b, g_scr_bpp);
	if (g_scr_bpp == 8) {
		uint32_t c = g_cmap[px & 0xFFu];
		vr = (uint8_t)((c >> 16) & 0xFFu);
		vg = (uint8_t)((c >> 8) & 0xFFu);
		vb = (uint8_t)(c & 0xFFu);
	} else {
		vr = r; vg = g; vb = b;
	}
	memset(rep, 0, sizeof(rep));
	rep[0] = 1;
	fc_wr16(rep + 2, g_clients[ci].seq);
	fc_wr32(rep + 8, px);
	fc_wr16(rep + 12, (uint16_t)r * 257u);
	fc_wr16(rep + 14, (uint16_t)g * 257u);
	fc_wr16(rep + 16, (uint16_t)b * 257u);
	fc_wr16(rep + 18, (uint16_t)vr * 257u);
	fc_wr16(rep + 20, (uint16_t)vg * 257u);
	fc_wr16(rep + 22, (uint16_t)vb * 257u);
	xfbdev_send_pkt(ci, rep);
}

void xfbdev_handle_alloc_color_cells(int ci, const uint8_t *req, size_t len)
{
	uint8_t rep[32];
	uint16_t ncolors, nplanes;
	uint32_t *extra;
	uint16_t got = 0, i;

	if (len < 12u)
		return;
	ncolors = fc_rd16(req + 8);
	nplanes = fc_rd16(req + 10);
	extra = ncolors ? (uint32_t *)calloc((size_t)ncolors, 4u) : NULL;
	if (extra && g_scr_bpp == 8) {
		/* Allocate from upper gray/cube entries first so ANSI 0..15 stay intact */
		for (i = 254u; i >= 16u && got < ncolors; i--) {
			if (!g_cmap_rw[i]) {
				g_cmap_rw[i] = 1u;
				extra[got++] = (uint32_t)i;
			}
		}
		if (got > 0)
			cmap_lut_invalidate();
	}
	memset(rep, 0, sizeof(rep));
	rep[0] = 1;
	fc_wr16(rep + 2, g_clients[ci].seq);
	fc_wr32(rep + 4, (uint32_t)got);
	fc_wr16(rep + 8, got);
	fc_wr16(rep + 10, 0u);
	(void)nplanes;
	xfbdev_send_pkt(ci, rep);
	if (got > 0 && extra) {
		if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, extra, (size_t)got * 4u) != 0)
			xfbdev_close_client(ci);
	}
	free(extra);
}

void xfbdev_handle_free_colors(int ci, const uint8_t *req, size_t len)
{
	int n, i;
	(void)ci;
	if (len < 12u || g_scr_bpp != 8)
		return;
	n = (int)((len - 12u) / 4u);
	for (i = 0; i < n; i++) {
		uint32_t px = fc_rd32(req + 12 + i * 4);
		if (px < 256u)
			g_cmap_rw[px] = 0u;
	}
	if (n > 0)
		cmap_lut_invalidate();
}

void xfbdev_handle_store_colors(int ci, const uint8_t *req, size_t len)
{
	int n, i;
	(void)ci;
	if (len < 8u || g_scr_bpp != 8)
		return;
	n = (int)((len - 8u) / 12u);
	for (i = 0; i < n; i++) {
		const uint8_t *it = req + 8 + i * 12;
		uint32_t px = fc_rd32(it + 0);
		uint8_t r8 = (uint8_t)(fc_rd16(it + 4) >> 8);
		uint8_t g8 = (uint8_t)(fc_rd16(it + 6) >> 8);
		uint8_t b8 = (uint8_t)(fc_rd16(it + 8) >> 8);
		uint8_t flags = it[10];
		if (px < 256u) {
			uint32_t cur = g_cmap[px];
			uint8_t cr = (flags & 1u) ? r8 : (uint8_t)((cur >> 16) & 0xFFu);
			uint8_t cg = (flags & 2u) ? g8 : (uint8_t)((cur >> 8) & 0xFFu);
			uint8_t cb = (flags & 4u) ? b8 : (uint8_t)(cur & 0xFFu);
			g_cmap[px] = ((uint32_t)cr << 16) | ((uint32_t)cg << 8) | (uint32_t)cb;
			xfbdev_hw_set_palette(px, 1u, &g_cmap[px]);
		}
	}
	if (n > 0)
		cmap_lut_invalidate();
}

void xfbdev_handle_store_named_color(int ci, const uint8_t *req, size_t len)
{
	uint32_t px;
	uint16_t nlen;
	char name[128];
	uint8_t r = 0, g = 0, b = 0;
	(void)ci;
	if (len < 16u || g_scr_bpp != 8)
		return;
	px = fc_rd32(req + 8);
	nlen = fc_rd16(req + 12);
	if (16u + nlen > len || px >= 256u)
		return;
	if (nlen >= sizeof(name)) nlen = sizeof(name) - 1u;
	memcpy(name, req + 16, nlen);
	name[nlen] = '\0';
	if (lookup_named_rgb8(name, &r, &g, &b)) {
		uint8_t flags = req[1];
		uint32_t cur = g_cmap[px];
		uint8_t cr = (flags & 1u) ? r : (uint8_t)((cur >> 16) & 0xFFu);
		uint8_t cg = (flags & 2u) ? g : (uint8_t)((cur >> 8) & 0xFFu);
		uint8_t cb = (flags & 4u) ? b : (uint8_t)(cur & 0xFFu);
		g_cmap[px] = ((uint32_t)cr << 16) | ((uint32_t)cg << 8) | (uint32_t)cb;
		cmap_lut_invalidate();
		xfbdev_hw_set_palette(px, 1u, &g_cmap[px]);
	}
}

void xfbdev_handle_lookup_color(int ci, const uint8_t *req, size_t len)
{
	uint16_t nlen;
	char name[128];
	uint8_t r = 0, g = 0, b = 0;
	uint8_t vr, vg, vb;
	uint8_t rep[32];

	if (len < 12u)
		return;
	nlen = fc_rd16(req + 8);
	if (12u + nlen > len)
		return;
	if (nlen >= sizeof(name)) nlen = sizeof(name) - 1u;
	memcpy(name, req + 12, nlen);
	name[nlen] = '\0';

	(void)lookup_named_rgb8(name, &r, &g, &b);
	if (g_scr_bpp == 8) {
		uint8_t idx = xfbdev_cmap_nearest(r, g, b);
		uint32_t c = g_cmap[idx];
		vr = (uint8_t)((c >> 16) & 0xFFu);
		vg = (uint8_t)((c >> 8) & 0xFFu);
		vb = (uint8_t)(c & 0xFFu);
	} else {
		vr = r; vg = g; vb = b;
	}
	memset(rep, 0, sizeof(rep));
	rep[0] = 1;
	fc_wr16(rep + 2, g_clients[ci].seq);
	fc_wr16(rep + 8,  (uint16_t)r * 257u);
	fc_wr16(rep + 10, (uint16_t)g * 257u);
	fc_wr16(rep + 12, (uint16_t)b * 257u);
	fc_wr16(rep + 14, (uint16_t)vr * 257u);
	fc_wr16(rep + 16, (uint16_t)vg * 257u);
	fc_wr16(rep + 18, (uint16_t)vb * 257u);
	xfbdev_send_pkt(ci, rep);
}

void xfbdev_handle_query_colors(int ci, const uint8_t *req, size_t len)
{
	int n, i;
	uint8_t rep[32];
	uint8_t *extra;
	if (len < 8u)
		return;
	n = (int)((len - 8u) / 4u);
	if (n > 256) n = 256;
	memset(rep, 0, sizeof(rep));
	rep[0] = 1;
	fc_wr16(rep + 2, g_clients[ci].seq);
	fc_wr32(rep + 4, (uint32_t)(n * 2));
	fc_wr16(rep + 8, (uint16_t)n);
	xfbdev_send_pkt(ci, rep);
	if (n > 0) {
		extra = (uint8_t *)calloc((size_t)n, 8u);
		if (extra) {
			for (i = 0; i < n; i++) {
				uint32_t px = fc_rd32(req + 8 + i * 4);
				uint8_t a = 0, r = 0, g = 0, b = 0;
				xfbdev_pixel_to_argb(px, g_scr_bpp, &a, &r, &g, &b);
				fc_wr16(extra + i * 8 + 0, (uint16_t)r * 257u);
				fc_wr16(extra + i * 8 + 2, (uint16_t)g * 257u);
				fc_wr16(extra + i * 8 + 4, (uint16_t)b * 257u);
			}
			if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, extra, (size_t)n * 8u) != 0)
				xfbdev_close_client(ci);
			free(extra);
		}
	}
}

void xfbdev_handle_create_cursor(int ci, const uint8_t *req, size_t len)
{
	int i;
	if (len < 32u) return;
	for (i = 0; i < MAX_CURSORS; i++) {
		if (!g_cursors[i].active) {
			g_cursors[i].active = 1;
			g_cursors[i].id = fc_rd32(req + 4);
			g_cursors[i].owner_cli = ci;
			g_cursors[i].fg_r = fc_rd16(req + 16);
			g_cursors[i].fg_g = fc_rd16(req + 18);
			g_cursors[i].fg_b = fc_rd16(req + 20);
			g_cursors[i].bg_r = fc_rd16(req + 22);
			g_cursors[i].bg_g = fc_rd16(req + 24);
			g_cursors[i].bg_b = fc_rd16(req + 26);
			return;
		}
	}
}

void xfbdev_handle_create_glyph_cursor(int ci, const uint8_t *req, size_t len)
{
	int i;
	if (len < 32u) return;
	for (i = 0; i < MAX_CURSORS; i++) {
		if (!g_cursors[i].active) {
			g_cursors[i].active = 1;
			g_cursors[i].id = fc_rd32(req + 4);
			g_cursors[i].owner_cli = ci;
			g_cursors[i].fg_r = fc_rd16(req + 20);
			g_cursors[i].fg_g = fc_rd16(req + 22);
			g_cursors[i].fg_b = fc_rd16(req + 24);
			g_cursors[i].bg_r = fc_rd16(req + 26);
			g_cursors[i].bg_g = fc_rd16(req + 28);
			g_cursors[i].bg_b = fc_rd16(req + 30);
			return;
		}
	}
}

void xfbdev_handle_free_cursor(int ci, const uint8_t *req, size_t len)
{
	Cursor cid;
	int i;
	(void)ci;
	if (len < 8u) return;
	cid = fc_rd32(req + 4);
	for (i = 0; i < MAX_CURSORS; i++) {
		if (g_cursors[i].active && g_cursors[i].id == cid) {
			g_cursors[i].active = 0;
			return;
		}
	}
}

void xfbdev_handle_recolor_cursor(int ci, const uint8_t *req, size_t len)
{
	Cursor cid;
	int i;
	(void)ci;
	if (len < 20u) return;
	cid = fc_rd32(req + 4);
	for (i = 0; i < MAX_CURSORS; i++) {
		if (g_cursors[i].active && g_cursors[i].id == cid) {
			g_cursors[i].fg_r = fc_rd16(req + 8);
			g_cursors[i].fg_g = fc_rd16(req + 10);
			g_cursors[i].fg_b = fc_rd16(req + 12);
			g_cursors[i].bg_r = fc_rd16(req + 14);
			g_cursors[i].bg_g = fc_rd16(req + 16);
			g_cursors[i].bg_b = fc_rd16(req + 18);
			return;
		}
	}
}
