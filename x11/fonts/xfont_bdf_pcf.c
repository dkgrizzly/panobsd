/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../common/xfont.h"
#include "../common/font8x16.h"

static int ci_eq(char a, char b)
{
	return tolower((unsigned char)a) == tolower((unsigned char)b);
}

int xfont_xlfd_match(const char *pat, const char *str)
{
	if (!pat || !str)
		return 0;
	while (*pat) {
		if (*pat == '*') {
			while (*pat == '*')
				pat++;
			if (!*pat)
				return 1;
			while (*str) {
				if (xfont_xlfd_match(pat, str))
					return 1;
				str++;
			}
			return 0;
		} else if (*pat == '?') {
			if (!*str)
				return 0;
			pat++;
			str++;
		} else {
			if (!*str || !ci_eq(*pat, *str))
				return 0;
			pat++;
			str++;
		}
	}
	return *str == '\0';
}

void xfont_namelist_init(XFontNameList *lst)
{
	memset(lst, 0, sizeof(*lst));
}

void xfont_namelist_free(XFontNameList *lst)
{
	int i;
	if (!lst)
		return;
	for (i = 0; i < lst->count; i++)
		free(lst->names[i]);
	free(lst->names);
	lst->names = NULL;
	lst->count = lst->cap = 0;
}

int xfont_namelist_add(XFontNameList *lst, const char *name)
{
	int i;
	char *dup;
	if (!lst || !name || !*name)
		return -1;
	for (i = 0; i < lst->count; i++) {
		if (strcasecmp(lst->names[i], name) == 0)
			return 0;
	}
	if (lst->count >= lst->cap) {
		int ncap = lst->cap ? lst->cap * 2 : 32;
		char **nn = (char **)realloc(lst->names, (size_t)ncap * sizeof(char *));
		if (!nn)
			return -1;
		lst->names = nn;
		lst->cap = ncap;
	}
	dup = strdup(name);
	if (!dup)
		return -1;
	lst->names[lst->count++] = dup;
	return 0;
}

void xfont_free(XFontObj *f)
{
	int i;
	if (!f)
		return;
	if (--f->refcnt > 0)
		return;
	for (i = 0; i < XFONT_MAX_GLYPHS; i++)
		free(f->glyphs[i].bitmap);
	free(f);
}

const XFontGlyph *xfont_get_glyph(const XFontObj *f, uint16_t ch)
{
	const XFontGlyph *g;
	if (!f)
		return NULL;
	if (ch < XFONT_MAX_GLYPHS && (f->glyphs[ch].bitmap || f->glyphs[ch].width > 0))
		return &f->glyphs[ch];
	if (f->default_char < XFONT_MAX_GLYPHS) {
		g = &f->glyphs[f->default_char];
		if (g->bitmap || g->width > 0)
			return g;
	}
	return (ch < XFONT_MAX_GLYPHS) ? &f->glyphs[' '] : &f->glyphs[0];
}

XFontObj *xfont_create_builtin_fixed(const char *xlfd_opt)
{
	XFontObj *f = (XFontObj *)calloc(1, sizeof(XFontObj));
	int c;
	if (!f)
		return NULL;
	snprintf(f->xlfd, sizeof(f->xlfd), "%s",
	    (xlfd_opt && *xlfd_opt) ? xlfd_opt : "-misc-fixed-medium-r-normal--16-160-75-75-c-80-iso8859-1");
	f->first_char = 32;
	f->last_char = 126;
	f->default_char = 32;
	f->ascent = FONT_ASCENT;
	f->descent = FONT_DESCENT;
	f->max_width = FONT_W;
	f->refcnt = 1;
	f->is_builtin = 1;

	for (c = 0; c < XFONT_MAX_GLYPHS; c++) {
		XFontGlyph *g = &f->glyphs[c];
		int gc = (c >= 32 && c <= 126) ? (c - 32) : 0;
		int row;
		g->lbearing = 0;
		g->rbearing = FONT_W;
		g->width = FONT_W;
		g->ascent = FONT_ASCENT;
		g->descent = FONT_DESCENT;
		g->bmp_w = FONT_W;
		g->bmp_h = FONT_H;
		g->stride = 1;
		g->bitmap = (uint8_t *)malloc(FONT_H);
		if (!g->bitmap) {
			xfont_free(f);
			return NULL;
		}
		for (row = 0; row < FONT_H; row++)
			g->bitmap[row] = x11_font8x8[gc][row >> 1];
	}
	return f;
}

XFontObj *xfont_create_builtin_cursor(void)
{
	/* Standard X11 cursor font provides glyph+mask pairs (e.g. left_ptr=68/69) */
	static const uint16_t left_ptr[16] = {
		0x8000,0xc000,0xe000,0xf000,0xf800,0xfc00,0xfe00,0xff00,
		0xfc00,0xd800,0x9800,0x0c00,0x0c00,0x0600,0x0600,0x0000
	};
	static const uint16_t left_ptr_m[16] = {
		0xc000,0xe000,0xf000,0xf800,0xfc00,0xfe00,0xff00,0xff80,
		0xffc0,0xfe00,0xfc00,0xde00,0x1e00,0x0f00,0x0f00,0x0600
	};
	static const uint16_t xterm_bmp[16] = {
		0x0e00,0x0400,0x0400,0x0400,0x0400,0x0400,0x0400,0x0400,
		0x0400,0x0400,0x0400,0x0400,0x0400,0x0400,0x0400,0x0e00
	};
	static const uint16_t cross_bmp[16] = {
		0x0100,0x0100,0x0100,0x0100,0x0100,0x0100,0x0100,0xfffe,
		0x0100,0x0100,0x0100,0x0100,0x0100,0x0100,0x0100,0x0000
	};
	XFontObj *f = (XFontObj *)calloc(1, sizeof(XFontObj));
	int i;
	if (!f)
		return NULL;
	snprintf(f->xlfd, sizeof(f->xlfd), "-adobe-cursor-medium-r-normal--16-160-75-75-p-160-sun-fontspecific");
	f->first_char = 0;
	f->last_char = 155;
	f->default_char = 68;
	f->ascent = 14;
	f->descent = 2;
	f->max_width = 16;
	f->refcnt = 1;
	f->is_builtin = 1;

	for (i = 0; i <= 155; i++) {
		XFontGlyph *g = &f->glyphs[i];
		const uint16_t *src = left_ptr;
		int row;
		if ((i & 1) == 1)
			src = left_ptr_m;
		else if (i == 152)
			src = xterm_bmp;
		else if (i == 34 || i == 130)
			src = cross_bmp;
		g->lbearing = 0;
		g->rbearing = 16;
		g->width = 16;
		g->ascent = 14;
		g->descent = 2;
		g->bmp_w = 16;
		g->bmp_h = 16;
		g->stride = 2;
		g->bitmap = (uint8_t *)malloc(32);
		if (!g->bitmap) {
			xfont_free(f);
			return NULL;
		}
		for (row = 0; row < 16; row++) {
			g->bitmap[row * 2 + 0] = (uint8_t)(src[row] >> 8);
			g->bitmap[row * 2 + 1] = (uint8_t)(src[row] & 0xffu);
		}
	}
	return f;
}

static int hex_val(char ch)
{
	if (ch >= '0' && ch <= '9') return ch - '0';
	if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
	if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
	return -1;
}

XFontObj *xfont_load_bdf(const char *path)
{
	FILE *fp = fopen(path, "r");
	XFontObj *f;
	char line[512];
	int fb_w = 8, fb_h = 16, fb_ox = 0, fb_oy = -2;
	int in_char = 0, in_bitmap = 0;
	int cur_enc = -1, cur_dwx = 8;
	int cur_bw = 8, cur_bh = 16, cur_bx = 0, cur_by = -2;
	int cur_row = 0;
	XFontGlyph *cur_g = NULL;
	int min_c = 256, max_c = -1;

	if (!fp)
		return NULL;
	f = (XFontObj *)calloc(1, sizeof(XFontObj));
	if (!f) {
		fclose(fp);
		return NULL;
	}
	f->refcnt = 1;
	f->default_char = 32;
	f->ascent = 13;
	f->descent = 3;

	while (fgets(line, sizeof(line), fp)) {
		size_t len = strlen(line);
		while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
			line[--len] = '\0';

		if (!in_char) {
			if (strncmp(line, "FONT ", 5) == 0) {
				snprintf(f->xlfd, sizeof(f->xlfd), "%.255s", line + 5);
			} else if (strncmp(line, "FONTBOUNDINGBOX ", 16) == 0) {
				sscanf(line + 16, "%d %d %d %d", &fb_w, &fb_h, &fb_ox, &fb_oy);
				f->ascent = (int16_t)(fb_h + fb_oy);
				f->descent = (int16_t)(-fb_oy);
				f->max_width = (int16_t)fb_w;
			} else if (strncmp(line, "FONT_ASCENT ", 12) == 0) {
				f->ascent = (int16_t)atoi(line + 12);
			} else if (strncmp(line, "FONT_DESCENT ", 13) == 0) {
				f->descent = (int16_t)atoi(line + 13);
			} else if (strncmp(line, "DEFAULT_CHAR ", 13) == 0) {
				int dc = atoi(line + 13);
				if (dc >= 0 && dc < XFONT_MAX_GLYPHS)
					f->default_char = (uint16_t)dc;
			} else if (strncmp(line, "STARTCHAR", 9) == 0) {
				in_char = 1;
				in_bitmap = 0;
				cur_enc = -1;
				cur_dwx = fb_w;
				cur_bw = fb_w;
				cur_bh = fb_h;
				cur_bx = fb_ox;
				cur_by = fb_oy;
				cur_g = NULL;
			}
		} else if (!in_bitmap) {
			if (strncmp(line, "ENCODING ", 9) == 0) {
				cur_enc = atoi(line + 9);
			} else if (strncmp(line, "DWIDTH ", 7) == 0) {
				int dwx = 0, dwy = 0;
				if (sscanf(line + 7, "%d %d", &dwx, &dwy) >= 1)
					cur_dwx = dwx;
			} else if (strncmp(line, "BBX ", 4) == 0) {
				sscanf(line + 4, "%d %d %d %d", &cur_bw, &cur_bh, &cur_bx, &cur_by);
			} else if (strcmp(line, "BITMAP") == 0) {
				in_bitmap = 1;
				cur_row = 0;
				if (cur_enc >= 0 && cur_enc < XFONT_MAX_GLYPHS &&
				    cur_bw >= 0 && cur_bh >= 0 && cur_bw <= 128 && cur_bh <= 128) {
					cur_g = &f->glyphs[cur_enc];
					free(cur_g->bitmap);
					cur_g->lbearing = (int16_t)cur_bx;
					cur_g->rbearing = (int16_t)(cur_bx + cur_bw);
					cur_g->width = (int16_t)cur_dwx;
					cur_g->ascent = (int16_t)(cur_bh + cur_by);
					cur_g->descent = (int16_t)(-cur_by);
					cur_g->bmp_w = (uint16_t)cur_bw;
					cur_g->bmp_h = (uint16_t)cur_bh;
					cur_g->stride = (uint16_t)((cur_bw + 7) / 8);
					if (cur_g->stride == 0) cur_g->stride = 1;
					cur_g->bitmap = (uint8_t *)calloc((size_t)(cur_bh ? cur_bh : 1),
					    (size_t)cur_g->stride);
					if (cur_enc < min_c) min_c = cur_enc;
					if (cur_enc > max_c) max_c = cur_enc;
					if (cur_dwx > f->max_width) f->max_width = (int16_t)cur_dwx;
				}
			} else if (strcmp(line, "ENDCHAR") == 0) {
				in_char = 0;
			}
		} else {
			if (strcmp(line, "ENDCHAR") == 0) {
				in_char = 0;
				in_bitmap = 0;
				cur_g = NULL;
			} else if (cur_g && cur_g->bitmap && cur_row < cur_bh) {
				uint16_t b;
				for (b = 0; b < cur_g->stride; b++) {
					int h0 = (line[b * 2] ? hex_val(line[b * 2]) : -1);
					int h1 = (line[b * 2] && line[b * 2 + 1]) ? hex_val(line[b * 2 + 1]) : 0;
					if (h0 < 0 || h1 < 0)
						break;
					cur_g->bitmap[cur_row * cur_g->stride + b] = (uint8_t)((h0 << 4) | h1);
				}
				cur_row++;
			}
		}
	}
	fclose(fp);
	if (max_c < min_c) {
		xfont_free(f);
		return NULL;
	}
	f->first_char = (uint16_t)min_c;
	f->last_char = (uint16_t)max_c;
	return f;
}

static uint32_t pcf_rd32(const uint8_t *p, int msb)
{
	if (msb)
		return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t pcf_rd16(const uint8_t *p, int msb)
{
	if (msb)
		return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint8_t bitrev8(uint8_t v)
{
	v = (uint8_t)(((v & 0xf0u) >> 4) | ((v & 0x0fu) << 4));
	v = (uint8_t)(((v & 0xccu) >> 2) | ((v & 0x33u) << 2));
	v = (uint8_t)(((v & 0xaau) >> 1) | ((v & 0x55u) << 1));
	return v;
}

#define PCF_PROPERTIES    (1u << 0)
#define PCF_METRICS       (1u << 2)
#define PCF_BITMAPS       (1u << 3)
#define PCF_BDF_ENCODINGS (1u << 5)
#define PCF_DEFAULT_FMT   0x00000000u
#define PCF_COMPRESSED    0x00000100u
#define PCF_MSBIT_MASK    (1u << 3)
#define PCF_MSBYTE_MASK   (1u << 2)
#define PCF_GLYPH_PAD_MSK 0x03u

XFontObj *xfont_load_pcf(const char *path)
{
	FILE *fp = fopen(path, "rb");
	long flen;
	uint8_t *buf;
	uint32_t ntables, i;
	uint32_t met_off = 0, met_sz = 0, met_fmt = 0;
	uint32_t bmp_off = 0, bmp_sz = 0, bmp_fmt = 0;
	uint32_t enc_off = 0, enc_sz = 0, enc_fmt = 0;
	uint32_t nmet = 0, nbmp = 0;
	uint16_t c0, c1, dc = 32;
	XFontObj *f;
	int enc_msb, met_msb, bmp_msb, bmp_msbit, bmp_pad;
	uint32_t enc_data_off;
	int min_c = 256, max_c = -1;

	if (!fp)
		return NULL;
	fseek(fp, 0, SEEK_END);
	flen = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	if (flen < 16 || flen > 4 * 1024 * 1024) {
		fclose(fp);
		return NULL;
	}
	buf = (uint8_t *)malloc((size_t)flen);
	if (!buf || fread(buf, 1, (size_t)flen, fp) != (size_t)flen) {
		free(buf);
		fclose(fp);
		return NULL;
	}
	fclose(fp);

	if (buf[0] != 1 || buf[1] != 'f' || buf[2] != 'c' || buf[3] != 'p') {
		free(buf);
		return NULL;
	}
	ntables = pcf_rd32(buf + 4, 0);
	if (ntables > 64 || 8u + ntables * 16u > (uint32_t)flen) {
		free(buf);
		return NULL;
	}
	for (i = 0; i < ntables; i++) {
		const uint8_t *t = buf + 8 + i * 16;
		uint32_t type = pcf_rd32(t + 0, 0);
		uint32_t fmt  = pcf_rd32(t + 4, 0);
		uint32_t sz   = pcf_rd32(t + 8, 0);
		uint32_t off  = pcf_rd32(t + 12, 0);
		if (off + sz > (uint32_t)flen)
			continue;
		if (type == PCF_METRICS) { met_fmt = fmt; met_sz = sz; met_off = off; }
		else if (type == PCF_BITMAPS) { bmp_fmt = fmt; bmp_sz = sz; bmp_off = off; }
		else if (type == PCF_BDF_ENCODINGS) { enc_fmt = fmt; enc_sz = sz; enc_off = off; }
	}
	if (!met_off || !bmp_off || !enc_off || met_sz < 8 || bmp_sz < 12 || enc_sz < 14) {
		free(buf);
		return NULL;
	}

	met_msb = (met_fmt & PCF_MSBYTE_MASK) ? 1 : 0;
	bmp_msb = (bmp_fmt & PCF_MSBYTE_MASK) ? 1 : 0;
	bmp_msbit = (bmp_fmt & PCF_MSBIT_MASK) ? 1 : 0;
	bmp_pad = 1 << (bmp_fmt & PCF_GLYPH_PAD_MSK);
	enc_msb = (enc_fmt & PCF_MSBYTE_MASK) ? 1 : 0;

	if (met_fmt & PCF_COMPRESSED)
		nmet = pcf_rd16(buf + met_off + 4, met_msb);
	else
		nmet = pcf_rd32(buf + met_off + 4, met_msb);
	nbmp = pcf_rd32(buf + bmp_off + 4, bmp_msb);

	c0 = pcf_rd16(buf + enc_off + 4, enc_msb);
	c1 = pcf_rd16(buf + enc_off + 6, enc_msb);
	dc = pcf_rd16(buf + enc_off + 12, enc_msb);
	enc_data_off = enc_off + 14;

	f = (XFontObj *)calloc(1, sizeof(XFontObj));
	if (!f) {
		free(buf);
		return NULL;
	}
	f->refcnt = 1;
	f->default_char = (dc < XFONT_MAX_GLYPHS) ? dc : 32;

	for (i = 0; i < XFONT_MAX_GLYPHS; i++) {
		uint16_t gi;
		const uint8_t *mp, *bp;
		int16_t lb, rb, cw, asc, desc;
		uint32_t goff, glen, w, h, row_src_stride, y;
		XFontGlyph *g;

		if (i < c0 || i > c1)
			continue;
		if (enc_data_off + (i - c0) * 2u + 2u > enc_off + enc_sz)
			break;
		gi = pcf_rd16(buf + enc_data_off + (i - c0) * 2u, enc_msb);
		if (gi == 0xffffu || gi >= nmet || gi >= nbmp)
			continue;

		if (met_fmt & PCF_COMPRESSED) {
			if (met_off + 6u + (gi + 1u) * 5u > met_off + met_sz)
				continue;
			mp = buf + met_off + 6u + gi * 5u;
			lb   = (int16_t)mp[0] - 0x80;
			rb   = (int16_t)mp[1] - 0x80;
			cw   = (int16_t)mp[2] - 0x80;
			asc  = (int16_t)mp[3] - 0x80;
			desc = (int16_t)mp[4] - 0x80;
		} else {
			if (met_off + 8u + (gi + 1u) * 12u > met_off + met_sz)
				continue;
			mp = buf + met_off + 8u + gi * 12u;
			lb   = (int16_t)pcf_rd16(mp + 0, met_msb);
			rb   = (int16_t)pcf_rd16(mp + 2, met_msb);
			cw   = (int16_t)pcf_rd16(mp + 4, met_msb);
			asc  = (int16_t)pcf_rd16(mp + 6, met_msb);
			desc = (int16_t)pcf_rd16(mp + 8, met_msb);
		}
		if (bmp_off + 8u + (gi + 1u) * 4u > bmp_off + bmp_sz)
			continue;
		goff = pcf_rd32(buf + bmp_off + 8u + gi * 4u, bmp_msb);
		glen = bmp_off + 8u + nbmp * 4u + 16u + goff;
		if (glen > (uint32_t)flen)
			continue;
		bp = buf + glen;

		w = (rb > lb) ? (uint32_t)(rb - lb) : 0;
		h = (asc + desc > 0) ? (uint32_t)(asc + desc) : 0;
		row_src_stride = (((w + 7u) / 8u) + (uint32_t)(bmp_pad - 1)) & ~((uint32_t)(bmp_pad - 1));
		if (row_src_stride == 0) row_src_stride = (uint32_t)bmp_pad;

		g = &f->glyphs[i];
		g->lbearing = lb;
		g->rbearing = rb;
		g->width = cw;
		g->ascent = asc;
		g->descent = desc;
		g->bmp_w = (uint16_t)w;
		g->bmp_h = (uint16_t)h;
		g->stride = (uint16_t)((w + 7u) / 8u);
		if (g->stride == 0) g->stride = 1;
		g->bitmap = (uint8_t *)calloc((size_t)(h ? h : 1), g->stride);
		if (g->bitmap && glen + (size_t)h * row_src_stride <= (uint32_t)flen) {
			for (y = 0; y < h; y++) {
				uint32_t x;
				for (x = 0; x < g->stride; x++) {
					uint8_t b = bp[y * row_src_stride + x];
					if (!bmp_msbit)
						b = bitrev8(b);
					g->bitmap[y * g->stride + x] = b;
				}
			}
		}
		if (asc > f->ascent) f->ascent = asc;
		if (desc > f->descent) f->descent = desc;
		if (cw > f->max_width) f->max_width = cw;
		if ((int)i < min_c) min_c = (int)i;
		if ((int)i > max_c) max_c = (int)i;
	}
	free(buf);
	if (max_c < min_c) {
		xfont_free(f);
		return NULL;
	}
	f->first_char = (uint16_t)min_c;
	f->last_char = (uint16_t)max_c;
	return f;
}

XFontObj *xfont_load_file(const char *path)
{
	size_t n = path ? strlen(path) : 0;
	if (n >= 4 && strcasecmp(path + n - 4, ".pcf") == 0)
		return xfont_load_pcf(path);
	return xfont_load_bdf(path);
}

static void trim_ws(char *s)
{
	size_t n = strlen(s);
	while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
		s[--n] = '\0';
}

static int parse_dir_line(const char *line, char *file_out, size_t fcap, char *xlfd_out, size_t xcap)
{
	const char *p = line;
	const char *sp;
	size_t fl;
	while (*p == ' ' || *p == '\t') p++;
	if (!*p || *p == '!' || *p == '#')
		return 0;
	sp = p;
	while (*sp && *sp != ' ' && *sp != '\t') sp++;
	if (!*sp)
		return 0;
	fl = (size_t)(sp - p);
	if (fl == 0 || fl >= fcap)
		return 0;
	memcpy(file_out, p, fl);
	file_out[fl] = '\0';
	while (*sp == ' ' || *sp == '\t') sp++;
	if (!*sp)
		return 0;
	snprintf(xlfd_out, xcap, "%s", sp);
	return 1;
}

static int parse_alias_line(const char *line, char *alias_out, size_t acap, char *target_out, size_t tcap)
{
	const char *p = line;
	size_t i = 0;
	while (*p == ' ' || *p == '\t') p++;
	if (!*p || *p == '!' || *p == '#')
		return 0;
	if (*p == '"') {
		p++;
		while (*p && *p != '"' && i + 1 < acap)
			alias_out[i++] = *p++;
		if (*p == '"') p++;
	} else {
		while (*p && *p != ' ' && *p != '\t' && i + 1 < acap)
			alias_out[i++] = *p++;
	}
	alias_out[i] = '\0';
	while (*p == ' ' || *p == '\t') p++;
	if (!*p || i == 0)
		return 0;
	if (*p == '"') {
		p++;
		i = 0;
		while (*p && *p != '"' && i + 1 < tcap)
			target_out[i++] = *p++;
		target_out[i] = '\0';
	} else {
		snprintf(target_out, tcap, "%s", p);
		trim_ws(target_out);
	}
	return (target_out[0] != '\0');
}

int xfont_dir_list(const char *dir, const char *pattern, XFontNameList *out, int max_names)
{
	char path[512];
	FILE *fp;
	char line[512];
	if (!dir || !*dir || !pattern || !out)
		return 0;

	snprintf(path, sizeof(path), "%s/fonts.dir", dir);
	fp = fopen(path, "r");
	if (fp) {
		int first = 1;
		while (fgets(line, sizeof(line), fp) && out->count < max_names) {
			char fn[256], xlfd[256];
			trim_ws(line);
			if (first) {
				first = 0;
				if (isdigit((unsigned char)line[0]))
					continue;
			}
			if (parse_dir_line(line, fn, sizeof(fn), xlfd, sizeof(xlfd))) {
				if (xfont_xlfd_match(pattern, xlfd))
					xfont_namelist_add(out, xlfd);
			}
		}
		fclose(fp);
	}

	snprintf(path, sizeof(path), "%s/fonts.alias", dir);
	fp = fopen(path, "r");
	if (fp) {
		while (fgets(line, sizeof(line), fp) && out->count < max_names) {
			char al[256], tgt[256];
			trim_ws(line);
			if (parse_alias_line(line, al, sizeof(al), tgt, sizeof(tgt))) {
				if (xfont_xlfd_match(pattern, al))
					xfont_namelist_add(out, al);
			}
		}
		fclose(fp);
	}
	return out->count;
}

XFontObj *xfont_dir_open(const char *dir, const char *name)
{
	char path[512], resolved[256], line[512];
	FILE *fp;

	if (!dir || !*dir || !name || !*name)
		return NULL;
	snprintf(resolved, sizeof(resolved), "%s", name);

	/* Resolve fonts.alias first */
	snprintf(path, sizeof(path), "%s/fonts.alias", dir);
	fp = fopen(path, "r");
	if (fp) {
		while (fgets(line, sizeof(line), fp)) {
			char al[256], tgt[256];
			trim_ws(line);
			if (parse_alias_line(line, al, sizeof(al), tgt, sizeof(tgt))) {
				if (strcasecmp(al, resolved) == 0 || xfont_xlfd_match(al, resolved)) {
					snprintf(resolved, sizeof(resolved), "%s", tgt);
					break;
				}
			}
		}
		fclose(fp);
	}

	/* Match fonts.dir */
	snprintf(path, sizeof(path), "%s/fonts.dir", dir);
	fp = fopen(path, "r");
	if (fp) {
		int first = 1;
		while (fgets(line, sizeof(line), fp)) {
			char fn[256], xlfd[256];
			trim_ws(line);
			if (first) {
				first = 0;
				if (isdigit((unsigned char)line[0]))
					continue;
			}
			if (parse_dir_line(line, fn, sizeof(fn), xlfd, sizeof(xlfd))) {
				if (xfont_xlfd_match(resolved, xlfd) || strcasecmp(resolved, fn) == 0) {
					char full[512];
					XFontObj *f;
					fclose(fp);
					snprintf(full, sizeof(full), "%s/%s", dir, fn);
					f = xfont_load_file(full);
					if (f && xlfd[0])
						snprintf(f->xlfd, sizeof(f->xlfd), "%s", xlfd);
					return f;
				}
			}
		}
		fclose(fp);
	}
	return NULL;
}
