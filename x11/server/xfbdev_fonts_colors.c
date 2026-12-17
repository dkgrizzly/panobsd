/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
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
	uint16_t i;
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
	/* xQueryFontReply is 60 bytes (32B header + 28B trailing) + nCharInfos * 12 bytes */
	extra_bytes = 28u + nchars * 12u;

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
	fc_wr16(hdr + 46, 0);               /* nFontProps */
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
	for (i = 0; i < (uint16_t)nchars; i++) {
		const XFontGlyph *g = xfont_get_glyph(f, (uint16_t)(f->first_char + i));
		if (g) fill_xcharinfo(extra + 28u + (size_t)i * 12u, g);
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

void xfbdev_handle_list_fonts(int ci, const uint8_t *req, size_t len, int with_info)
{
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
			if (xfont_xlfd_match(pat, "fixed"))
				xfont_namelist_add(&lst, "-misc-fixed-medium-r-normal--16-160-75-75-c-80-iso8859-1");
			if (xfont_xlfd_match(pat, "-misc-fixed-medium-r-normal--16-160-75-75-c-80-iso8859-1"))
				xfont_namelist_add(&lst, "-misc-fixed-medium-r-normal--16-160-75-75-c-80-iso8859-1");
			if (xfont_xlfd_match(pat, "cursor"))
				xfont_namelist_add(&lst, "cursor");
		} else {
			xfont_dir_list(fp, pat, &lst, (int)max_names);
		}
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
			uint8_t irep[60];
			uint8_t *extra = (uint8_t *)calloc(1, 28u + npad);
			if (!extra) break;
			memset(irep, 0, sizeof(irep));
			irep[0] = 1;
			irep[1] = (uint8_t)(nl & 0xffu);
			fc_wr16(irep + 2, g_clients[ci].seq);
			fc_wr32(irep + 4, (uint32_t)((28u + npad) / 4u));
			fc_wr16(irep + 40, 32);
			fc_wr16(irep + 42, 126);
			fc_wr16(irep + 44, 32);
			irep[51] = 1;
			fc_wr16(irep + 52, 13);
			fc_wr16(irep + 54, 3);
			fc_wr32(irep + 56, (uint32_t)(lst.count - i - 1));
			memcpy(extra, irep + 32, 28);
			memcpy(extra + 28, lst.names[i], nl);
			xfbdev_send_pkt(ci, irep);
			if (g_clients[ci].active && xfbdev_write_all(g_clients[ci].fd, extra, 28u + npad) != 0)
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
	memset(rep, 0, sizeof(rep));
	rep[0] = 1;
	fc_wr16(rep + 2, g_clients[ci].seq);
	fc_wr32(rep + 8, xfbdev_argb_to_pixel(r, g, b, g_scr_bpp));
	fc_wr16(rep + 12, (uint16_t)r * 257u);
	fc_wr16(rep + 14, (uint16_t)g * 257u);
	fc_wr16(rep + 16, (uint16_t)b * 257u);
	fc_wr16(rep + 18, (uint16_t)r * 257u);
	fc_wr16(rep + 20, (uint16_t)g * 257u);
	fc_wr16(rep + 22, (uint16_t)b * 257u);
	xfbdev_send_pkt(ci, rep);
}

void xfbdev_handle_lookup_color(int ci, const uint8_t *req, size_t len)
{
	uint16_t nlen;
	char name[128];
	uint8_t r = 0, g = 0, b = 0;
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
	memset(rep, 0, sizeof(rep));
	rep[0] = 1;
	fc_wr16(rep + 2, g_clients[ci].seq);
	fc_wr16(rep + 8,  (uint16_t)r * 257u);
	fc_wr16(rep + 10, (uint16_t)g * 257u);
	fc_wr16(rep + 12, (uint16_t)b * 257u);
	fc_wr16(rep + 14, (uint16_t)r * 257u);
	fc_wr16(rep + 16, (uint16_t)g * 257u);
	fc_wr16(rep + 18, (uint16_t)b * 257u);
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
