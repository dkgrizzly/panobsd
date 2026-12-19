/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */
#ifndef _X11_SERVER_XFBDEV_INTERNAL_H_
#define _X11_SERVER_XFBDEV_INTERNAL_H_

#include <stdint.h>
#include <stddef.h>
#include <X11/X.h>
#include <X11/Xproto.h>

#define MAX_CLIENTS     16
#define MAX_WINDOWS     128
#define MAX_PIXMAPS     256
#define MAX_GCS         256
#define MAX_PROPS_WIN   16
#define MAX_CLIP_RECTS  64

typedef struct {
	Atom     prop;
	Atom     type;
	uint8_t  format;
	uint32_t nitems;
	uint8_t *data;
} WinProp;

typedef struct SWin {
	Window   id;
	int      owner_cli;
	struct SWin *parent;
	struct SWin *first_child;
	struct SWin *last_child;
	struct SWin *prev_sib;
	struct SWin *next_sib;
	int16_t  x, y;
	uint16_t width, height;
	uint16_t border_width;
	uint32_t bg_pixel;
	uint32_t border_pixel;
	uint32_t all_event_masks;
	Cursor   cursor;
	uint8_t  mapped;
	uint8_t  override_redirect;
	uint8_t  has_bg_pixel;
	WinProp  props[MAX_PROPS_WIN];
	int      nprops;
	struct {
		int      cli;
		uint32_t mask;
	} masks[MAX_CLIENTS];
} SWin;

typedef struct {
	Pixmap   id;
	int      owner_cli;
	uint16_t width, height;
	uint8_t  depth;
	uint8_t *data;
	uint32_t pitch;
} SPixmap;

typedef struct {
	int16_t  x, y;
	uint16_t w, h;
} SRect;

typedef struct {
	GContext id;
	int      owner_cli;
	uint8_t  func;
	uint32_t fg;
	uint32_t bg;
	uint16_t lw;
	Font     font;
	uint8_t  subwindow_mode;
	int16_t  clip_x_org;
	int16_t  clip_y_org;
	SRect   *clip_rects;
	int      nclip_rects;
} SGC;

typedef struct {
	int      fd;
	int      active;
	int      closing;
	int      setup_done;
	int      big_req_enabled;
	int      is_local;
	uint32_t peer_ip_be;
	uint16_t seq;
	uint32_t rid_base;
	uint32_t rr_mask;
	Window   rr_win;
	uint8_t *rxbuf;
	size_t   rxlen;
	size_t   rxcap;
} SClient;

#include "../common/xfont.h"

extern uint16_t g_scr_w;
extern uint16_t g_scr_h;
extern uint8_t  g_scr_bpp;
extern uint16_t g_kbd_mods;
extern uint16_t g_ptr_mods;
extern SClient  g_clients[MAX_CLIENTS];
extern SWin    *g_root;
extern uint32_t g_cmap[256];

/* Shared inline packet helpers implemented in xfbdev.c */
int  xfbdev_write_all(int fd, const void *buf, size_t len);
void xfbdev_send_pkt(int ci, const void *pkt32);
void xfbdev_close_client(int ci);
Atom xfbdev_intern_atom(const char *name, size_t len, int only_if_exists);

/* Drawable accessors implemented in xfbdev.c */
SWin    *xfbdev_find_win(Window wid);
SPixmap *xfbdev_find_pixmap(Pixmap pid);
int      xfbdev_drawable_size(Drawable d, uint16_t *w, uint16_t *h, uint8_t *depth);
uint32_t xfbdev_drawable_get_argb(Drawable d, int x, int y);
void     xfbdev_drawable_put_argb(Drawable d, int x, int y, uint32_t argb);
void     xfbdev_fill_rect(Drawable d, int x, int y, int rw, int rh, uint32_t color);
uint32_t xfbdev_argb_to_pixel(uint8_t r, uint8_t g, uint8_t b, uint8_t depth);
void     xfbdev_pixel_to_argb(uint32_t px, uint8_t depth, uint8_t *a, uint8_t *r, uint8_t *g, uint8_t *b);
void     xfbdev_hw_set_palette(uint32_t start, uint32_t count, const uint32_t *entries);

/* Auth & host access control (xfbdev_auth.c) */
void xfbdev_auth_set_file(const char *path);
int  xfbdev_auth_check_connect(int ci, const char *proto, uint16_t plen,
         const uint8_t *data, uint16_t dlen, char *reason_out, size_t rcap);
void xfbdev_handle_change_hosts(int ci, const uint8_t *req, size_t len);
void xfbdev_handle_list_hosts(int ci);
void xfbdev_handle_set_access(int ci, const uint8_t *req);
void xfbdev_auth_reset_xdmcp(void);

/* RENDER extension (xfbdev_render.c) */
void xfbdev_render_handle(int ci, const uint8_t *req, size_t len);
void xfbdev_render_free_client(int ci);
void xfbdev_render_reset_all(void);

/* XKEYBOARD extension (xfbdev_xkb.c) */
void xfbdev_xkb_handle(int ci, const uint8_t *req, size_t len);

/* Fonts, FontPath, Colors & Cursors (xfbdev_fonts_colors.c) */
void      xfbdev_fontpath_init(const char *initial_fp);
XFontObj *xfbdev_font_resolve(Font fid);
void      xfbdev_handle_open_font(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_close_font(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_query_font(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_query_text_extents(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_list_fonts(int ci, const uint8_t *req, size_t len, int with_info);
void      xfbdev_handle_set_font_path(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_get_font_path(int ci);
void      xfbdev_cmap_init(void);
uint8_t   xfbdev_cmap_nearest(uint8_t r, uint8_t g, uint8_t b);
void      xfbdev_handle_alloc_color(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_alloc_named_color(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_alloc_color_cells(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_free_colors(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_store_colors(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_store_named_color(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_lookup_color(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_query_colors(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_create_cursor(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_create_glyph_cursor(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_free_cursor(int ci, const uint8_t *req, size_t len);
void      xfbdev_handle_recolor_cursor(int ci, const uint8_t *req, size_t len);
void      xfbdev_free_client_fonts_cursors(int ci);
void      xfbdev_reset_fonts_cursors(void);
void      xfbdev_shutdown_fonts_cursors(void);

#endif /* _X11_SERVER_XFBDEV_INTERNAL_H_ */
