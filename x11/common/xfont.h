/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */
#ifndef _X11_COMMON_XFONT_H_
#define _X11_COMMON_XFONT_H_

#include <stdint.h>

#define XFONT_MAX_GLYPHS 256

typedef struct {
	int16_t  lbearing;
	int16_t  rbearing;
	int16_t  width;
	int16_t  ascent;
	int16_t  descent;
	uint16_t attributes;
	uint16_t bmp_w;
	uint16_t bmp_h;
	uint16_t stride;    /* bytes per row, 1-bit MSB-first packed */
	uint8_t *bitmap;
} XFontGlyph;

typedef struct {
	char        xlfd[256];
	uint16_t    first_char;
	uint16_t    last_char;
	uint16_t    default_char;
	int16_t     ascent;
	int16_t     descent;
	int16_t     max_width;
	XFontGlyph  glyphs[XFONT_MAX_GLYPHS]; /* indexed 0..255 */
	int         refcnt;
	int         is_builtin;
} XFontObj;

typedef struct {
	char **names;
	int    count;
	int    cap;
} XFontNameList;

void      xfont_namelist_init(XFontNameList *lst);
void      xfont_namelist_free(XFontNameList *lst);
int       xfont_namelist_add(XFontNameList *lst, const char *name);

int       xfont_xlfd_match(const char *pattern, const char *name);
XFontObj *xfont_load_bdf(const char *path);
XFontObj *xfont_load_pcf(const char *path);
XFontObj *xfont_load_file(const char *path);
XFontObj *xfont_create_builtin_fixed(const char *xlfd_opt);
XFontObj *xfont_create_builtin_cursor(void);
void      xfont_free(XFontObj *f);

int       xfont_dir_list(const char *dir, const char *pattern, XFontNameList *out, int max_names);
XFontObj *xfont_dir_open(const char *dir, const char *name);
const XFontGlyph *xfont_get_glyph(const XFontObj *f, uint16_t ch);

#endif /* _X11_COMMON_XFONT_H_ */
