/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#if !defined(__linux__)
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <machine/fbio.h>
#include <machine/hidio.h>
#endif

#include <arpa/inet.h>
#include <sys/mman.h>
#include <X11/X.h>
#include <X11/Xatom.h>
#include <X11/Xproto.h>
#include <X11/keysym.h>
#include <X11/extensions/randr.h>
#include "../common/font8x16.h"
#include "../common/xdmcp.h"
#include "xfbdev_internal.h"

#define MAX_ATOMS       1024
#define MAX_GRABS       32
#define MAX_SELECTIONS  16
#define PAD4(n)         (((n) + 3u) & ~3u)
#define MAX_REQ_BYTES   (4u * 1024u * 1024u)

struct mode_entry {
	uint16_t width;
	uint16_t height;
};

static const struct mode_entry k_modes[] = {
	{  640,  480 },
	{  800,  600 },
	{ 1024,  768 },
	{ 1280,  720 },
	{ 1280, 1024 },
	{ 1920, 1080 },
};
#define NUM_MODES (int)(sizeof(k_modes) / sizeof(k_modes[0]))

typedef struct {
	Window   win;
	int      cli;
	uint8_t  button;
	uint16_t modifiers;
	uint16_t event_mask;
	uint8_t  owner_events;
} SPassiveGrab;

typedef struct {
	Atom     selection;
	Window   owner;
	uint32_t time;
} SSelection;

static volatile sig_atomic_t g_running = 1;
static volatile sig_atomic_t g_exit_sig = 0;
static int       g_mock_mode = 0;
static int       g_display_num = 0;
static int       g_listen_tcp = 1;
#if !defined(__linux__)
static int       g_fb_fd = -1;
#endif
static int       g_kbd_fd = -1;
static int       g_mouse_fd = -1;
static int       g_un_listen = -1;
static int       g_tcp_listen = -1;
static char      g_sock_path[96];
static const char *g_auth_opt = NULL;
static const char *g_fp_opt = NULL;
static int         g_head1_mode = 1; /* 1=mirror, 0=off, 2=extend */
static XdmcpMode g_xdmcp_mode = XDMCP_MODE_NONE;
static const char *g_xdmcp_host = NULL;
static int       g_xdmcp_port = XDMCP_DEFAULT_PORT;
static const char *g_xdmcp_from = NULL;
static int       g_xdmcp_once = 0;

static uint8_t  *g_fb_ptr = NULL;
static uint32_t  g_fb_map_bytes = 0;
uint16_t         g_scr_w = 640;
uint16_t         g_scr_h = 480;
static uint32_t  g_scr_pitch = 640;
uint8_t          g_scr_bpp = 8;
static int       g_cur_mode_idx = 0;
static int       g_forced_w = 0, g_forced_h = 0, g_forced_bpp = 0;

SClient          g_clients[MAX_CLIENTS];
static SWin     *g_wins[MAX_WINDOWS];
static int       g_nwins = 0;
SWin            *g_root = NULL;
static SPixmap  *g_pixmaps[MAX_PIXMAPS];
static int       g_npixmaps = 0;
static SGC       g_gcs[MAX_GCS];
static int       g_ngcs = 0;
static char     *g_atoms[MAX_ATOMS];
static int       g_natoms = 0;
static SPassiveGrab g_grabs[MAX_GRABS];
static int       g_ngrabs = 0;
static SSelection g_selections[MAX_SELECTIONS];
static int       g_nselections = 0;

static Window    g_focus_win = PointerRoot;
static int       g_focus_revert = RevertToPointerRoot;
static int       g_ptr_x = 320;
static int       g_ptr_y = 240;
uint16_t         g_ptr_mods = 0;
uint16_t         g_kbd_mods = 0;
#if !defined(__linux__)
static Window    g_last_enter_win = None;
#endif

static int       g_ptr_grab_cli = -1;
static Window    g_ptr_grab_win = None;
static uint16_t  g_ptr_grab_mask = 0;
static int       g_ptr_grab_owner = 0;
static int       g_ptr_grab_passive = 0;

static uint32_t  g_time_ms = 1;

static uint32_t now_ms(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	g_time_ms = (uint32_t)(tv.tv_sec * 1000u + (tv.tv_usec / 1000u));
	if (g_time_ms == 0) g_time_ms = 1;
	return g_time_ms;
}

static uint16_t rd16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static int16_t rds16(const uint8_t *p) { int16_t v; memcpy(&v, p, 2); return v; }
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void wr16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

static void sig_handler(int sig)
{
	g_exit_sig = sig;
	g_running = 0;
}

static uint32_t white_pixel(void)
{
	if (g_scr_bpp == 32) return 0x00FFFFFFu;
	if (g_scr_bpp == 8) return 15u; /* palette index 15 is pure white in default xterm-256 cmap */
	return 0xFFFFu;
}

static int write_all_nb(int fd, const void *buf, size_t len)
{
	size_t off = 0;
	const uint8_t *p = (const uint8_t *)buf;
	while (off < len) {
		ssize_t n = write(fd, p + off, len - off);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				fd_set wfds;
				struct timeval tv;
				int sr;
				for (;;) {
					FD_ZERO(&wfds);
					FD_SET(fd, &wfds);
					tv.tv_sec = 2;
					tv.tv_usec = 0;
					sr = select(fd + 1, NULL, &wfds, NULL, &tv);
					if (sr < 0) {
						if (errno == EINTR)
							continue;
						return -1;
					}
					if (sr == 0)
						return -1;
					break;
				}
				continue;
			}
			return -1;
		}
		if (n == 0)
			return -1;
		off += (size_t)n;
	}
	return 0;
}

/* -------------------------------------------------------------------------
 * Display & Input Hardware / Mock Setup
 * ------------------------------------------------------------------------- */
#if !defined(__linux__)
static void upload_arrow_cursor(void)
{
	static const char *arrow[16] = {
		"X...............",
		"XX..............",
		"XOX.............",
		"XOOX............",
		"XOOOX...........",
		"XOOOOX..........",
		"XOOOOOX.........",
		"XOOOOOOX........",
		"XOOOOOOOX.......",
		"XOOOOOXXXX......",
		"XOOXOOX.........",
		"XOX.XOOX........",
		"XX..XOOX........",
		"X....XOOX.......",
		".....XOOX.......",
		"......XX........",
	};
	static uint8_t bmp[64 * 64];
	struct pano_fb_cursor_img ci;
	struct pano_fb_cursor_pos cp;
	int y, x;

	memset(bmp, 0, sizeof(bmp));
	for (y = 0; y < 16; y++) {
		for (x = 0; x < 16; x++) {
			if (arrow[y][x] == 'X') bmp[y * 64 + x] = 1;
			else if (arrow[y][x] == 'O') bmp[y * 64 + x] = 2;
		}
	}
	memset(&ci, 0, sizeof(ci));
	ci.hot_x = 0;
	ci.hot_y = 0;
	ci.palette[0] = 0x00000000u; /* transparent */
	ci.palette[1] = 0xFF000000u; /* black outline */
	ci.palette[2] = 0xFFFFFFFFu; /* white fill */
	ci.bitmap = bmp;
	(void)ioctl(g_fb_fd, FBIO_CURSOR_SET, &ci);
	cp.x = (int16_t)g_ptr_x;
	cp.y = (int16_t)g_ptr_y;
	cp.enable = 1;
	(void)ioctl(g_fb_fd, FBIO_CURSOR_MOVE, &cp);
}

static int edid_supports_mode(const uint8_t edid[128], int w, int h)
{
	int i;
	if (w == 640 && h == 480)
		return 1;
	if ((edid[35] & 0x01u) && w == 800 && h == 600)
		return 1;
	if ((edid[36] & 0x08u) && w == 1024 && h == 768)
		return 1;
	if ((edid[36] & 0x02u) && w == 1280 && h == 1024)
		return 1;
	for (i = 38; i < 54; i += 2) {
		int sw, sh = 0, asp;
		if (edid[i] <= 1u || edid[i] == 0x01u)
			continue;
		sw = ((int)edid[i] + 31) * 8;
		asp = (edid[i + 1] >> 6) & 3;
		if (asp == 0) sh = (sw * 10) / 16;
		else if (asp == 1) sh = (sw * 3) / 4;
		else if (asp == 2) sh = (sw * 4) / 5;
		else sh = (sw * 9) / 16;
		if (sw == w && sh == h)
			return 1;
	}
	for (i = 54; i <= 108; i += 18) {
		int pxclk = (int)edid[i] | ((int)edid[i + 1] << 8);
		int dw, dh;
		if (pxclk == 0)
			continue;
		dw = (int)edid[i + 2] | (((int)(edid[i + 4] >> 4) & 0x0F) << 8);
		dh = (int)edid[i + 5] | (((int)(edid[i + 7] >> 4) & 0x0F) << 8);
		if (dw == w && dh == h)
			return 1;
	}
	return 0;
}
#endif

static int find_mode_index(int w, int h)
{
	int i;
	for (i = 0; i < NUM_MODES; i++) {
		if (k_modes[i].width == w && k_modes[i].height == h)
			return i;
	}
	return -1;
}

void xfbdev_hw_set_palette(uint32_t start, uint32_t count, const uint32_t *entries)
{
#if !defined(__linux__)
	if (!g_mock_mode && g_fb_fd >= 0 && entries && count > 0u && start < 256u) {
		struct pano_fb_palette pal;
		uint32_t n = (start + count > 256u) ? (256u - start) : count;
		uint32_t i;
		pal.start = start;
		pal.count = n;
		for (i = 0; i < n; i++)
			pal.entries[i] = entries[i] & 0x00FFFFFFu;
		(void)ioctl(g_fb_fd, FBIOSET_PALETTE, &pal);
	}
#else
	(void)start; (void)count; (void)entries;
#endif
}

static int apply_display_mode(int mode_idx)
{
	if (mode_idx < 0 || mode_idx >= NUM_MODES)
		return -1;

	if (g_mock_mode) {
		uint16_t nw = k_modes[mode_idx].width;
		uint16_t nh = k_modes[mode_idx].height;
		uint32_t pitch = (uint32_t)nw * ((g_scr_bpp == 32) ? 4u : ((g_scr_bpp == 8) ? 1u : 2u));
		uint32_t need = pitch * nh;
		uint8_t *nf = (uint8_t *)realloc(g_fb_ptr, need);
		if (!nf)
			return -1;
		g_fb_ptr = nf;
		g_fb_map_bytes = need;
		memset(g_fb_ptr, 0, need);
		g_scr_w = nw;
		g_scr_h = nh;
		g_scr_pitch = pitch;
		g_cur_mode_idx = mode_idx;
		if (g_ptr_x >= g_scr_w) g_ptr_x = g_scr_w - 1;
		if (g_ptr_y >= g_scr_h) g_ptr_y = g_scr_h - 1;
		return 0;
	}
#if !defined(__linux__)
	{
		struct pano_fb_mode md;
		struct pano_fb_info inf;

		if (mode_idx != 0)
			return -1;
		md.width = 640u;
		md.height = 480u;
		md.bpp = 8u;
		if (ioctl(g_fb_fd, FBIOSET_MODE, &md) < 0)
			return -1;
		if (ioctl(g_fb_fd, FBIOGET_INFO, &inf) < 0)
			return -1;
		g_scr_w = (uint16_t)inf.width;
		g_scr_h = (uint16_t)inf.height;
		g_scr_pitch = inf.pitch;
		g_scr_bpp = (uint8_t)inf.bpp;
		g_cur_mode_idx = 0;
		if (g_ptr_x >= g_scr_w) g_ptr_x = g_scr_w - 1;
		if (g_ptr_y >= g_scr_h) g_ptr_y = g_scr_h - 1;
		memset(g_fb_ptr, 0, inf.fb_size <= g_fb_map_bytes ? inf.fb_size : g_fb_map_bytes);
		return 0;
	}
#else
	return -1;
#endif
}

static int init_display_and_input(void)
{
	if (g_mock_mode) {
		g_scr_bpp = (uint8_t)(g_forced_bpp ? g_forced_bpp : 16);
		if (g_scr_bpp == 8)
			xfbdev_cmap_init();
		if (g_forced_w > 0 && g_forced_h > 0) {
			int idx = find_mode_index(g_forced_w, g_forced_h);
			g_cur_mode_idx = (idx >= 0) ? idx : 1;
		} else {
			g_cur_mode_idx = 1; /* 800x600 */
		}
		if (apply_display_mode(g_cur_mode_idx) != 0)
			return -1;
		g_ptr_x = g_scr_w / 2;
		g_ptr_y = g_scr_h / 2;
		return 0;
	}

#if !defined(__linux__)
	{
		struct pano_fb_info inf;
		int kd_gfx = KD_GRAPHICS;

		g_fb_fd = open("/dev/fb0", O_RDWR);
		if (g_fb_fd < 0) {
			perror("Xfbdev: open /dev/fb0");
			return -1;
		}
		if (ioctl(g_fb_fd, KDSETMODE, &kd_gfx) < 0) {
			perror("Xfbdev: KDSETMODE KD_GRAPHICS");
		}
		if (ioctl(g_fb_fd, FBIOGET_INFO, &inf) < 0) {
			perror("Xfbdev: FBIOGET_INFO");
			return -1;
		}
		g_fb_map_bytes = 8u * 1024u * 1024u;
		g_fb_ptr = (uint8_t *)mmap(NULL, g_fb_map_bytes, PROT_READ | PROT_WRITE,
		    MAP_SHARED, g_fb_fd, 0);
		if (g_fb_ptr == MAP_FAILED) {
			perror("Xfbdev: mmap /dev/fb0");
			g_fb_ptr = NULL;
			return -1;
		}

		/* Temporarily limit scanout to mirrored 640x480 paletted 8bpp. */
		g_scr_bpp = 8;
		g_head1_mode = 1;
		if (apply_display_mode(0) != 0)
			return -1;
		xfbdev_cmap_init();

		if (inf.caps & PANO_FB_CAP_DUAL_HEAD) {
			struct pano_fb_head_mode hm;
			memset(&hm, 0, sizeof(hm));
			hm.head = 1;
			hm.enable = 1;
			hm.mirror = 1;
			(void)ioctl(g_fb_fd, FBIOSET_HEAD_MODE, &hm);
		}

		g_ptr_x = g_scr_w / 2;
		g_ptr_y = g_scr_h / 2;
		upload_arrow_cursor();

		g_kbd_fd = open("/dev/ukbd0", O_RDONLY | O_NONBLOCK);
		if (g_kbd_fd >= 0) {
			int raw = UKBD_MODE_RAW;
			(void)ioctl(g_kbd_fd, UKBDIOC_SETMODE, &raw);
		} else {
			perror("Xfbdev: open /dev/ukbd0");
		}
		g_mouse_fd = open("/dev/ums0", O_RDONLY | O_NONBLOCK);
		if (g_mouse_fd >= 0) {
			int evp = UMS_PROTO_EVENT;
			(void)ioctl(g_mouse_fd, UMSIOC_SETPROTO, &evp);
		} else {
			perror("Xfbdev: open /dev/ums0");
		}
		return 0;
	}
#else
	return -1;
#endif
}

static void shutdown_display_and_input(void)
{
#if !defined(__linux__)
	if (!g_mock_mode) {
		if (g_kbd_fd >= 0) {
			int tty = UKBD_MODE_TTY;
			(void)ioctl(g_kbd_fd, UKBDIOC_SETMODE, &tty);
			close(g_kbd_fd);
			g_kbd_fd = -1;
		}
		if (g_mouse_fd >= 0) {
			close(g_mouse_fd);
			g_mouse_fd = -1;
		}
		if (g_fb_fd >= 0) {
			int en = 0;
			int kd_txt = KD_TEXT;
			(void)ioctl(g_fb_fd, FBIO_CURSOR_ENABLE, &en);
			if (g_fb_ptr) {
				munmap(g_fb_ptr, g_fb_map_bytes);
				g_fb_ptr = NULL;
			}
			(void)ioctl(g_fb_fd, KDSETMODE, &kd_txt);
			close(g_fb_fd);
			g_fb_fd = -1;
		}
	} else
#endif
	{
		free(g_fb_ptr);
		g_fb_ptr = NULL;
	}
	if (g_un_listen >= 0) { close(g_un_listen); g_un_listen = -1; }
	if (g_tcp_listen >= 0) { close(g_tcp_listen); g_tcp_listen = -1; }
	if (g_sock_path[0]) unlink(g_sock_path);
}

/* -------------------------------------------------------------------------
 * Atoms
 * ------------------------------------------------------------------------- */
static void init_atoms(void)
{
	static const struct { Atom id; const char *name; } pre[] = {
		{ XA_PRIMARY, "PRIMARY" },
		{ XA_SECONDARY, "SECONDARY" },
		{ XA_ARC, "ARC" },
		{ XA_ATOM, "ATOM" },
		{ XA_BITMAP, "BITMAP" },
		{ XA_CARDINAL, "CARDINAL" },
		{ XA_COLORMAP, "COLORMAP" },
		{ XA_CURSOR, "CURSOR" },
		{ XA_CUT_BUFFER0, "CUT_BUFFER0" },
		{ XA_DRAWABLE, "DRAWABLE" },
		{ XA_FONT, "FONT" },
		{ XA_INTEGER, "INTEGER" },
		{ XA_PIXMAP, "PIXMAP" },
		{ XA_POINT, "POINT" },
		{ XA_RECTANGLE, "RECTANGLE" },
		{ XA_STRING, "STRING" },
		{ XA_VISUALID, "VISUALID" },
		{ XA_WINDOW, "WINDOW" },
		{ XA_WM_COMMAND, "WM_COMMAND" },
		{ XA_WM_HINTS, "WM_HINTS" },
		{ XA_WM_CLIENT_MACHINE, "WM_CLIENT_MACHINE" },
		{ XA_WM_ICON_NAME, "WM_ICON_NAME" },
		{ XA_WM_ICON_SIZE, "WM_ICON_SIZE" },
		{ XA_WM_NAME, "WM_NAME" },
		{ XA_WM_NORMAL_HINTS, "WM_NORMAL_HINTS" },
		{ XA_WM_SIZE_HINTS, "WM_SIZE_HINTS" },
		{ XA_WM_CLASS, "WM_CLASS" },
		{ XA_WM_TRANSIENT_FOR, "WM_TRANSIENT_FOR" },
	};
	size_t i;
	g_natoms = XA_LAST_PREDEFINED + 1;
	for (i = 0; i < sizeof(pre) / sizeof(pre[0]); i++) {
		g_atoms[pre[i].id] = strdup(pre[i].name);
	}
}

static Atom intern_atom(const char *name, size_t len, int only_if_exists)
{
	int i;
	for (i = 1; i < g_natoms; i++) {
		if (g_atoms[i] && strlen(g_atoms[i]) == len &&
		    memcmp(g_atoms[i], name, len) == 0)
			return (Atom)i;
	}
	if (only_if_exists || g_natoms >= MAX_ATOMS)
		return None;
	g_atoms[g_natoms] = (char *)malloc(len + 1u);
	if (!g_atoms[g_natoms])
		return None;
	memcpy(g_atoms[g_natoms], name, len);
	g_atoms[g_natoms][len] = '\0';
	return (Atom)(g_natoms++);
}

/* -------------------------------------------------------------------------
 * Window Tree, Event Delivery & Visibility Clipping
 * ------------------------------------------------------------------------- */
static SWin *find_win(Window id)
{
	int i;
	for (i = 0; i < g_nwins; i++) {
		if (g_wins[i]->id == id)
			return g_wins[i];
	}
	return NULL;
}

static SPixmap *find_pixmap(Pixmap id)
{
	int i;
	for (i = 0; i < g_npixmaps; i++) {
		if (g_pixmaps[i]->id == id)
			return g_pixmaps[i];
	}
	return NULL;
}

static SGC *find_gc(GContext id)
{
	int i;
	for (i = 0; i < g_ngcs; i++) {
		if (g_gcs[i].id == id)
			return &g_gcs[i];
	}
	return NULL;
}

static void win_unlink(SWin *w)
{
	SWin *p = w->parent;
	if (!p)
		return;
	if (w->prev_sib) w->prev_sib->next_sib = w->next_sib;
	else p->first_child = w->next_sib;
	if (w->next_sib) w->next_sib->prev_sib = w->prev_sib;
	else p->last_child = w->prev_sib;
	w->parent = NULL;
	w->prev_sib = w->next_sib = NULL;
}

static void win_link_top(SWin *w, SWin *parent)
{
	w->parent = parent;
	w->prev_sib = parent->last_child;
	w->next_sib = NULL;
	if (parent->last_child)
		parent->last_child->next_sib = w;
	else
		parent->first_child = w;
	parent->last_child = w;
}

static void win_link_bottom(SWin *w, SWin *parent)
{
	w->parent = parent;
	w->prev_sib = NULL;
	w->next_sib = parent->first_child;
	if (parent->first_child)
		parent->first_child->prev_sib = w;
	else
		parent->last_child = w;
	parent->first_child = w;
}

static void win_abs_origin(const SWin *w, int *ax, int *ay)
{
	int x = 0, y = 0;
	const SWin *c = w;
	while (c && c->parent) {
		x += c->x;
		y += c->y;
		if (c->parent != g_root) {
			/* c's parent's border doesn't shift origin in X11 inner coords,
			 * only border_width offsets outer frame if parent was created at (x,y) */
		}
		c = c->parent;
	}
	*ax = x;
	*ay = y;
}

static int win_is_viewable(const SWin *w)
{
	while (w) {
		if (!w->mapped)
			return 0;
		w = w->parent;
	}
	return 1;
}

static int win_visible_clip(const SWin *w, int *cx0, int *cy0, int *cx1, int *cy1, int *unobscured)
{
	const SWin *anc;
	int x0, y0, x1, y1;

	if (!win_is_viewable(w))
		return 0;
	win_abs_origin(w, &x0, &y0);
	x1 = x0 + w->width;
	y1 = y0 + w->height;

	for (anc = w->parent; anc; anc = anc->parent) {
		int ax0, ay0, ax1, ay1;
		win_abs_origin(anc, &ax0, &ay0);
		ax1 = ax0 + anc->width;
		ay1 = ay0 + anc->height;
		if (ax0 > x0) x0 = ax0;
		if (ay0 > y0) y0 = ay0;
		if (ax1 < x1) x1 = ax1;
		if (ay1 < y1) y1 = ay1;
	}
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > g_scr_w) x1 = g_scr_w;
	if (y1 > g_scr_h) y1 = g_scr_h;
	if (x0 >= x1 || y0 >= y1)
		return 0;
	*cx0 = x0; *cy0 = y0; *cx1 = x1; *cy1 = y1;

	if (unobscured) {
		const SWin *cur = w;
		int clean = 1;
		while (cur && cur->parent && clean) {
			const SWin *sib;
			for (sib = cur->next_sib; sib; sib = sib->next_sib) {
				int sx0, sy0, sx1, sy1;
				if (!sib->mapped)
					continue;
				win_abs_origin(sib, &sx0, &sy0);
				sx1 = sx0 + sib->width + 2 * sib->border_width;
				sy1 = sy0 + sib->height + 2 * sib->border_width;
				if (sx0 < x1 && sx1 > x0 && sy0 < y1 && sy1 > y0) {
					clean = 0;
					break;
				}
			}
			cur = cur->parent;
		}
		if (w->first_child && clean) {
			const SWin *ch;
			for (ch = w->first_child; ch; ch = ch->next_sib) {
				if (ch->mapped) {
					clean = 0;
					break;
				}
			}
		}
		*unobscured = clean;
	}
	return 1;
}

static int point_obscured_in_win(const SWin *w, int sx, int sy, int include_inferiors)
{
	const SWin *cur = w;
	if (!include_inferiors) {
		const SWin *ch;
		for (ch = w->first_child; ch; ch = ch->next_sib) {
			int px0, py0, px1, py1;
			if (!ch->mapped)
				continue;
			win_abs_origin(ch, &px0, &py0);
			px1 = px0 + ch->width + 2 * ch->border_width;
			py1 = py0 + ch->height + 2 * ch->border_width;
			if (sx >= px0 && sx < px1 && sy >= py0 && sy < py1)
				return 1;
		}
	}
	while (cur && cur->parent) {
		const SWin *sib;
		for (sib = cur->next_sib; sib; sib = sib->next_sib) {
			int px0, py0, px1, py1;
			if (!sib->mapped)
				continue;
			win_abs_origin(sib, &px0, &py0);
			px1 = px0 + sib->width + 2 * sib->border_width;
			py1 = py0 + sib->height + 2 * sib->border_width;
			if (sx >= px0 && sx < px1 && sy >= py0 && sy < py1)
				return 1;
		}
		cur = cur->parent;
	}
	return 0;
}

static int collect_obscuring_rects(const SWin *w, int cx0, int cy0, int cx1, int cy1,
    int inc_inf, SRect *obs, int max_obs)
{
	const SWin *cur = w;
	int n = 0;

	if (!inc_inf) {
		const SWin *ch;
		for (ch = w->first_child; ch && n < max_obs; ch = ch->next_sib) {
			int px0, py0, px1, py1, bw;
			if (!ch->mapped)
				continue;
			win_abs_origin(ch, &px0, &py0);
			bw = (int)ch->border_width;
			px1 = px0 + (int)ch->width + bw;
			py1 = py0 + (int)ch->height + bw;
			px0 -= bw;
			py0 -= bw;
			if (px0 < cx0) px0 = cx0;
			if (py0 < cy0) py0 = cy0;
			if (px1 > cx1) px1 = cx1;
			if (py1 > cy1) py1 = cy1;
			if (px0 < px1 && py0 < py1) {
				obs[n].x = (int16_t)px0;
				obs[n].y = (int16_t)py0;
				obs[n].w = (uint16_t)(px1 - px0);
				obs[n].h = (uint16_t)(py1 - py0);
				n++;
			}
		}
	}
	while (cur && cur->parent && n < max_obs) {
		const SWin *sib;
		for (sib = cur->next_sib; sib && n < max_obs; sib = sib->next_sib) {
			int px0, py0, px1, py1, bw;
			if (!sib->mapped)
				continue;
			win_abs_origin(sib, &px0, &py0);
			bw = (int)sib->border_width;
			px1 = px0 + (int)sib->width + bw;
			py1 = py0 + (int)sib->height + bw;
			px0 -= bw;
			py0 -= bw;
			if (px0 < cx0) px0 = cx0;
			if (py0 < cy0) py0 = cy0;
			if (px1 > cx1) px1 = cx1;
			if (py1 > cy1) py1 = cy1;
			if (px0 < px1 && py0 < py1) {
				obs[n].x = (int16_t)px0;
				obs[n].y = (int16_t)py0;
				obs[n].w = (uint16_t)(px1 - px0);
				obs[n].h = (uint16_t)(py1 - py0);
				n++;
			}
		}
		cur = cur->parent;
	}
	return n;
}

static int win_rect_obscured(const SWin *w, int rx0, int ry0, int rx1, int ry1, int inc_inf)
{
	const SWin *cur = w;
	if (rx0 >= rx1 || ry0 >= ry1)
		return 0;
	if (!inc_inf) {
		const SWin *ch;
		for (ch = w->first_child; ch; ch = ch->next_sib) {
			int px0, py0, px1, py1, bw;
			if (!ch->mapped)
				continue;
			win_abs_origin(ch, &px0, &py0);
			bw = (int)ch->border_width;
			px1 = px0 + (int)ch->width + bw;
			py1 = py0 + (int)ch->height + bw;
			px0 -= bw;
			py0 -= bw;
			if (px0 < rx1 && px1 > rx0 && py0 < ry1 && py1 > ry0)
				return 1;
		}
	}
	while (cur && cur->parent) {
		const SWin *sib;
		for (sib = cur->next_sib; sib; sib = sib->next_sib) {
			int px0, py0, px1, py1, bw;
			if (!sib->mapped)
				continue;
			win_abs_origin(sib, &px0, &py0);
			bw = (int)sib->border_width;
			px1 = px0 + (int)sib->width + bw;
			py1 = py0 + (int)sib->height + bw;
			px0 -= bw;
			py0 -= bw;
			if (px0 < rx1 && px1 > rx0 && py0 < ry1 && py1 > ry0)
				return 1;
		}
		cur = cur->parent;
	}
	return 0;
}

static void win_recalc_mask(SWin *w)
{
	uint32_t m = 0;
	int i;
	for (i = 0; i < MAX_CLIENTS; i++) {
		if (g_clients[i].active)
			m |= w->masks[i].mask;
	}
	w->all_event_masks = m;
}

static void close_client(int ci);
int  xfbdev_write_all(int fd, const void *buf, size_t len) { return write_all_nb(fd, buf, len); }
void xfbdev_close_client(int ci) { close_client(ci); }
void xfbdev_request_shutdown(void) { g_running = 0; }
Atom xfbdev_intern_atom(const char *name, size_t len, int only_if_exists) { return intern_atom(name, len, only_if_exists); }

SWin *xfbdev_find_win(Window wid) { return find_win(wid); }
SPixmap *xfbdev_find_pixmap(Pixmap pid) { return find_pixmap(pid); }

int xfbdev_drawable_size(Drawable d, uint16_t *w, uint16_t *h, uint8_t *depth)
{
	SWin *win = find_win(d);
	if (win) {
		if (w) *w = win->width;
		if (h) *h = win->height;
		if (depth) *depth = g_scr_bpp;
		return 0;
	}
	{
		SPixmap *pm = find_pixmap(d);
		if (pm) {
			if (w) *w = pm->width;
			if (h) *h = pm->height;
			if (depth) *depth = pm->depth;
			return 0;
		}
	}
	return -1;
}

uint32_t xfbdev_argb_to_pixel(uint8_t r, uint8_t g, uint8_t b, uint8_t depth)
{
	if (depth <= 1)
		return (r | g | b) ? 1u : 0u;
	if (depth == 8)
		return (uint32_t)xfbdev_cmap_nearest(r, g, b);
	if (depth <= 16)
		return (((uint32_t)(r >> 3)) << 11) | (((uint32_t)(g >> 2)) << 5) | ((uint32_t)(b >> 3));
	return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

void xfbdev_pixel_to_argb(uint32_t px, uint8_t depth, uint8_t *a, uint8_t *r, uint8_t *g, uint8_t *b)
{
	if (depth <= 1) {
		uint8_t v = (px & 1u) ? 255u : 0u;
		*a = v; *r = v; *g = v; *b = v;
	} else if (depth == 8) {
		uint32_t c = g_cmap[px & 0xffu];
		*a = (uint8_t)(px & 0xffu);
		*r = (uint8_t)((c >> 16) & 0xffu);
		*g = (uint8_t)((c >> 8) & 0xffu);
		*b = (uint8_t)(c & 0xffu);
	} else if (depth <= 16) {
		uint8_t r5 = (uint8_t)((px >> 11) & 0x1fu);
		uint8_t g6 = (uint8_t)((px >> 5) & 0x3fu);
		uint8_t b5 = (uint8_t)(px & 0x1fu);
		*a = 255u;
		*r = (uint8_t)((r5 << 3) | (r5 >> 2));
		*g = (uint8_t)((g6 << 2) | (g6 >> 4));
		*b = (uint8_t)((b5 << 3) | (b5 >> 2));
	} else {
		*a = (uint8_t)((px >> 24) & 0xffu);
		if (depth == 24) *a = 255u;
		*r = (uint8_t)((px >> 16) & 0xffu);
		*g = (uint8_t)((px >> 8) & 0xffu);
		*b = (uint8_t)(px & 0xffu);
	}
}

static void send_client_pkt(int cli, const void *pkt32)
{
	SClient *c;
	if (cli < 0 || cli >= MAX_CLIENTS || !g_clients[cli].active)
		return;
	c = &g_clients[cli];
	{
		uint8_t buf[32];
		memcpy(buf, pkt32, 32);
		/* Fill sequenceNumber on events/errors/replies */
		wr16(buf + 2, c->seq);
		if (write_all_nb(c->fd, buf, 32) != 0)
			close_client(cli);
	}
}

void xfbdev_send_pkt(int ci, const void *pkt32) { send_client_pkt(ci, pkt32); }

static void send_error_pkt(int ci, uint8_t err_code, uint32_t bad_val,
    uint16_t minor_op, uint8_t major_op)
{
	SClient *c;
	uint8_t buf[32];
	if (ci < 0 || ci >= MAX_CLIENTS || !g_clients[ci].active)
		return;
	c = &g_clients[ci];
	memset(buf, 0, sizeof(buf));
	buf[0] = 0;
	buf[1] = err_code;
	wr16(buf + 2, c->seq);
	wr32(buf + 4, bad_val);
	wr16(buf + 8, minor_op);
	buf[10] = major_op;
	if (write_all_nb(c->fd, buf, 32) != 0)
		close_client(ci);
}

static void send_event_masked(SWin *w, uint32_t mask, const xEvent *ev)
{
	int i;
	if (!w)
		return;
	for (i = 0; i < MAX_CLIENTS; i++) {
		if (g_clients[i].active && (w->masks[i].mask & mask))
			send_client_pkt(i, ev);
	}
}

static void emit_expose(SWin *w, uint16_t x, uint16_t y, uint16_t width, uint16_t height)
{
	xEvent ev;
	if (!w || !win_is_viewable(w))
		return;
	memset(&ev, 0, sizeof(ev));
	ev.type = Expose;
	ev.u.expose.window = w->id;
	ev.u.expose.x = x;
	ev.u.expose.y = y;
	ev.u.expose.width = width ? width : w->width;
	ev.u.expose.height = height ? height : w->height;
	ev.u.expose.count = 0;
	send_event_masked(w, ExposureMask, &ev);
}

static void send_map_notify(SWin *w)
{
	xEvent ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = MapNotify;
	ev.u.mapUnmap.event = w->id;
	ev.u.mapUnmap.window = w->id;
	ev.u.mapUnmap.overrideRedirect = w->override_redirect;
	send_event_masked(w, StructureNotifyMask, &ev);
	if (w->parent) {
		ev.u.mapUnmap.event = w->parent->id;
		send_event_masked(w->parent, SubstructureNotifyMask, &ev);
	}
}

static void send_unmap_notify(SWin *w)
{
	xEvent ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = UnmapNotify;
	ev.u.mapUnmap.event = w->id;
	ev.u.mapUnmap.window = w->id;
	send_event_masked(w, StructureNotifyMask, &ev);
	if (w->parent) {
		ev.u.mapUnmap.event = w->parent->id;
		send_event_masked(w->parent, SubstructureNotifyMask, &ev);
	}
}

static void send_configure_notify(SWin *w)
{
	xEvent ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = ConfigureNotify;
	ev.u.configure.event = w->id;
	ev.u.configure.window = w->id;
	ev.u.configure.x = w->x;
	ev.u.configure.y = w->y;
	ev.u.configure.width = w->width;
	ev.u.configure.height = w->height;
	ev.u.configure.borderWidth = w->border_width;
	ev.u.configure.overrideRedirect = w->override_redirect;
	send_event_masked(w, StructureNotifyMask, &ev);
	if (w->parent) {
		ev.u.configure.event = w->parent->id;
		send_event_masked(w->parent, SubstructureNotifyMask, &ev);
	}
}

/* -------------------------------------------------------------------------
 * Framebuffer & Pixmap Pixel Operations
 * ------------------------------------------------------------------------- */
static uint32_t apply_gc_rop(uint8_t rop, uint32_t src, uint32_t dst)
{
	switch (rop) {
	case GXclear: return 0u;
	case GXand:   return src & dst;
	case GXxor:   return src ^ dst;
	case GXor:    return src | dst;
	case GXset:   return 0xFFFFFFFFu;
	case GXcopy:
	default:      return src;
	}
}

static void fb_put_pixel_raw(int x, int y, uint32_t px)
{
	if (x < 0 || y < 0 || x >= g_scr_w || y >= g_scr_h)
		return;
	if (g_scr_bpp == 32) {
		volatile uint32_t *row = (volatile uint32_t *)(g_fb_ptr + (uint32_t)y * g_scr_pitch);
		row[x] = px;
	} else if (g_scr_bpp == 8) {
		((volatile uint8_t *)g_fb_ptr)[(uint32_t)y * g_scr_pitch + (uint32_t)x] = (uint8_t)px;
	} else {
		volatile uint16_t *row = (volatile uint16_t *)(g_fb_ptr + (uint32_t)y * g_scr_pitch);
		row[x] = (uint16_t)px;
	}
}

static uint32_t fb_get_pixel_raw(int x, int y)
{
	if (x < 0 || y < 0 || x >= g_scr_w || y >= g_scr_h)
		return 0;
	if (g_scr_bpp == 32) {
		volatile const uint32_t *row = (volatile const uint32_t *)(g_fb_ptr + (uint32_t)y * g_scr_pitch);
		return row[x];
	} else if (g_scr_bpp == 8) {
		return ((volatile const uint8_t *)g_fb_ptr)[(uint32_t)y * g_scr_pitch + (uint32_t)x];
	} else {
		volatile const uint16_t *row = (volatile const uint16_t *)(g_fb_ptr + (uint32_t)y * g_scr_pitch);
		return row[x];
	}
}

static int gc_point_clipped(const SGC *gc, int x, int y)
{
	int i;
	if (!gc || !gc->clip_rects || gc->nclip_rects <= 0)
		return 1;
	for (i = 0; i < gc->nclip_rects; i++) {
		int rx = gc->clip_x_org + gc->clip_rects[i].x;
		int ry = gc->clip_y_org + gc->clip_rects[i].y;
		if (x >= rx && y >= ry &&
		    x < rx + (int)gc->clip_rects[i].w &&
		    y < ry + (int)gc->clip_rects[i].h)
			return 1;
	}
	return 0;
}

static uint32_t pm_get_pixel_raw(const SPixmap *pm, int x, int y)
{
	if (!pm || x < 0 || y < 0 || x >= pm->width || y >= pm->height)
		return 0u;
	if (pm->depth <= 1) {
		const uint8_t *row = pm->data + (uint32_t)y * pm->pitch;
		return (row[x >> 3] >> (x & 7)) & 1u;
	}
	if (pm->depth == 8)
		return pm->data[(uint32_t)y * pm->pitch + (uint32_t)x];
	if (pm->depth <= 16)
		return ((const uint16_t *)(pm->data + (uint32_t)y * pm->pitch))[x];
	return ((const uint32_t *)(pm->data + (uint32_t)y * pm->pitch))[x];
}

static void pm_put_pixel_raw(SPixmap *pm, int x, int y, uint32_t val)
{
	if (!pm || x < 0 || y < 0 || x >= pm->width || y >= pm->height)
		return;
	if (pm->depth <= 1) {
		uint8_t *row = pm->data + (uint32_t)y * pm->pitch;
		uint8_t mask = (uint8_t)(1u << (x & 7));
		if (val & 1u) row[x >> 3] |= mask;
		else row[x >> 3] &= (uint8_t)~mask;
	} else if (pm->depth == 8) {
		pm->data[(uint32_t)y * pm->pitch + (uint32_t)x] = (uint8_t)val;
	} else if (pm->depth <= 16) {
		((uint16_t *)(pm->data + (uint32_t)y * pm->pitch))[x] = (uint16_t)val;
	} else {
		((uint32_t *)(pm->data + (uint32_t)y * pm->pitch))[x] = val;
	}
}

static void draw_pixel_target(SWin *w, SPixmap *pm, const SGC *gc, int x, int y, uint32_t val)
{
	uint8_t rop = gc ? gc->func : GXcopy;
	int inc_inf = gc ? (gc->subwindow_mode == IncludeInferiors) : 0;

	if (!gc_point_clipped(gc, x, y))
		return;

	if (pm) {
		if (x < 0 || y < 0 || x >= pm->width || y >= pm->height)
			return;
		if (rop == GXcopy)
			pm_put_pixel_raw(pm, x, y, val);
		else
			pm_put_pixel_raw(pm, x, y, apply_gc_rop(rop, val, pm_get_pixel_raw(pm, x, y)));
		return;
	}
	if (w) {
		int ax, ay, cx0, cy0, cx1, cy1, unobs = 0;
		int sx, sy;
		if (!win_visible_clip(w, &cx0, &cy0, &cx1, &cy1, &unobs))
			return;
		win_abs_origin(w, &ax, &ay);
		sx = ax + x;
		sy = ay + y;
		if (sx < cx0 || sy < cy0 || sx >= cx1 || sy >= cy1)
			return;
		if (!unobs && point_obscured_in_win(w, sx, sy, inc_inf))
			return;
		if (rop == GXcopy)
			fb_put_pixel_raw(sx, sy, val);
		else
			fb_put_pixel_raw(sx, sy, apply_gc_rop(rop, val, fb_get_pixel_raw(sx, sy)));
	}
}

uint32_t xfbdev_drawable_get_argb(Drawable d, int x, int y)
{
	SWin *w = find_win(d);
	uint8_t a = 255, r = 0, g = 0, b = 0;
	if (w) {
		int ax, ay;
		if (x < 0 || y < 0 || x >= w->width || y >= w->height)
			return 0u;
		win_abs_origin(w, &ax, &ay);
		xfbdev_pixel_to_argb(fb_get_pixel_raw(ax + x, ay + y), g_scr_bpp, &a, &r, &g, &b);
		return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
	}
	{
		SPixmap *pm = find_pixmap(d);
		if (pm) {
			uint32_t px = pm_get_pixel_raw(pm, x, y);
			xfbdev_pixel_to_argb(px, pm->depth, &a, &r, &g, &b);
			return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
		}
	}
	return 0u;
}

void xfbdev_drawable_put_argb(Drawable d, int x, int y, uint32_t argb)
{
	uint8_t a = (uint8_t)((argb >> 24) & 0xffu);
	uint8_t r = (uint8_t)((argb >> 16) & 0xffu);
	uint8_t g = (uint8_t)((argb >> 8) & 0xffu);
	uint8_t b = (uint8_t)(argb & 0xffu);
	SWin *w = find_win(d);
	if (w) {
		uint32_t px = xfbdev_argb_to_pixel(r, g, b, g_scr_bpp);
		draw_pixel_target(w, NULL, NULL, x, y, px);
		return;
	}
	{
		SPixmap *pm = find_pixmap(d);
		if (pm) {
			uint32_t px;
			if (pm->depth == 32) px = argb;
			else if (pm->depth == 8) px = (r | g | b) ? xfbdev_argb_to_pixel(r, g, b, 8) : a;
			else px = xfbdev_argb_to_pixel(r, g, b, pm->depth);
			pm_put_pixel_raw(pm, x, y, px);
		}
	}
}

static void fb_fill_span_raw(int sx, int sy, int len, uint32_t color)
{
	if (len <= 0 || sy < 0 || sy >= g_scr_h || !g_fb_ptr)
		return;
	if (sx < 0) {
		len += sx;
		sx = 0;
	}
	if (sx + len > g_scr_w)
		len = g_scr_w - sx;
	if (len <= 0)
		return;
	if (g_scr_bpp == 8) {
		memset(g_fb_ptr + (uint32_t)sy * g_scr_pitch + (uint32_t)sx,
		    (int)(color & 0xffu), (size_t)len);
	} else if (g_scr_bpp == 32) {
		volatile uint32_t *row = (volatile uint32_t *)(g_fb_ptr + (uint32_t)sy * g_scr_pitch) + sx;
		int i;
		for (i = 0; i < len; i++)
			row[i] = color;
	} else {
		volatile uint16_t *row = (volatile uint16_t *)(g_fb_ptr + (uint32_t)sy * g_scr_pitch) + sx;
		uint16_t c16 = (uint16_t)color;
		int i;
		for (i = 0; i < len; i++)
			row[i] = c16;
	}
}

static void fb_fill_rect_unclipped(int rx0, int ry0, int rx1, int ry1, uint32_t color)
{
	int w = rx1 - rx0;
	int h = ry1 - ry0;
	int sy;

	if (w <= 0 || h <= 0)
		return;
#if !defined(__linux__)
	if (!g_mock_mode && (w * h) >= 256) {
		struct pano_fb_fill fl;
		fl.x = (uint16_t)rx0;
		fl.y = (uint16_t)ry0;
		fl.w = (uint16_t)w;
		fl.h = (uint16_t)h;
		fl.color = color;
		if (ioctl(g_fb_fd, FBIO_BLIT_FILL, &fl) == 0)
			return;
	}
#endif
	for (sy = ry0; sy < ry1; sy++)
		fb_fill_span_raw(rx0, sy, w, color);
}

static void fill_rect_target(SWin *w, SPixmap *pm, const SGC *gc,
    int x, int y, int rw, int rh, uint32_t color)
{
	uint8_t rop = gc ? gc->func : GXcopy;
	int inc_inf = gc ? (gc->subwindow_mode == IncludeInferiors) : 0;

	if (rw <= 0 || rh <= 0)
		return;
	if (pm) {
		int x0 = x < 0 ? 0 : x;
		int y0 = y < 0 ? 0 : y;
		int x1 = (x + rw > pm->width) ? pm->width : (x + rw);
		int y1 = (y + rh > pm->height) ? pm->height : (y + rh);
		int py, px;
		for (py = y0; py < y1; py++)
			for (px = x0; px < x1; px++)
				draw_pixel_target(NULL, pm, gc, px, py, color);
		return;
	}
	if (w) {
		int ax, ay, cx0, cy0, cx1, cy1, unobs = 0;
		int rx0, ry0, rx1, ry1;
		if (!win_visible_clip(w, &cx0, &cy0, &cx1, &cy1, &unobs))
			return;
		win_abs_origin(w, &ax, &ay);
		rx0 = ax + x; ry0 = ay + y;
		rx1 = rx0 + rw; ry1 = ry0 + rh;
		if (rx0 < cx0) rx0 = cx0;
		if (ry0 < cy0) ry0 = cy0;
		if (rx1 > cx1) rx1 = cx1;
		if (ry1 > cy1) ry1 = cy1;
		if (rx0 >= rx1 || ry0 >= ry1)
			return;

		if (rop == GXcopy && (!gc || gc->nclip_rects == 0)) {
			SRect obs[MAX_WINDOWS];
			int nobs = unobs ? 0 :
			    collect_obscuring_rects(w, rx0, ry0, rx1, ry1, inc_inf, obs, MAX_WINDOWS);
			if (nobs == 0) {
				fb_fill_rect_unclipped(rx0, ry0, rx1, ry1, color);
				return;
			}
			{
				SRect vis[64], next[64];
				int nvis = 1, nnext, k, j, overflow = 0;
				vis[0].x = (int16_t)rx0;
				vis[0].y = (int16_t)ry0;
				vis[0].w = (uint16_t)(rx1 - rx0);
				vis[0].h = (uint16_t)(ry1 - ry0);

				for (k = 0; k < nobs && !overflow; k++) {
					int ox0 = obs[k].x, oy0 = obs[k].y;
					int ox1 = ox0 + (int)obs[k].w, oy1 = oy0 + (int)obs[k].h;
					nnext = 0;
					for (j = 0; j < nvis; j++) {
						int vx0 = vis[j].x, vy0 = vis[j].y;
						int vx1 = vx0 + (int)vis[j].w, vy1 = vy0 + (int)vis[j].h;
						int ix0, iy0, ix1, iy1;
						if (ox0 >= vx1 || ox1 <= vx0 || oy0 >= vy1 || oy1 <= vy0) {
							if (nnext >= 64) { overflow = 1; break; }
							next[nnext++] = vis[j];
							continue;
						}
						ix0 = (ox0 > vx0) ? ox0 : vx0;
						iy0 = (oy0 > vy0) ? oy0 : vy0;
						ix1 = (ox1 < vx1) ? ox1 : vx1;
						iy1 = (oy1 < vy1) ? oy1 : vy1;
						if (iy0 > vy0) {
							if (nnext >= 64) { overflow = 1; break; }
							next[nnext].x = (int16_t)vx0; next[nnext].y = (int16_t)vy0;
							next[nnext].w = (uint16_t)(vx1 - vx0); next[nnext].h = (uint16_t)(iy0 - vy0);
							nnext++;
						}
						if (iy1 < vy1) {
							if (nnext >= 64) { overflow = 1; break; }
							next[nnext].x = (int16_t)vx0; next[nnext].y = (int16_t)iy1;
							next[nnext].w = (uint16_t)(vx1 - vx0); next[nnext].h = (uint16_t)(vy1 - iy1);
							nnext++;
						}
						if (ix0 > vx0) {
							if (nnext >= 64) { overflow = 1; break; }
							next[nnext].x = (int16_t)vx0; next[nnext].y = (int16_t)iy0;
							next[nnext].w = (uint16_t)(ix0 - vx0); next[nnext].h = (uint16_t)(iy1 - iy0);
							nnext++;
						}
						if (ix1 < vx1) {
							if (nnext >= 64) { overflow = 1; break; }
							next[nnext].x = (int16_t)ix1; next[nnext].y = (int16_t)iy0;
							next[nnext].w = (uint16_t)(vx1 - ix1); next[nnext].h = (uint16_t)(iy1 - iy0);
							nnext++;
						}
					}
					if (!overflow) {
						memcpy(vis, next, (size_t)nnext * sizeof(SRect));
						nvis = nnext;
					}
				}
				if (!overflow) {
					for (j = 0; j < nvis; j++) {
						fb_fill_rect_unclipped(vis[j].x, vis[j].y,
						    vis[j].x + (int)vis[j].w, vis[j].y + (int)vis[j].h, color);
					}
					return;
				}
			}
			{
				int sy;
				for (sy = ry0; sy < ry1; sy++) {
					int sx = rx0;
					while (sx < rx1) {
						int next_x = rx1, skipped = 0;
						int k;
						for (k = 0; k < nobs; k++) {
							int ox0 = obs[k].x, oy0 = obs[k].y;
							int ox1 = ox0 + (int)obs[k].w, oy1 = oy0 + (int)obs[k].h;
							if (sy < oy0 || sy >= oy1)
								continue;
							if (ox0 <= sx && ox1 > sx) {
								sx = ox1;
								skipped = 1;
								break;
							}
							if (ox0 > sx && ox0 < next_x)
								next_x = ox0;
						}
						if (skipped)
							continue;
						if (next_x > sx)
							fb_fill_span_raw(sx, sy, next_x - sx, color);
						sx = next_x;
					}
				}
				return;
			}
		}

		{
			int sy, sx;
			for (sy = ry0; sy < ry1; sy++) {
				for (sx = rx0; sx < rx1; sx++) {
					if (!gc_point_clipped(gc, sx - ax, sy - ay))
						continue;
					if (!unobs && point_obscured_in_win(w, sx, sy, inc_inf))
						continue;
					if (rop == GXcopy)
						fb_put_pixel_raw(sx, sy, color);
					else
						fb_put_pixel_raw(sx, sy, apply_gc_rop(rop, color, fb_get_pixel_raw(sx, sy)));
				}
			}
		}
	}
}

void xfbdev_fill_rect(Drawable d, int x, int y, int rw, int rh, uint32_t color)
{
	SWin *w = find_win(d);
	if (w) {
		fill_rect_target(w, NULL, NULL, x, y, rw, rh, color);
		return;
	}
	{
		SPixmap *pm = find_pixmap(d);
		if (pm)
			fill_rect_target(NULL, pm, NULL, x, y, rw, rh, color);
	}
}

static void draw_line_target(SWin *w, SPixmap *pm, const SGC *gc,
    int x0, int y0, int x1, int y1, uint32_t color)
{
	int dx, sx, dy, sy, err, e2;

	if (w && !pm && (!gc || (gc->func == GXcopy && gc->nclip_rects == 0))) {
		if (y0 == y1) {
			int xlo = (x0 < x1) ? x0 : x1;
			fill_rect_target(w, NULL, gc, xlo, y0, abs(x1 - x0) + 1, 1, color);
			return;
		}
		if (x0 == x1) {
			int ylo = (y0 < y1) ? y0 : y1;
			fill_rect_target(w, NULL, gc, x0, ylo, 1, abs(y1 - y0) + 1, color);
			return;
		}
	}

	dx = abs(x1 - x0); sx = x0 < x1 ? 1 : -1;
	dy = -abs(y1 - y0); sy = y0 < y1 ? 1 : -1;
	err = dx + dy;

	if (w && !pm) {
		int ax, ay, cx0, cy0, cx1, cy1, unobs = 0;
		uint8_t rop = gc ? gc->func : GXcopy;
		int inc_inf = gc ? (gc->subwindow_mode == IncludeInferiors) : 0;
		if (!win_visible_clip(w, &cx0, &cy0, &cx1, &cy1, &unobs))
			return;
		win_abs_origin(w, &ax, &ay);
		for (;;) {
			if (gc_point_clipped(gc, x0, y0)) {
				int px = ax + x0, py = ay + y0;
				if (px >= cx0 && py >= cy0 && px < cx1 && py < cy1 &&
				    (unobs || !point_obscured_in_win(w, px, py, inc_inf))) {
					if (rop == GXcopy)
						fb_put_pixel_raw(px, py, color);
					else
						fb_put_pixel_raw(px, py, apply_gc_rop(rop, color, fb_get_pixel_raw(px, py)));
				}
			}
			if (x0 == x1 && y0 == y1)
				break;
			e2 = 2 * err;
			if (e2 >= dy) { err += dy; x0 += sx; }
			if (e2 <= dx) { err += dx; y0 += sy; }
		}
		return;
	}

	for (;;) {
		draw_pixel_target(w, pm, gc, x0, y0, color);
		if (x0 == x1 && y0 == y1)
			break;
		e2 = 2 * err;
		if (e2 >= dy) { err += dy; x0 += sx; }
		if (e2 <= dx) { err += dx; y0 += sy; }
	}
}

static void draw_win_border_and_bg(SWin *w)
{
	if (!w || !win_is_viewable(w))
		return;
	if (w->border_width > 0) {
		int ax, ay, bx, by, bw = w->border_width;
		int ow = w->width + 2 * bw;
		int oh = w->height + 2 * bw;
		win_abs_origin(w, &ax, &ay);
		bx = ax - bw;
		by = ay - bw;
		/* Draw border in parent's coordinates */
		if (w->parent) {
			SGC bgc;
			int px, py;
			memset(&bgc, 0, sizeof(bgc));
			bgc.func = GXcopy;
			bgc.subwindow_mode = IncludeInferiors;
			win_abs_origin(w->parent, &px, &py);
			fill_rect_target(w->parent, NULL, &bgc, bx - px, by - py, ow, bw, w->border_pixel);
			fill_rect_target(w->parent, NULL, &bgc, bx - px, by - py + oh - bw, ow, bw, w->border_pixel);
			fill_rect_target(w->parent, NULL, &bgc, bx - px, by - py, bw, oh, w->border_pixel);
			fill_rect_target(w->parent, NULL, &bgc, bx - px + ow - bw, by - py, bw, oh, w->border_pixel);
		}
	}
	if (w->has_bg_pixel) {
		SGC bgc;
		memset(&bgc, 0, sizeof(bgc));
		bgc.func = GXcopy;
		fill_rect_target(w, NULL, &bgc, 0, 0, w->width, w->height, w->bg_pixel);
	}
}

static void repaint_tree(SWin *w)
{
	SWin *c;
	if (!w || !win_is_viewable(w))
		return;
	draw_win_border_and_bg(w);
	emit_expose(w, 0, 0, w->width, w->height);
	for (c = w->first_child; c; c = c->next_sib)
		repaint_tree(c);
}

static void copy_area_target(SWin *sw, SPixmap *spm, SWin *dw, SPixmap *dpm, const SGC *gc,
    int sx0, int sy0, int dx0, int dy0, int w, int h)
{
	int ax_s = 0, ay_s = 0, ax_d = 0, ay_d = 0;
	int ydir = 1, xdir = 1;
	int r, c;

	if (w <= 0 || h <= 0)
		return;

#if !defined(__linux__)
	if (!g_mock_mode && sw && dw && sw == dw && (!gc || gc->func == GXcopy)) {
		int cx0, cy0, cx1, cy1, unobs = 0;
		if (win_visible_clip(dw, &cx0, &cy0, &cx1, &cy1, &unobs) && unobs) {
			win_abs_origin(dw, &ax_d, &ay_d);
			if (ax_d + sx0 >= cx0 && ay_d + sy0 >= cy0 &&
			    ax_d + sx0 + w <= cx1 && ay_d + sy0 + h <= cy1 &&
			    ax_d + dx0 >= cx0 && ay_d + dy0 >= cy0 &&
			    ax_d + dx0 + w <= cx1 && ay_d + dy0 + h <= cy1) {
				struct pano_fb_copy cp;
				cp.src_x = (uint16_t)(ax_d + sx0);
				cp.src_y = (uint16_t)(ay_d + sy0);
				cp.dst_x = (uint16_t)(ax_d + dx0);
				cp.dst_y = (uint16_t)(ay_d + dy0);
				cp.w = (uint16_t)w;
				cp.h = (uint16_t)h;
				if (ioctl(g_fb_fd, FBIO_BLIT_COPY, &cp) == 0)
					return;
			}
		}
	}
#endif

	if (sw) win_abs_origin(sw, &ax_s, &ay_s);
	if (dw) win_abs_origin(dw, &ax_d, &ay_d);

	if ((sw && dw && sw == dw) || (spm && dpm && spm == dpm)) {
		if (dy0 > sy0) ydir = -1;
		if (dx0 > sx0) xdir = -1;
	}
	for (r = (ydir > 0 ? 0 : h - 1); (ydir > 0 ? r < h : r >= 0); r += ydir) {
		for (c = (xdir > 0 ? 0 : w - 1); (xdir > 0 ? c < w : c >= 0); c += xdir) {
			uint32_t px = 0;
			if (spm) {
				px = pm_get_pixel_raw(spm, sx0 + c, sy0 + r);
			} else if (sw) {
				px = fb_get_pixel_raw(ax_s + sx0 + c, ay_s + sy0 + r);
			}
			draw_pixel_target(dw, dpm, gc, dx0 + c, dy0 + r, px);
		}
	}
}

/* -------------------------------------------------------------------------
 * Input Mapping (USB HID -> X11) & Routing
 * ------------------------------------------------------------------------- */
static void fill_keymap_table(uint32_t table[248][2])
{
	int kc;
	for (kc = 0; kc < 248; kc++) {
		table[kc][0] = NoSymbol;
		table[kc][1] = NoSymbol;
	}
	/* X11 keycode = 8 + USB HID usage */
	{
		static const char letters[] = "abcdefghijklmnopqrstuvwxyz";
		int i;
		for (i = 0; i < 26; i++) {
			int idx = 4 + i;
			table[idx][0] = (uint32_t)(letters[i]);
			table[idx][1] = (uint32_t)(letters[i] - 'a' + 'A');
		}
		{
			static const char digits[] = "1234567890";
			static const char shifted[] = "!@#$%^&*()";
			for (i = 0; i < 10; i++) {
				int idx = 30 + i;
				table[idx][0] = (uint32_t)digits[i];
				table[idx][1] = (uint32_t)shifted[i];
			}
		}
	}
	table[40][0] = XK_Return;    table[40][1] = XK_Return;
	table[41][0] = XK_Escape;    table[41][1] = XK_Escape;
	table[42][0] = XK_BackSpace; table[42][1] = XK_BackSpace;
	table[43][0] = XK_Tab;       table[43][1] = XK_Tab;
	table[44][0] = XK_space;     table[44][1] = XK_space;
	table[45][0] = '-'; table[45][1] = '_';
	table[46][0] = '='; table[46][1] = '+';
	table[47][0] = '['; table[47][1] = '{';
	table[48][0] = ']'; table[48][1] = '}';
	table[49][0] = '\\'; table[49][1] = '|';
	table[51][0] = ';'; table[51][1] = ':';
	table[52][0] = '\''; table[52][1] = '"';
	table[53][0] = '`'; table[53][1] = '~';
	table[54][0] = ','; table[54][1] = '<';
	table[55][0] = '.'; table[55][1] = '>';
	table[56][0] = '/'; table[56][1] = '?';
	table[57][0] = XK_Caps_Lock;
	for (kc = 58; kc <= 69; kc++) {
		table[kc][0] = (uint32_t)(XK_F1 + (kc - 58));
		table[kc][1] = table[kc][0];
	}
	table[73][0] = XK_Insert;
	table[74][0] = XK_Home;
	table[75][0] = XK_Page_Up;
	table[76][0] = XK_Delete;
	table[77][0] = XK_End;
	table[78][0] = XK_Page_Down;
	table[79][0] = XK_Right;
	table[80][0] = XK_Left;
	table[81][0] = XK_Down;
	table[82][0] = XK_Up;
	table[224][0] = XK_Control_L;
	table[225][0] = XK_Shift_L;
	table[226][0] = XK_Alt_L;
	table[228][0] = XK_Control_R;
	table[229][0] = XK_Shift_R;
	table[230][0] = XK_Alt_R;
}

static SWin *window_at(SWin *root, int sx, int sy)
{
	SWin *c;
	for (c = root->last_child; c; c = c->prev_sib) {
		int ax, ay;
		if (!c->mapped)
			continue;
		win_abs_origin(c, &ax, &ay);
		if (sx >= ax - (int)c->border_width &&
		    sy >= ay - (int)c->border_width &&
		    sx < ax + c->width + (int)c->border_width &&
		    sy < ay + c->height + (int)c->border_width) {
			return window_at(c, sx, sy);
		}
	}
	return root;
}

#if !defined(__linux__)
static void deliver_pointer_event(uint8_t type, uint8_t detail, int sx, int sy, uint16_t state)
{
	xEvent ev;
	SWin *target = window_at(g_root, sx, sy);
	uint32_t mask = (type == MotionNotify) ? PointerMotionMask :
	    ((type == ButtonPress) ? ButtonPressMask : ButtonReleaseMask);
	int i;

	if (type == ButtonPress && g_ptr_grab_cli < 0) {
		/* Check passive grabs from root down to target */
		for (i = 0; i < g_ngrabs; i++) {
			SPassiveGrab *pg = &g_grabs[i];
			SWin *gw = find_win(pg->win);
			if (!gw || !win_is_viewable(gw))
				continue;
			if (pg->button != 0 && pg->button != detail)
				continue;
			if (gw == target || gw == target->parent || gw == g_root) {
				if (pg->modifiers == 0 || (pg->modifiers & state) == pg->modifiers) {
					g_ptr_grab_cli = pg->cli;
					g_ptr_grab_win = pg->win;
					g_ptr_grab_mask = pg->event_mask;
					g_ptr_grab_owner = pg->owner_events;
					g_ptr_grab_passive = 1;
					break;
				}
			}
		}
	}

	if (g_ptr_grab_cli >= 0) {
		SWin *gw = find_win(g_ptr_grab_win);
		if (gw) {
			int ax, ay;
			win_abs_origin(gw, &ax, &ay);
			memset(&ev, 0, sizeof(ev));
			ev.type = type;
			ev.detail = detail;
			ev.u.keyButtonPointer.time = now_ms();
			ev.u.keyButtonPointer.root = g_root->id;
			ev.u.keyButtonPointer.event = gw->id;
			ev.u.keyButtonPointer.child = (target != gw) ? target->id : None;
			ev.u.keyButtonPointer.rootX = (int16_t)sx;
			ev.u.keyButtonPointer.rootY = (int16_t)sy;
			ev.u.keyButtonPointer.eventX = (int16_t)(sx - ax);
			ev.u.keyButtonPointer.eventY = (int16_t)(sy - ay);
			ev.u.keyButtonPointer.state = state;
			ev.u.keyButtonPointer.sameScreen = 1;
			send_client_pkt(g_ptr_grab_cli, &ev);
			if (type == ButtonRelease && g_ptr_grab_passive) {
				g_ptr_grab_cli = -1;
				g_ptr_grab_win = None;
				g_ptr_grab_passive = 0;
			}
			return;
		}
	}

	if (target->id != g_last_enter_win) {
		SWin *oldw = find_win(g_last_enter_win);
		if (oldw && (oldw->all_event_masks & LeaveWindowMask)) {
			memset(&ev, 0, sizeof(ev));
			ev.type = LeaveNotify;
			ev.u.keyButtonPointer.time = now_ms();
			ev.u.keyButtonPointer.root = g_root->id;
			ev.u.keyButtonPointer.event = oldw->id;
			ev.u.keyButtonPointer.rootX = (int16_t)sx;
			ev.u.keyButtonPointer.rootY = (int16_t)sy;
			ev.u.keyButtonPointer.state = state;
			ev.u.keyButtonPointer.sameScreen = 1;
			send_event_masked(oldw, LeaveWindowMask, &ev);
		}
		if (target && (target->all_event_masks & EnterWindowMask)) {
			int ax, ay;
			win_abs_origin(target, &ax, &ay);
			memset(&ev, 0, sizeof(ev));
			ev.type = EnterNotify;
			ev.u.keyButtonPointer.time = now_ms();
			ev.u.keyButtonPointer.root = g_root->id;
			ev.u.keyButtonPointer.event = target->id;
			ev.u.keyButtonPointer.rootX = (int16_t)sx;
			ev.u.keyButtonPointer.rootY = (int16_t)sy;
			ev.u.keyButtonPointer.eventX = (int16_t)(sx - ax);
			ev.u.keyButtonPointer.eventY = (int16_t)(sy - ay);
			ev.u.keyButtonPointer.state = state;
			ev.u.keyButtonPointer.sameScreen = 1;
			send_event_masked(target, EnterWindowMask, &ev);
		}
		g_last_enter_win = target->id;
	}

	{
		SWin *cur = target;
		while (cur) {
			uint32_t eff_mask = mask;
			if (type == MotionNotify && (cur->all_event_masks & ButtonMotionMask) &&
			    (state & (Button1Mask | Button2Mask | Button3Mask))) {
				eff_mask |= ButtonMotionMask | Button1MotionMask;
			}
			if (cur->all_event_masks & eff_mask) {
				int ax, ay;
				win_abs_origin(cur, &ax, &ay);
				memset(&ev, 0, sizeof(ev));
				ev.type = type;
				ev.detail = detail;
				ev.u.keyButtonPointer.time = now_ms();
				ev.u.keyButtonPointer.root = g_root->id;
				ev.u.keyButtonPointer.event = cur->id;
				ev.u.keyButtonPointer.child = (cur == target) ? None : target->id;
				ev.u.keyButtonPointer.rootX = (int16_t)sx;
				ev.u.keyButtonPointer.rootY = (int16_t)sy;
				ev.u.keyButtonPointer.eventX = (int16_t)(sx - ax);
				ev.u.keyButtonPointer.eventY = (int16_t)(sy - ay);
				ev.u.keyButtonPointer.state = state;
				ev.u.keyButtonPointer.sameScreen = 1;
				send_event_masked(cur, eff_mask, &ev);
				break;
			}
			cur = cur->parent;
		}
	}
}

static void poll_kbd_input(void)
{
	struct ukbd_event kev;
	while (g_kbd_fd >= 0 && read(g_kbd_fd, &kev, sizeof(kev)) == (ssize_t)sizeof(kev)) {
		uint16_t state = g_ptr_mods;
		SWin *fw;
		xEvent ev;

		g_kbd_mods = 0;
		if (kev.modifiers & 0x22u) g_kbd_mods |= ShiftMask;
		if (kev.modifiers & 0x11u) g_kbd_mods |= ControlMask;
		if (kev.modifiers & 0x44u) g_kbd_mods |= Mod1Mask;
		state |= g_kbd_mods;

		/* Ctrl+Alt+Backspace resets XDMCP session (or exits with -once / standalone) */
		if (kev.pressed && kev.usage == 42u &&
		    (g_kbd_mods & ControlMask) && (g_kbd_mods & Mod1Mask)) {
			if (xdmcp_client_active() && !xdmcp_client_is_once()) {
				xfbdev_reset_session();
				return;
			}
			g_running = 0;
			return;
		}

		if (g_focus_win == PointerRoot)
			fw = window_at(g_root, g_ptr_x, g_ptr_y);
		else if (g_focus_win == None)
			fw = NULL;
		else
			fw = find_win(g_focus_win);

		while (fw) {
			uint32_t m = kev.pressed ? KeyPressMask : KeyReleaseMask;
			if (fw->all_event_masks & m) {
				int ax, ay;
				win_abs_origin(fw, &ax, &ay);
				memset(&ev, 0, sizeof(ev));
				ev.type = kev.pressed ? KeyPress : KeyRelease;
				ev.detail = (uint8_t)(8u + kev.usage);
				ev.u.keyButtonPointer.time = now_ms();
				ev.u.keyButtonPointer.root = g_root->id;
				ev.u.keyButtonPointer.event = fw->id;
				ev.u.keyButtonPointer.rootX = (int16_t)g_ptr_x;
				ev.u.keyButtonPointer.rootY = (int16_t)g_ptr_y;
				ev.u.keyButtonPointer.eventX = (int16_t)(g_ptr_x - ax);
				ev.u.keyButtonPointer.eventY = (int16_t)(g_ptr_y - ay);
				ev.u.keyButtonPointer.state = state;
				ev.u.keyButtonPointer.sameScreen = 1;
				send_event_masked(fw, m, &ev);
				break;
			}
			fw = fw->parent;
		}
	}
}

static void flush_ptr_motion(int *dirty_move, int *last_sent_x, int *last_sent_y)
{
	if (!*dirty_move)
		return;
	*dirty_move = 0;
	if (g_ptr_x < 0) g_ptr_x = 0;
	if (g_ptr_y < 0) g_ptr_y = 0;
	if (g_ptr_x >= g_scr_w) g_ptr_x = g_scr_w - 1;
	if (g_ptr_y >= g_scr_h) g_ptr_y = g_scr_h - 1;
	if (g_ptr_x != *last_sent_x || g_ptr_y != *last_sent_y) {
		struct pano_fb_cursor_pos cp;
		cp.x = (int16_t)g_ptr_x;
		cp.y = (int16_t)g_ptr_y;
		cp.enable = 1;
		(void)ioctl(g_fb_fd, FBIO_CURSOR_MOVE, &cp);
		*last_sent_x = g_ptr_x;
		*last_sent_y = g_ptr_y;
		deliver_pointer_event(MotionNotify, 0, g_ptr_x, g_ptr_y,
		    g_ptr_mods | g_kbd_mods);
	}
}

static void poll_mouse_input(void)
{
	struct ums_event mev;
	static uint8_t prev_btn = 0;
	int dirty_move = 0;
	int last_sent_x = g_ptr_x, last_sent_y = g_ptr_y;

	while (g_mouse_fd >= 0 && read(g_mouse_fd, &mev, sizeof(mev)) == (ssize_t)sizeof(mev)) {
		uint8_t changed;
		int b;
#ifdef UMS_FLAG_ABS
		if (mev.flags & UMS_FLAG_ABS) {
			g_ptr_x = mev.dx;
			g_ptr_y = mev.dy;
			dirty_move = 1;
		} else
#endif
		if (mev.dx != 0 || mev.dy != 0) {
			g_ptr_x += mev.dx;
			g_ptr_y += mev.dy;
			dirty_move = 1;
		}
		changed = mev.buttons ^ prev_btn;
		if (changed != 0 || mev.dz != 0)
			flush_ptr_motion(&dirty_move, &last_sent_x, &last_sent_y);
		for (b = 0; b < 3; b++) {
			if (changed & (1u << b)) {
				int down = (mev.buttons & (1u << b)) ? 1 : 0;
				uint16_t bmask = (uint16_t)(Button1Mask << b);
				uint8_t xbtn = (uint8_t)(Button1 + b);
				/* Swap USB middle(bit2)/right(bit1) to X11 Button1,Button2,Button3 */
				if (b == 1) xbtn = Button3;
				else if (b == 2) xbtn = Button2;
				if (down) {
					deliver_pointer_event(ButtonPress, xbtn, g_ptr_x, g_ptr_y,
					    g_ptr_mods | g_kbd_mods);
					g_ptr_mods |= bmask;
				} else {
					g_ptr_mods &= (uint16_t)~bmask;
					deliver_pointer_event(ButtonRelease, xbtn, g_ptr_x, g_ptr_y,
					    g_ptr_mods | g_kbd_mods);
				}
			}
		}
		prev_btn = mev.buttons;
		if (mev.dz != 0) {
			uint8_t wbtn = (mev.dz > 0) ? Button4 : Button5;
			deliver_pointer_event(ButtonPress, wbtn, g_ptr_x, g_ptr_y, g_ptr_mods | g_kbd_mods);
			deliver_pointer_event(ButtonRelease, wbtn, g_ptr_x, g_ptr_y, g_ptr_mods | g_kbd_mods);
		}
	}
	flush_ptr_motion(&dirty_move, &last_sent_x, &last_sent_y);
}
#endif

/* -------------------------------------------------------------------------
 * Client Connection & Request Dispatch
 * ------------------------------------------------------------------------- */
static SWin *alloc_win_struct(Window id, int cli)
{
	SWin *w;
	if (g_nwins >= MAX_WINDOWS)
		return NULL;
	w = (SWin *)calloc(1, sizeof(SWin));
	if (!w)
		return NULL;
	w->id = id;
	w->owner_cli = cli;
	g_wins[g_nwins++] = w;
	return w;
}

static void destroy_win_recursive(SWin *w)
{
	int i;
	if (!w || w == g_root)
		return;
	while (w->first_child)
		destroy_win_recursive(w->first_child);
	{
		xEvent ev;
		memset(&ev, 0, sizeof(ev));
		ev.type = DestroyNotify;
		ev.u.mapUnmap.event = w->id;
		ev.u.mapUnmap.window = w->id;
		send_event_masked(w, StructureNotifyMask, &ev);
		if (w->parent) {
			ev.u.mapUnmap.event = w->parent->id;
			send_event_masked(w->parent, SubstructureNotifyMask, &ev);
		}
	}
	win_unlink(w);
	for (i = 0; i < w->nprops; i++)
		free(w->props[i].data);
	if (g_focus_win == w->id)
		g_focus_win = PointerRoot;
	for (i = 0; i < g_nwins; i++) {
		if (g_wins[i] == w) {
			g_wins[i] = g_wins[--g_nwins];
			break;
		}
	}
	free(w);
}

static void close_client(int ci)
{
	int i, active_after = 0;
	SClient *c = &g_clients[ci];
	if (!c->active || c->closing)
		return;
	c->closing = 1;
	c->active = 0;
	if (c->fd >= 0) {
		close(c->fd);
		c->fd = -1;
	}
	free(c->rxbuf);
	c->rxbuf = NULL;
	c->rxlen = c->rxcap = 0;
	if (g_ptr_grab_cli == ci) {
		g_ptr_grab_cli = -1;
		g_ptr_grab_win = None;
	}
	for (i = g_ngrabs - 1; i >= 0; i--) {
		if (g_grabs[i].cli == ci)
			g_grabs[i] = g_grabs[--g_ngrabs];
	}
	for (;;) {
		int found = 0;
		for (i = 0; i < g_nwins; i++) {
			if (g_wins[i]->owner_cli == ci && g_wins[i] != g_root) {
				destroy_win_recursive(g_wins[i]);
				found = 1;
				break;
			}
		}
		if (!found)
			break;
	}
	for (i = g_npixmaps - 1; i >= 0; i--) {
		if (g_pixmaps[i]->owner_cli == ci) {
			free(g_pixmaps[i]->data);
			free(g_pixmaps[i]);
			g_pixmaps[i] = g_pixmaps[--g_npixmaps];
		}
	}
	for (i = g_ngcs - 1; i >= 0; i--) {
		if (g_gcs[i].owner_cli == ci) {
			free(g_gcs[i].clip_rects);
			g_gcs[i].clip_rects = NULL;
			g_gcs[i] = g_gcs[--g_ngcs];
		}
	}
	for (i = 0; i < g_nwins; i++) {
		g_wins[i]->masks[ci].mask = 0;
		win_recalc_mask(g_wins[i]);
	}
	xfbdev_free_client_fonts_cursors(ci);
	xfbdev_render_free_client(ci);
	c->closing = 0;
	repaint_tree(g_root);

	for (i = 0; i < MAX_CLIENTS; i++) {
		if (g_clients[i].active) active_after++;
	}
	if (active_after == 0)
		xdmcp_client_notify_session_closed();
}

void xfbdev_reset_session(void)
{
	int i;
	for (i = 0; i < MAX_CLIENTS; i++) {
		if (g_clients[i].active) {
			SClient *c = &g_clients[i];
			c->active = 0;
			if (c->fd >= 0) { close(c->fd); c->fd = -1; }
			free(c->rxbuf);
			c->rxbuf = NULL;
			c->rxlen = c->rxcap = 0;
		}
	}
	while (g_root && g_root->first_child)
		destroy_win_recursive(g_root->first_child);
	for (i = 0; i < g_npixmaps; i++) {
		free(g_pixmaps[i]->data);
		free(g_pixmaps[i]);
	}
	g_npixmaps = 0;
	for (i = 0; i < g_ngcs; i++)
		free(g_gcs[i].clip_rects);
	g_ngcs = 0;
	g_ngrabs = 0;
	g_nselections = 0;
	g_ptr_grab_cli = -1;
	g_focus_win = PointerRoot;
	xfbdev_reset_fonts_cursors();
	xfbdev_render_reset_all();
	xfbdev_auth_reset_xdmcp();
	if (g_root)
		repaint_tree(g_root);
}

static void send_conn_setup_reply(int ci)
{
	static const char vendor[] = "PanoBSD Xfbdev";
	SClient *c = &g_clients[ci];
	xConnSetupPrefix sp;
	xConnSetup cs;
	xPixmapFormat pf[4];
	xWindowRoot rt;
	xDepth dep;
	xVisualType vis;
	uint8_t wire_depth = (g_scr_bpp == 32) ? 24 : g_scr_bpp;
	size_t vpad = PAD4(sizeof(vendor) - 1);
	size_t total = sizeof(cs) + vpad + sizeof(pf) + sizeof(rt) + sizeof(dep) + sizeof(vis);
	uint8_t *buf = (uint8_t *)calloc(1, sizeof(sp) + total);
	uint8_t *p;

	if (!buf) { close_client(ci); return; }
	sp.success = 1;
	sp.lengthReason = 0;
	sp.majorVersion = X_PROTOCOL;
	sp.minorVersion = X_PROTOCOL_REVISION;
	sp.length = (uint16_t)(total / 4u);

	memset(&cs, 0, sizeof(cs));
	cs.release = 11000;
	cs.ridBase = c->rid_base;
	cs.ridMask = 0x001FFFFFu;
	cs.motionBufferSize = 256;
	cs.nbytesVendor = (uint16_t)(sizeof(vendor) - 1);
	cs.maxRequestSize = 65535;
	cs.numRoots = 1;
	cs.numFormats = 4;
	cs.imageByteOrder = LSBFirst;
	cs.bitmapBitOrder = LSBFirst;
	cs.bitmapScanlineUnit = 32;
	cs.bitmapScanlinePad = 32;
	cs.minKeyCode = 8;
	cs.maxKeyCode = 255;

	memset(pf, 0, sizeof(pf));
	pf[0].depth = 1;  pf[0].bitsPerPixel = 1;  pf[0].scanLinePad = 32;
	pf[1].depth = 8;  pf[1].bitsPerPixel = 8;  pf[1].scanLinePad = 32;
	pf[2].depth = 16; pf[2].bitsPerPixel = 16; pf[2].scanLinePad = 32;
	pf[3].depth = 24; pf[3].bitsPerPixel = 32; pf[3].scanLinePad = 32;

	memset(&rt, 0, sizeof(rt));
	rt.windowId = g_root->id;
	rt.defaultColormap = 0x20u;
	rt.whitePixel = white_pixel();
	rt.blackPixel = 0u;
	rt.currentInputMask = g_root->all_event_masks;
	rt.pixWidth = g_scr_w;
	rt.pixHeight = g_scr_h;
	rt.mmWidth = (uint16_t)(g_scr_w / 4);
	rt.mmHeight = (uint16_t)(g_scr_h / 4);
	rt.minInstalledMaps = 1;
	rt.maxInstalledMaps = 1;
	rt.rootVisualID = 0x21u;
	rt.rootDepth = wire_depth;
	rt.nDepths = 1;

	memset(&dep, 0, sizeof(dep));
	dep.depth = wire_depth;
	dep.nVisuals = 1;

	memset(&vis, 0, sizeof(vis));
	vis.visualID = 0x21u;
	if (g_scr_bpp == 8) {
		vis.c_class = PseudoColor;
		vis.bitsPerRGB = 8;
		vis.colormapEntries = 256;
		vis.redMask   = 0u;
		vis.greenMask = 0u;
		vis.blueMask  = 0u;
	} else {
		vis.c_class = TrueColor;
		vis.bitsPerRGB = (g_scr_bpp == 32) ? 8 : 6;
		vis.colormapEntries = (g_scr_bpp == 32) ? 256 : 64;
		vis.redMask   = (g_scr_bpp == 32) ? 0x00FF0000u : 0xF800u;
		vis.greenMask = (g_scr_bpp == 32) ? 0x0000FF00u : 0x07E0u;
		vis.blueMask  = (g_scr_bpp == 32) ? 0x000000FFu : 0x001Fu;
	}

	p = buf;
	memcpy(p, &sp, sizeof(sp)); p += sizeof(sp);
	memcpy(p, &cs, sizeof(cs)); p += sizeof(cs);
	memcpy(p, vendor, sizeof(vendor) - 1); p += vpad;
	memcpy(p, pf, sizeof(pf)); p += sizeof(pf);
	memcpy(p, &rt, sizeof(rt)); p += sizeof(rt);
	memcpy(p, &dep, sizeof(dep)); p += sizeof(dep);
	memcpy(p, &vis, sizeof(vis));

	if (write_all_nb(c->fd, buf, sizeof(sp) + total) != 0)
		close_client(ci);
	free(buf);
}

static void handle_randr_req(int ci, const uint8_t *req, size_t len)
{
	uint8_t sub = req[1];
	uint8_t rep[32];
	memset(rep, 0, sizeof(rep));
	rep[0] = 1;

	switch (sub) {
	case X_RRQueryVersion:
		wr16(rep + 8, RANDR_MAJOR);
		wr16(rep + 12, 1);
		send_client_pkt(ci, rep);
		break;

	case X_RRGetScreenInfo: {
		uint8_t ext[NUM_MODES * 8];
		int nmodes = g_mock_mode ? NUM_MODES : 1;
		int i;
		rep[1] = RR_Rotate_0;
		wr32(rep + 4, (uint32_t)(nmodes * 2));
		wr16(rep + 8, (uint16_t)nmodes);
		wr16(rep + 10, (uint16_t)g_cur_mode_idx);
		for (i = 0; i < nmodes; i++) {
			uint8_t *e = ext + i * 8;
			wr16(e + 0, k_modes[i].width);
			wr16(e + 2, k_modes[i].height);
			wr16(e + 4, (uint16_t)(k_modes[i].width / 4));
			wr16(e + 6, (uint16_t)(k_modes[i].height / 4));
		}
		send_client_pkt(ci, rep);
		if (g_clients[ci].active && write_all_nb(g_clients[ci].fd, ext, (size_t)nmodes * 8u) != 0)
			close_client(ci);
		break;
	}

	case X_RRSetScreenConfig: {
		int size_idx = (len >= 10) ? rd16(req + 8) : -1;
		int rc = apply_display_mode(size_idx);
		if (rc == 0) {
			xEvent sev;
			int k;
			g_root->width = g_scr_w;
			g_root->height = g_scr_h;
			rep[1] = 0;
			send_client_pkt(ci, rep);
			repaint_tree(g_root);
			send_configure_notify(g_root);

			memset(&sev, 0, sizeof(sev));
			sev.type = PANO_RANDR_EVENT_BASE + RRScreenChangeNotify;
			sev.u.rrScreenChange.rotation = RR_Rotate_0;
			sev.u.rrScreenChange.timestamp = now_ms();
			sev.u.rrScreenChange.configTimestamp = sev.u.rrScreenChange.timestamp;
			sev.u.rrScreenChange.root = g_root->id;
			sev.u.rrScreenChange.window = g_root->id;
			sev.u.rrScreenChange.sizeID = (uint16_t)size_idx;
			sev.u.rrScreenChange.widthInPixels = g_scr_w;
			sev.u.rrScreenChange.heightInPixels = g_scr_h;
			sev.u.rrScreenChange.widthInMillimeters = (uint16_t)(g_scr_w / 4);
			sev.u.rrScreenChange.heightInMillimeters = (uint16_t)(g_scr_h / 4);
			for (k = 0; k < MAX_CLIENTS; k++) {
				if (g_clients[k].active && (g_clients[k].rr_mask & RRScreenChangeNotifyMask)) {
					sev.u.rrScreenChange.window = g_clients[k].rr_win ? g_clients[k].rr_win : g_root->id;
					send_client_pkt(k, &sev);
				}
			}
		} else {
			rep[1] = 1;
			send_client_pkt(ci, rep);
		}
		break;
	}

	case X_RRSelectInput:
		if (len >= 10) {
			g_clients[ci].rr_win = rd32(req + 4);
			g_clients[ci].rr_mask = rd16(req + 8);
		}
		break;

	default:
		send_error_pkt(ci, 1 /* BadRequest */, 0, sub, PANO_RANDR_OPCODE);
		break;
	}
}

static void apply_win_attrs(SWin *w, int ci, uint32_t vmask, const uint32_t *vals, int avail)
{
	int bit, vi = 0;
	for (bit = 0; bit < 15 && vi < avail; bit++) {
		if (!(vmask & (1u << bit)))
			continue;
		switch (bit) {
		case 1:  w->bg_pixel = vals[vi]; w->has_bg_pixel = 1; break;
		case 3:  w->border_pixel = vals[vi]; break;
		case 9:  w->override_redirect = vals[vi] ? 1 : 0; break;
		case 11: w->masks[ci].cli = ci; w->masks[ci].mask = vals[vi]; break;
		case 14: w->cursor = vals[vi]; break;
		default: break;
		}
		vi++;
	}
}

static void apply_gc_attrs(SGC *gc, uint32_t vmask, const uint32_t *vals, int avail)
{
	int bit, vi = 0;
	for (bit = 0; bit < 23 && vi < avail; bit++) {
		if (!(vmask & (1u << bit)))
			continue;
		switch (bit) {
		case 0:  gc->func = (uint8_t)vals[vi]; break;
		case 2:  gc->fg = vals[vi]; break;
		case 3:  gc->bg = vals[vi]; break;
		case 4:  gc->lw = (uint16_t)vals[vi]; break;
		case 14: gc->font = vals[vi]; break;
		case 15: gc->subwindow_mode = (uint8_t)vals[vi]; break;
		default: break;
		}
		vi++;
	}
}

static void draw_font_glyphs16(SWin *w, SPixmap *pm, const SGC *gc,
    Font fid, int x, int y, const uint16_t *chars, int nchars, int draw_bg)
{
	XFontObj *f = xfbdev_font_resolve(fid);
	int cx = x, i, total_w = 0;
	int fast8 = 0, ax = 0, ay = 0, cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0, unobs = 0;

	if (nchars <= 0)
		return;
	for (i = 0; i < nchars; i++) {
		const XFontGlyph *g = xfont_get_glyph(f, chars[i]);
		total_w += g ? g->width : FONT_W;
	}
	if (draw_bg && f && total_w > 0) {
		fill_rect_target(w, pm, gc, x, y - f->ascent,
		    total_w, f->ascent + f->descent, gc->bg);
	}
	if (w && !pm && g_scr_bpp == 8 && g_fb_ptr &&
	    (!gc || (gc->func == GXcopy && gc->nclip_rects == 0)) &&
	    win_visible_clip(w, &cx0, &cy0, &cx1, &cy1, &unobs)) {
		int inc_inf = gc ? (gc->subwindow_mode == IncludeInferiors) : 0;
		win_abs_origin(w, &ax, &ay);
		if (unobs) {
			fast8 = 1;
		} else if (f) {
			int bx0 = ax + x, by0 = ay + y - (int)f->ascent;
			int bx1 = bx0 + total_w, by1 = ay + y + (int)f->descent;
			if (bx0 < cx0) bx0 = cx0;
			if (by0 < cy0) by0 = cy0;
			if (bx1 > cx1) bx1 = cx1;
			if (by1 > cy1) by1 = cy1;
			if (!win_rect_obscured(w, bx0, by0, bx1, by1, inc_inf))
				fast8 = 1;
		}
	}
	for (i = 0; i < nchars; i++) {
		const XFontGlyph *g = xfont_get_glyph(f, chars[i]);
		if (g && g->bitmap) {
			int gx0 = cx + g->lbearing;
			int gy0 = y - g->ascent;
			uint16_t ry, rx;
			if (fast8) {
				int sx0 = ax + gx0, sy0 = ay + gy0;
				uint8_t fg8 = (uint8_t)gc->fg;
				volatile uint8_t *fb = (volatile uint8_t *)g_fb_ptr;
				for (ry = 0; ry < g->bmp_h; ry++) {
					int sy = sy0 + (int)ry;
					const uint8_t *row;
					volatile uint8_t *drow;
					if (sy < cy0 || sy >= cy1)
						continue;
					row = g->bitmap + (size_t)ry * g->stride;
					drow = fb + (uint32_t)sy * g_scr_pitch;
					for (rx = 0; rx < g->bmp_w; rx++) {
						int sx = sx0 + (int)rx;
						if (sx >= cx0 && sx < cx1 &&
						    (row[rx >> 3] & (0x80u >> (rx & 7u)))) {
							drow[sx] = fg8;
						}
					}
				}
			} else {
				for (ry = 0; ry < g->bmp_h; ry++) {
					const uint8_t *row = g->bitmap + (size_t)ry * g->stride;
					for (rx = 0; rx < g->bmp_w; rx++) {
						if (row[rx >> 3] & (0x80u >> (rx & 7u)))
							draw_pixel_target(w, pm, gc, gx0 + rx, gy0 + ry, gc->fg);
					}
				}
			}
		}
		cx += g ? g->width : FONT_W;
	}
}

static void handle_request(int ci, const uint8_t *req, size_t len)
{
	uint8_t op = req[0];
	uint8_t rep[32];
	SClient *c = &g_clients[ci];
	c->seq++;

	switch (op) {
	case X_CreateWindow: {
		Window wid = rd32(req + 4), pid = rd32(req + 8);
		SWin *pw = find_win(pid), *nw;
		uint32_t vmask = rd32(req + 28);
		const uint32_t *vals = (const uint32_t *)(req + 32);
		int avail = (int)((len - 32u) / 4u);

		if (!pw || !(nw = alloc_win_struct(wid, ci)))
			break;
		nw->x = rds16(req + 12);
		nw->y = rds16(req + 14);
		nw->width = rd16(req + 16);
		nw->height = rd16(req + 18);
		nw->border_width = rd16(req + 20);
		if (nw->width == 0) nw->width = 1;
		if (nw->height == 0) nw->height = 1;
		apply_win_attrs(nw, ci, vmask, vals, avail);
		win_recalc_mask(nw);
		win_link_top(nw, pw);
		{
			xEvent ev;
			memset(&ev, 0, sizeof(ev));
			ev.type = CreateNotify;
			ev.u.w32[0] = pid;
			ev.u.w32[1] = wid;
			send_event_masked(pw, SubstructureNotifyMask, &ev);
		}
		break;
	}

	case X_ChangeWindowAttributes: {
		SWin *w = find_win(rd32(req + 4));
		uint32_t vmask = rd32(req + 8);
		const uint32_t *vals = (const uint32_t *)(req + 12);
		int avail = (int)((len - 12u) / 4u);
		if (!w) break;
		apply_win_attrs(w, ci, vmask, vals, avail);
		win_recalc_mask(w);
		break;
	}

	case X_GetWindowAttributes: {
		SWin *w = find_win(rd32(req + 4));
		uint8_t extra[12];
		memset(rep, 0, sizeof(rep));
		memset(extra, 0, sizeof(extra));
		rep[0] = 1;
		rep[1] = 0;
		wr32(rep + 4, 3u);
		wr32(rep + 8, 0x21u);
		wr16(rep + 12, InputOutput);
		rep[15] = 1; /* NorthWestGravity */
		rep[25] = 1; /* mapInstalled */
		if (w) {
			rep[26] = w->mapped ? IsViewable : IsUnmapped;
			rep[27] = w->override_redirect;
			wr32(rep + 28, 0x20u);
			wr32(extra + 0, w->all_event_masks);
			wr32(extra + 4, w->masks[ci].mask);
		} else {
			wr32(rep + 28, 0x20u);
		}
		send_client_pkt(ci, rep);
		if (c->active && write_all_nb(c->fd, extra, sizeof(extra)) != 0)
			close_client(ci);
		break;
	}

	case X_DestroyWindow: {
		SWin *w = find_win(rd32(req + 4));
		if (w && w != g_root) {
			int was_vis = win_is_viewable(w);
			destroy_win_recursive(w);
			if (was_vis) repaint_tree(g_root);
		}
		break;
	}

	case X_ReparentWindow: {
		SWin *w = find_win(rd32(req + 4)), *np = find_win(rd32(req + 8));
		if (w && np && w != g_root && w != np) {
			int was_vis = win_is_viewable(w);
			win_unlink(w);
			win_link_top(w, np);
			w->x = rds16(req + 12);
			w->y = rds16(req + 14);
			{
				xEvent ev;
				memset(&ev, 0, sizeof(ev));
				ev.type = ReparentNotify;
				ev.u.reparent.event = w->id;
				ev.u.reparent.window = w->id;
				ev.u.reparent.parent = np->id;
				ev.u.reparent.x = w->x;
				ev.u.reparent.y = w->y;
				send_event_masked(w, StructureNotifyMask, &ev);
				ev.u.reparent.event = np->id;
				send_event_masked(np, SubstructureNotifyMask, &ev);
			}
			if (was_vis) repaint_tree(g_root);
		}
		break;
	}

	case X_MapWindow: {
		SWin *w = find_win(rd32(req + 4));
		if (!w || w == g_root || w->mapped) break;
		if (w->parent && !w->override_redirect &&
		    (w->parent->all_event_masks & SubstructureRedirectMask) &&
		    !(w->parent->masks[ci].mask & SubstructureRedirectMask)) {
			xEvent ev;
			memset(&ev, 0, sizeof(ev));
			ev.type = MapRequest;
			ev.u.mapRequest.parent = w->parent->id;
			ev.u.mapRequest.window = w->id;
			send_event_masked(w->parent, SubstructureRedirectMask, &ev);
			break;
		}
		w->mapped = 1;
		send_map_notify(w);
		repaint_tree(w);
		break;
	}

	case X_MapSubwindows: {
		SWin *w = find_win(rd32(req + 4)), *ch;
		if (!w) break;
		for (ch = w->first_child; ch; ch = ch->next_sib) {
			if (!ch->mapped) {
				ch->mapped = 1;
				send_map_notify(ch);
				repaint_tree(ch);
			}
		}
		break;
	}

	case X_UnmapWindow: {
		SWin *w = find_win(rd32(req + 4));
		if (w && w != g_root && w->mapped) {
			w->mapped = 0;
			send_unmap_notify(w);
			repaint_tree(g_root);
		}
		break;
	}

	case X_ConfigureWindow: {
		SWin *w = find_win(rd32(req + 4));
		uint16_t mask = rd16(req + 8);
		const uint32_t *vals = (const uint32_t *)(req + 12);
		int vi = 0, avail = (int)((len - 12u) / 4u);
		int nx, ny, nw, nh, nbw, sm = -1;
		Window sib = None;
		if (!w || w == g_root) break;
		nx = w->x; ny = w->y; nw = w->width; nh = w->height; nbw = w->border_width;
		if ((mask & CWX) && vi < avail) nx = (int)(int32_t)vals[vi++];
		if ((mask & CWY) && vi < avail) ny = (int)(int32_t)vals[vi++];
		if ((mask & CWWidth) && vi < avail) nw = (int)vals[vi++];
		if ((mask & CWHeight) && vi < avail) nh = (int)vals[vi++];
		if ((mask & CWBorderWidth) && vi < avail) nbw = (int)vals[vi++];
		if ((mask & CWSibling) && vi < avail) sib = vals[vi++];
		if ((mask & CWStackMode) && vi < avail) sm = (int)vals[vi++];

		if (w->parent && !w->override_redirect &&
		    (w->parent->all_event_masks & SubstructureRedirectMask) &&
		    !(w->parent->masks[ci].mask & SubstructureRedirectMask)) {
			xEvent ev;
			memset(&ev, 0, sizeof(ev));
			ev.type = ConfigureRequest;
			ev.detail = (uint8_t)(sm >= 0 ? sm : Above);
			ev.u.configureRequest.parent = w->parent->id;
			ev.u.configureRequest.window = w->id;
			ev.u.configureRequest.x = (int16_t)nx;
			ev.u.configureRequest.y = (int16_t)ny;
			ev.u.configureRequest.width = (uint16_t)nw;
			ev.u.configureRequest.height = (uint16_t)nh;
			ev.u.configureRequest.borderWidth = (uint16_t)nbw;
			ev.u.configureRequest.valueMask = mask;
			ev.u.configureRequest.sibling = sib;
			send_event_masked(w->parent, SubstructureRedirectMask, &ev);
			break;
		}
		{
			int geom_changed;
			int stack_changed = 0;
			int raised_only = 0;
			nw = nw > 0 ? nw : 1;
			nh = nh > 0 ? nh : 1;
			geom_changed = (nx != (int)w->x || ny != (int)w->y ||
			    nw != (int)w->width || nh != (int)w->height ||
			    nbw != (int)w->border_width);
			w->x = (int16_t)nx;
			w->y = (int16_t)ny;
			w->width = (uint16_t)nw;
			w->height = (uint16_t)nh;
			w->border_width = (uint16_t)nbw;
			if ((mask & CWStackMode) && w->parent) {
				SWin *p = w->parent;
				if (sm == Below) {
					if (w != p->first_child) {
						win_unlink(w);
						win_link_bottom(w, p);
						stack_changed = 1;
					}
				} else {
					if (w != p->last_child) {
						win_unlink(w);
						win_link_top(w, p);
						stack_changed = 1;
						raised_only = 1;
					}
				}
			}
			send_configure_notify(w);
			if (win_is_viewable(w)) {
				if (geom_changed || (stack_changed && !raised_only))
					repaint_tree(g_root);
				else if (stack_changed && raised_only)
					repaint_tree(w);
			}
		}
		break;
	}

	case X_GetGeometry: {
		Drawable d = rd32(req + 4);
		SWin *w = find_win(d);
		SPixmap *pm = w ? NULL : find_pixmap(d);
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		rep[1] = (g_scr_bpp == 32) ? 24 : g_scr_bpp;
		wr32(rep + 8, g_root->id);
		if (w) {
			wr16(rep + 12, (uint16_t)w->x);
			wr16(rep + 14, (uint16_t)w->y);
			wr16(rep + 16, w->width);
			wr16(rep + 18, w->height);
			wr16(rep + 20, w->border_width);
		} else if (pm) {
			rep[1] = pm->depth;
			wr16(rep + 16, pm->width);
			wr16(rep + 18, pm->height);
		}
		send_client_pkt(ci, rep);
		break;
	}

	case X_QueryTree: {
		SWin *w = find_win(rd32(req + 4)), *ch;
		Window cids[MAX_WINDOWS];
		int nc = 0;
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		if (w) {
			for (ch = w->first_child; ch && nc < MAX_WINDOWS; ch = ch->next_sib)
				cids[nc++] = ch->id;
			wr32(rep + 4, (uint32_t)nc);
			wr32(rep + 8, g_root->id);
			wr32(rep + 12, w->parent ? w->parent->id : None);
			wr16(rep + 16, (uint16_t)nc);
		}
		send_client_pkt(ci, rep);
		if (nc > 0 && c->active && write_all_nb(c->fd, cids, (size_t)nc * 4u) != 0)
			close_client(ci);
		break;
	}

	case X_InternAtom: {
		uint16_t nlen = rd16(req + 4);
		Atom a = None;
		if (8u + nlen <= len)
			a = intern_atom((const char *)(req + 8), nlen, req[1]);
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		wr32(rep + 8, a);
		send_client_pkt(ci, rep);
		break;
	}

	case X_GetAtomName: {
		Atom a = rd32(req + 4);
		if (a == 0 || a >= (Atom)g_natoms || !g_atoms[a]) {
			send_error_pkt(ci, BadAtom, (uint32_t)a, 0, X_GetAtomName);
			break;
		}
		{
			const char *s = g_atoms[a];
			size_t n = strlen(s);
			size_t pad = PAD4(n);
			uint8_t *buf = (uint8_t *)calloc(1, pad ? pad : 1u);
			memset(rep, 0, sizeof(rep));
			rep[0] = 1;
			wr32(rep + 4, (uint32_t)(pad / 4u));
			wr16(rep + 8, (uint16_t)n);
			send_client_pkt(ci, rep);
			if (pad > 0 && buf && c->active) {
				memcpy(buf, s, n);
				if (write_all_nb(c->fd, buf, pad) != 0)
					close_client(ci);
			}
			free(buf);
		}
		break;
	}

	case X_ChangeProperty: {
		SWin *w = find_win(rd32(req + 4));
		Atom prop = rd32(req + 8), type = rd32(req + 12);
		uint8_t fmt = req[16];
		uint32_t nitems = rd32(req + 20);
		size_t unit = (fmt == 32) ? 4u : ((fmt == 16) ? 2u : 1u);
		size_t bytes = (size_t)nitems * unit;
		if (w && 24u + bytes <= len) {
			WinProp *wp = NULL;
			int i;
			for (i = 0; i < w->nprops; i++) {
				if (w->props[i].prop == prop) { wp = &w->props[i]; break; }
			}
			if (!wp && w->nprops < MAX_PROPS_WIN) {
				wp = &w->props[w->nprops++];
				wp->prop = prop;
			}
			if (wp) {
				free(wp->data);
				wp->type = type;
				wp->format = fmt;
				wp->nitems = nitems;
				wp->data = bytes ? (uint8_t *)malloc(bytes) : NULL;
				if (wp->data && bytes)
					memcpy(wp->data, req + 24, bytes);
				{
					xEvent ev;
					memset(&ev, 0, sizeof(ev));
					ev.type = PropertyNotify;
					ev.u.property.window = w->id;
					ev.u.property.atom = prop;
					ev.u.property.time = now_ms();
					send_event_masked(w, PropertyChangeMask, &ev);
				}
			}
		}
		break;
	}

	case X_DeleteProperty: {
		SWin *w = find_win(rd32(req + 4));
		Atom prop = rd32(req + 8);
		int i;
		if (!w) break;
		for (i = 0; i < w->nprops; i++) {
			if (w->props[i].prop == prop) {
				free(w->props[i].data);
				w->props[i] = w->props[--w->nprops];
				break;
			}
		}
		break;
	}

	case X_GetProperty: {
		SWin *w = find_win(rd32(req + 4));
		Atom prop = rd32(req + 8);
		WinProp *wp = NULL;
		int i;
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		if (w) {
			for (i = 0; i < w->nprops; i++) {
				if (w->props[i].prop == prop) { wp = &w->props[i]; break; }
			}
		}
		if (wp) {
			size_t unit = (wp->format == 32) ? 4u : ((wp->format == 16) ? 2u : 1u);
			size_t bytes = (size_t)wp->nitems * unit;
			size_t pad = PAD4(bytes);
			uint8_t *buf = pad ? (uint8_t *)calloc(1, pad) : NULL;
			rep[1] = wp->format;
			wr32(rep + 4, (uint32_t)(pad / 4u));
			wr32(rep + 8, wp->type);
			wr32(rep + 16, wp->nitems);
			send_client_pkt(ci, rep);
			if (pad > 0 && buf && c->active) {
				if (wp->data) memcpy(buf, wp->data, bytes);
				if (write_all_nb(c->fd, buf, pad) != 0)
					close_client(ci);
			}
			free(buf);
		} else {
			send_client_pkt(ci, rep);
		}
		break;
	}

	case X_ListProperties: {
		SWin *w = find_win(rd32(req + 4));
		int np = w ? w->nprops : 0;
		Atom *atoms = np > 0 ? (Atom *)calloc((size_t)np, sizeof(Atom)) : NULL;
		int i;
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		if (w && atoms) {
			for (i = 0; i < np; i++)
				atoms[i] = w->props[i].prop;
			wr32(rep + 4, (uint32_t)np);
			wr16(rep + 8, (uint16_t)np);
		}
		send_client_pkt(ci, rep);
		if (np > 0 && atoms && c->active &&
		    write_all_nb(c->fd, atoms, (size_t)np * 4u) != 0)
			close_client(ci);
		free(atoms);
		break;
	}

	case X_SetSelectionOwner: {
		Window own = rd32(req + 4);
		Atom sel = rd32(req + 8);
		uint32_t tm = rd32(req + 12);
		int i, slot = -1;
		for (i = 0; i < g_nselections; i++) {
			if (g_selections[i].selection == sel) { slot = i; break; }
		}
		if (slot < 0 && g_nselections < MAX_SELECTIONS) {
			slot = g_nselections++;
			g_selections[slot].selection = sel;
		}
		if (slot >= 0) {
			g_selections[slot].owner = own;
			g_selections[slot].time = tm ? tm : now_ms();
		}
		break;
	}

	case X_GetSelectionOwner: {
		Atom sel = rd32(req + 4);
		Window own = None;
		int i;
		for (i = 0; i < g_nselections; i++) {
			if (g_selections[i].selection == sel) { own = g_selections[i].owner; break; }
		}
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		wr32(rep + 8, own);
		send_client_pkt(ci, rep);
		break;
	}

	case X_ConvertSelection: {
		Window reqw = rd32(req + 4);
		Atom sel = rd32(req + 8), tgt = rd32(req + 12), prop = rd32(req + 16);
		uint32_t tm = rd32(req + 20);
		Window own = None;
		int i;
		for (i = 0; i < g_nselections; i++) {
			if (g_selections[i].selection == sel) { own = g_selections[i].owner; break; }
		}
		if (own != None) {
			SWin *ow = find_win(own);
			if (ow && ow->owner_cli >= 0) {
				xEvent sev;
				memset(&sev, 0, sizeof(sev));
				sev.type = SelectionRequest;
				sev.u.w32[0] = tm;
				sev.u.w32[1] = own;
				sev.u.w32[2] = reqw;
				sev.u.w32[3] = sel;
				sev.u.w32[4] = tgt;
				sev.u.w32[5] = prop;
				send_client_pkt(ow->owner_cli, &sev);
			}
		} else {
			SWin *rw = find_win(reqw);
			if (rw && rw->owner_cli >= 0) {
				xEvent snev;
				memset(&snev, 0, sizeof(snev));
				snev.type = SelectionNotify;
				snev.u.w32[0] = tm;
				snev.u.w32[1] = reqw;
				snev.u.w32[2] = sel;
				snev.u.w32[3] = tgt;
				snev.u.w32[4] = None;
				send_client_pkt(rw->owner_cli, &snev);
			}
		}
		break;
	}

	case X_SendEvent: {
		Window twid = rd32(req + 4);
		uint32_t emask = rd32(req + 8);
		SWin *tw = find_win(twid);
		xEvent ev;
		if (tw && len >= 44) {
			memcpy(&ev, req + 12, 32);
			ev.type |= 0x80u;
			send_event_masked(tw, emask ? emask : 0xFFFFFFFFu, &ev);
		}
		break;
	}

	case X_GrabPointer: {
		Window gw = rd32(req + 4);
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		if (g_ptr_grab_cli >= 0 && g_ptr_grab_cli != ci) {
			rep[1] = AlreadyGrabbed;
		} else {
			g_ptr_grab_cli = ci;
			g_ptr_grab_win = gw;
			g_ptr_grab_mask = rd16(req + 8);
			g_ptr_grab_owner = req[1];
			g_ptr_grab_passive = 0;
			rep[1] = GrabSuccess;
		}
		send_client_pkt(ci, rep);
		break;
	}

	case X_UngrabPointer:
		if (g_ptr_grab_cli == ci) {
			g_ptr_grab_cli = -1;
			g_ptr_grab_win = None;
			g_ptr_grab_passive = 0;
		}
		break;

	case X_GrabButton:
		if (g_ngrabs < MAX_GRABS) {
			SPassiveGrab *pg = &g_grabs[g_ngrabs++];
			pg->cli = ci;
			pg->win = rd32(req + 4);
			pg->event_mask = rd16(req + 8);
			pg->owner_events = req[1];
			pg->button = req[20];
			pg->modifiers = rd16(req + 22);
		}
		break;

	case X_UngrabButton: {
		Window gw = rd32(req + 4);
		uint8_t btn = req[1];
		uint16_t mods = rd16(req + 8);
		int i;
		for (i = g_ngrabs - 1; i >= 0; i--) {
			if (g_grabs[i].cli == ci && g_grabs[i].win == gw &&
			    g_grabs[i].button == btn && g_grabs[i].modifiers == mods)
				g_grabs[i] = g_grabs[--g_ngrabs];
		}
		break;
	}

	case X_GrabKeyboard:
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		rep[1] = GrabSuccess;
		send_client_pkt(ci, rep);
		break;

	case X_UngrabKeyboard:
	case X_GrabKey:
	case X_UngrabKey:
		break;

	case X_QueryPointer: {
		SWin *w = find_win(rd32(req + 4)), *child;
		int ax = 0, ay = 0;
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		rep[1] = 1;
		if (w) win_abs_origin(w, &ax, &ay);
		child = window_at(g_root, g_ptr_x, g_ptr_y);
		wr32(rep + 8, g_root->id);
		wr32(rep + 12, (child && child != w) ? child->id : None);
		wr16(rep + 16, (uint16_t)(int16_t)g_ptr_x);
		wr16(rep + 18, (uint16_t)(int16_t)g_ptr_y);
		wr16(rep + 20, (uint16_t)(int16_t)(g_ptr_x - ax));
		wr16(rep + 22, (uint16_t)(int16_t)(g_ptr_y - ay));
		wr16(rep + 24, g_ptr_mods | g_kbd_mods);
		send_client_pkt(ci, rep);
		break;
	}

	case X_GetMotionEvents:
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		send_client_pkt(ci, rep);
		break;

	case X_TranslateCoords: {
		SWin *sw = find_win(rd32(req + 4));
		SWin *dw = find_win(rd32(req + 8));
		int sx = rds16(req + 12), sy = rds16(req + 14);
		int sax = 0, say = 0, dax = 0, day = 0;
		int gx, gy, dx, dy;
		Window child_id = None;
		if (sw) win_abs_origin(sw, &sax, &say);
		if (dw) win_abs_origin(dw, &dax, &day);
		gx = sax + sx;
		gy = say + sy;
		dx = gx - dax;
		dy = gy - day;
		if (dw) {
			SWin *ch;
			for (ch = dw->last_child; ch; ch = ch->prev_sib) {
				int cx, cy;
				if (!ch->mapped)
					continue;
				win_abs_origin(ch, &cx, &cy);
				if (gx >= cx - (int)ch->border_width &&
				    gy >= cy - (int)ch->border_width &&
				    gx < cx + ch->width + (int)ch->border_width &&
				    gy < cy + ch->height + (int)ch->border_width) {
					child_id = ch->id;
					break;
				}
			}
		}
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		rep[1] = (sw && dw) ? 1 : 0;
		wr32(rep + 8, child_id);
		wr16(rep + 12, (uint16_t)(int16_t)dx);
		wr16(rep + 14, (uint16_t)(int16_t)dy);
		send_client_pkt(ci, rep);
		break;
	}

	case X_WarpPointer: {
		SWin *dw = find_win(rd32(req + 8));
		int dx = rds16(req + 20), dy = rds16(req + 22);
		if (dw) {
			int ax, ay;
			win_abs_origin(dw, &ax, &ay);
			g_ptr_x = ax + dx;
			g_ptr_y = ay + dy;
		} else {
			g_ptr_x += dx;
			g_ptr_y += dy;
		}
		if (g_ptr_x < 0) g_ptr_x = 0;
		if (g_ptr_y < 0) g_ptr_y = 0;
		if (g_ptr_x >= g_scr_w) g_ptr_x = g_scr_w - 1;
		if (g_ptr_y >= g_scr_h) g_ptr_y = g_scr_h - 1;
		break;
	}

	case X_SetInputFocus:
		g_focus_win = rd32(req + 4);
		g_focus_revert = req[1];
		break;

	case X_GetInputFocus:
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		rep[1] = (uint8_t)g_focus_revert;
		wr32(rep + 8, g_focus_win);
		send_client_pkt(ci, rep);
		break;

	case X_CreatePixmap:
		if (g_npixmaps < MAX_PIXMAPS) {
			SPixmap *pm = (SPixmap *)calloc(1, sizeof(SPixmap));
			if (pm) {
				uint8_t depth = req[1] ? req[1] : g_scr_bpp;
				uint16_t w = rd16(req + 12), h = rd16(req + 14);
				pm->id = rd32(req + 4);
				pm->owner_cli = ci;
				pm->width = w ? w : 1;
				pm->height = h ? h : 1;
				pm->depth = depth;
				if (depth <= 1) pm->pitch = ((uint32_t)pm->width + 7u) / 8u;
				else if (depth == 8) pm->pitch = pm->width;
				else if (depth <= 16) pm->pitch = (uint32_t)pm->width * 2u;
				else pm->pitch = (uint32_t)pm->width * 4u;
				pm->data = (uint8_t *)calloc(1, (size_t)pm->pitch * pm->height);
				if (pm->data)
					g_pixmaps[g_npixmaps++] = pm;
				else
					free(pm);
			}
		}
		break;

	case X_FreePixmap: {
		Pixmap pid = rd32(req + 4);
		int i;
		for (i = 0; i < g_npixmaps; i++) {
			if (g_pixmaps[i]->id == pid) {
				free(g_pixmaps[i]->data);
				free(g_pixmaps[i]);
				g_pixmaps[i] = g_pixmaps[--g_npixmaps];
				break;
			}
		}
		break;
	}

	case X_CreateGC: {
		if (g_ngcs < MAX_GCS) {
			SGC *gc = &g_gcs[g_ngcs++];
			uint32_t vmask = rd32(req + 12);
			const uint32_t *vals = (const uint32_t *)(req + 16);
			int avail = (int)((len - 16u) / 4u);
			memset(gc, 0, sizeof(*gc));
			gc->id = rd32(req + 4);
			gc->owner_cli = ci;
			gc->func = GXcopy;
			gc->fg = white_pixel();
			gc->bg = 0;
			gc->font = 1;
			gc->subwindow_mode = ClipByChildren;
			apply_gc_attrs(gc, vmask, vals, avail);
		}
		break;
	}

	case X_ChangeGC: {
		SGC *gc = find_gc(rd32(req + 4));
		uint32_t vmask = rd32(req + 8);
		const uint32_t *vals = (const uint32_t *)(req + 12);
		int avail = (int)((len - 12u) / 4u);
		if (!gc) break;
		apply_gc_attrs(gc, vmask, vals, avail);
		break;
	}

	case X_SetClipRectangles: {
		SGC *gc = find_gc(rd32(req + 4));
		int n, i;
		if (!gc || len < 12u) break;
		gc->clip_x_org = rds16(req + 8);
		gc->clip_y_org = rds16(req + 10);
		n = (int)((len - 12u) / 8u);
		if (n > MAX_CLIP_RECTS) n = MAX_CLIP_RECTS;
		free(gc->clip_rects);
		gc->clip_rects = NULL;
		gc->nclip_rects = 0;
		if (n > 0) {
			gc->clip_rects = (SRect *)malloc((size_t)n * sizeof(SRect));
			if (gc->clip_rects) {
				for (i = 0; i < n; i++) {
					const uint8_t *rp = req + 12u + (size_t)i * 8u;
					gc->clip_rects[i].x = rds16(rp + 0);
					gc->clip_rects[i].y = rds16(rp + 2);
					gc->clip_rects[i].w = rd16(rp + 4);
					gc->clip_rects[i].h = rd16(rp + 6);
				}
				gc->nclip_rects = n;
			}
		}
		break;
	}

	case X_FreeGC: {
		GContext gid = rd32(req + 4);
		int i;
		for (i = 0; i < g_ngcs; i++) {
			if (g_gcs[i].id == gid) {
				free(g_gcs[i].clip_rects);
				g_gcs[i].clip_rects = NULL;
				g_gcs[i] = g_gcs[--g_ngcs];
				break;
			}
		}
		break;
	}

	case X_ClearArea: {
		SWin *w = find_win(rd32(req + 4));
		int16_t x = rds16(req + 8), y = rds16(req + 10);
		uint16_t rw = rd16(req + 12), rh = rd16(req + 14);
		if (w) {
			SGC bgc;
			memset(&bgc, 0, sizeof(bgc));
			bgc.func = GXcopy;
			if (rw == 0) rw = w->width - (uint16_t)x;
			if (rh == 0) rh = w->height - (uint16_t)y;
			fill_rect_target(w, NULL, &bgc, x, y, rw, rh, w->bg_pixel);
			if (req[1])
				emit_expose(w, (uint16_t)x, (uint16_t)y, rw, rh);
		}
		break;
	}

	case X_CopyArea: {
		Drawable sd = rd32(req + 4), dd = rd32(req + 8);
		SGC *gc = find_gc(rd32(req + 12));
		SWin *sw = find_win(sd), *dw = find_win(dd);
		SPixmap *spm = sw ? NULL : find_pixmap(sd);
		SPixmap *dpm = dw ? NULL : find_pixmap(dd);
		if ((sw || spm) && (dw || dpm)) {
			copy_area_target(sw, spm, dw, dpm, gc,
			    rds16(req + 16), rds16(req + 18),
			    rds16(req + 20), rds16(req + 22),
			    rd16(req + 24), rd16(req + 26));
		}
		break;
	}

	case X_CopyPlane: {
		Drawable sd = rd32(req + 4), dd = rd32(req + 8);
		SGC *gc = find_gc(rd32(req + 12));
		SWin *sw = find_win(sd), *dw = find_win(dd);
		SPixmap *spm = sw ? NULL : find_pixmap(sd);
		SPixmap *dpm = dw ? NULL : find_pixmap(dd);
		int16_t sx = rds16(req + 16), sy = rds16(req + 18);
		int16_t dx = rds16(req + 20), dy = rds16(req + 22);
		uint16_t rw = rd16(req + 24), rh = rd16(req + 26);
		uint32_t plane = (len >= 32u) ? rd32(req + 28) : 1u;
		if (gc && (sw || spm) && (dw || dpm)) {
			uint16_t ry, rx;
			for (ry = 0; ry < rh; ry++) {
				for (rx = 0; rx < rw; rx++) {
					uint32_t sv = 0;
					if (spm) sv = pm_get_pixel_raw(spm, sx + rx, sy + ry);
					else if (sw) {
						int ax, ay;
						win_abs_origin(sw, &ax, &ay);
						sv = fb_get_pixel_raw(ax + sx + rx, ay + sy + ry);
					}
					draw_pixel_target(dw, dpm, gc, dx + rx, dy + ry,
					    (sv & plane) ? gc->fg : gc->bg);
				}
			}
		}
		break;
	}

	case X_PolyPoint: {
		Drawable d = rd32(req + 4);
		SGC *gc = find_gc(rd32(req + 8));
		SWin *w = find_win(d);
		SPixmap *pm = w ? NULL : find_pixmap(d);
		if ((w || pm) && gc) {
			int n = (int)((len - 12u) / 4u), i;
			int px = 0, py = 0;
			for (i = 0; i < n; i++) {
				int dx = rds16(req + 12 + i * 4), dy = rds16(req + 14 + i * 4);
				if (req[1] == CoordModePrevious && i > 0) { px += dx; py += dy; }
				else { px = dx; py = dy; }
				draw_pixel_target(w, pm, gc, px, py, gc->fg);
			}
		}
		break;
	}

	case X_PolyLine: {
		Drawable d = rd32(req + 4);
		SGC *gc = find_gc(rd32(req + 8));
		SWin *w = find_win(d);
		SPixmap *pm = w ? NULL : find_pixmap(d);
		if ((w || pm) && gc && len >= 20) {
			int n = (int)((len - 12u) / 4u), i;
			int px = rds16(req + 12), py = rds16(req + 14);
			for (i = 1; i < n; i++) {
				int dx = rds16(req + 12 + i * 4), dy = rds16(req + 14 + i * 4);
				int nx = (req[1] == CoordModePrevious) ? (px + dx) : dx;
				int ny = (req[1] == CoordModePrevious) ? (py + dy) : dy;
				draw_line_target(w, pm, gc, px, py, nx, ny, gc->fg);
				px = nx; py = ny;
			}
		}
		break;
	}

	case X_PolySegment: {
		Drawable d = rd32(req + 4);
		SGC *gc = find_gc(rd32(req + 8));
		SWin *w = find_win(d);
		SPixmap *pm = w ? NULL : find_pixmap(d);
		if ((w || pm) && gc) {
			int n = (int)((len - 12u) / 8u), i;
			for (i = 0; i < n; i++) {
				const uint8_t *sp = req + 12 + i * 8;
				draw_line_target(w, pm, gc, rds16(sp), rds16(sp + 2),
				    rds16(sp + 4), rds16(sp + 6), gc->fg);
			}
		}
		break;
	}

	case X_PolyRectangle: {
		Drawable d = rd32(req + 4);
		SGC *gc = find_gc(rd32(req + 8));
		SWin *w = find_win(d);
		SPixmap *pm = w ? NULL : find_pixmap(d);
		if ((w || pm) && gc) {
			int n = (int)((len - 12u) / 8u), i;
			for (i = 0; i < n; i++) {
				const uint8_t *rp = req + 12 + i * 8;
				int x = rds16(rp), y = rds16(rp + 2);
				int rw = rd16(rp + 4), rh = rd16(rp + 6);
				draw_line_target(w, pm, gc, x, y, x + rw, y, gc->fg);
				draw_line_target(w, pm, gc, x + rw, y, x + rw, y + rh, gc->fg);
				draw_line_target(w, pm, gc, x + rw, y + rh, x, y + rh, gc->fg);
				draw_line_target(w, pm, gc, x, y + rh, x, y, gc->fg);
			}
		}
		break;
	}

	case X_PolyFillRectangle: {
		Drawable d = rd32(req + 4);
		SGC *gc = find_gc(rd32(req + 8));
		SWin *w = find_win(d);
		SPixmap *pm = w ? NULL : find_pixmap(d);
		if ((w || pm) && gc) {
			int n = (int)((len - 12u) / 8u), i;
			for (i = 0; i < n; i++) {
				const uint8_t *rp = req + 12 + i * 8;
				fill_rect_target(w, pm, gc, rds16(rp), rds16(rp + 2),
				    rd16(rp + 4), rd16(rp + 6), gc->fg);
			}
		}
		break;
	}

	case X_FillPoly: {
		Drawable d = rd32(req + 4);
		SGC *gc = find_gc(rd32(req + 8));
		SWin *w = find_win(d);
		SPixmap *pm = w ? NULL : find_pixmap(d);
		if ((w || pm) && gc && len >= 16u) {
			int npts = (int)((len - 16u) / 4u);
			int mode = req[13];
			int px[256], py[256];
			int xs[256];
			int i, y_min = 0, y_max = 0, y;
			if (npts > 256) npts = 256;
			for (i = 0; i < npts; i++) {
				int rx = rds16(req + 16 + i * 4);
				int ry = rds16(req + 18 + i * 4);
				if (mode == CoordModePrevious && i > 0) {
					px[i] = px[i - 1] + rx;
					py[i] = py[i - 1] + ry;
				} else {
					px[i] = rx;
					py[i] = ry;
				}
				if (i == 0 || py[i] < y_min) y_min = py[i];
				if (i == 0 || py[i] > y_max) y_max = py[i];
			}
			if (npts >= 3) {
				if (y_min < -4096) y_min = -4096;
				if (y_max > 4096) y_max = 4096;
				for (y = y_min; y <= y_max; y++) {
					int nx = 0, j, k;
					for (i = 0, j = npts - 1; i < npts; j = i++) {
						int y0 = py[i], y1 = py[j];
						if ((y0 <= y && y < y1) || (y1 <= y && y < y0)) {
							if (nx < 256) {
								int32_t num = (int32_t)(y - y0) * (px[j] - px[i]);
								int32_t den = y1 - y0;
								xs[nx++] = px[i] + (int)(num / den);
							}
						}
					}
					for (i = 0; i < nx - 1; i++) {
						for (k = i + 1; k < nx; k++) {
							if (xs[k] < xs[i]) {
								int t = xs[i]; xs[i] = xs[k]; xs[k] = t;
							}
						}
					}
					for (i = 0; i + 1 < nx; i += 2) {
						int x0 = xs[i], x1 = xs[i + 1];
						if (x1 >= x0)
							fill_rect_target(w, pm, gc, x0, y, x1 - x0 + 1, 1, gc->fg);
					}
				}
			}
		}
		break;
	}

	case X_PolyArc:
	case X_PolyFillArc: {
		Drawable d = rd32(req + 4);
		SGC *gc = find_gc(rd32(req + 8));
		SWin *w = find_win(d);
		SPixmap *pm = w ? NULL : find_pixmap(d);
		if ((w || pm) && gc && len >= 24u) {
			int narcs = (int)((len - 12u) / 12u);
			int ai;
			for (ai = 0; ai < narcs; ai++) {
				const uint8_t *ap = req + 12u + (size_t)ai * 12u;
				int x = rds16(ap + 0), y = rds16(ap + 2);
				int rw = rd16(ap + 4), rh = rd16(ap + 6);
				int rx = rw / 2, ry = rh / 2;
				int cx = x + rx, cy = y + ry;
				int dy, prev_dx = -1;
				if (rx <= 0 || ry <= 0)
					continue;
				for (dy = -ry; dy <= ry; dy++) {
					int64_t yy = (int64_t)dy * (int64_t)dy;
					int64_t ry2 = (int64_t)ry * (int64_t)ry;
					int64_t rx2 = (int64_t)rx * (int64_t)rx;
					int64_t lim = rx2 * (ry2 - yy);
					int dx = 0;
					while ((int64_t)(dx + 1) * (int64_t)(dx + 1) * ry2 <= lim)
						dx++;
					if (op == X_PolyFillArc) {
						fill_rect_target(w, pm, gc, cx - dx, cy + dy, dx * 2 + 1, 1, gc->fg);
					} else {
						if (prev_dx >= 0 && prev_dx > dx + 1) {
							int span = prev_dx - dx;
							fill_rect_target(w, pm, gc, cx - prev_dx + 1, cy + dy, span, 1, gc->fg);
							fill_rect_target(w, pm, gc, cx + dx, cy + dy, span, 1, gc->fg);
						} else if (prev_dx >= 0 && dx > prev_dx + 1) {
							int span = dx - prev_dx;
							fill_rect_target(w, pm, gc, cx - dx, cy + dy, span, 1, gc->fg);
							fill_rect_target(w, pm, gc, cx + prev_dx, cy + dy, span, 1, gc->fg);
						} else {
							draw_pixel_target(w, pm, gc, cx - dx, cy + dy, gc->fg);
							draw_pixel_target(w, pm, gc, cx + dx, cy + dy, gc->fg);
						}
						prev_dx = dx;
					}
				}
			}
		}
		break;
	}

	case X_PutImage: {
		Drawable d = rd32(req + 4);
		SGC *gc = find_gc(rd32(req + 8));
		SWin *w = find_win(d);
		SPixmap *pm = w ? NULL : find_pixmap(d);
		uint8_t fmt = req[1];
		uint16_t iw = rd16(req + 12), ih = rd16(req + 14);
		int16_t dx = rds16(req + 16), dy = rds16(req + 18);
		uint8_t left_pad = req[20];
		uint8_t depth = req[21] ? req[21] : g_scr_bpp;
		if ((w || pm) && gc && iw > 0 && ih > 0 && len >= 24u) {
			if (fmt == XYBitmap || depth <= 1) {
				size_t bits = (size_t)left_pad + iw;
				size_t stride = ((bits + 31u) / 32u) * 4u;
				if (24u + (size_t)ih * stride > len)
					stride = (bits + 7u) / 8u;
				if (24u + (size_t)ih * stride <= len) {
					uint16_t r, col;
					for (r = 0; r < ih; r++) {
						const uint8_t *srow = req + 24u + (size_t)r * stride;
						for (col = 0; col < iw; col++) {
							uint16_t bpos = (uint16_t)(left_pad + col);
							int bit = (srow[bpos >> 3] >> (bpos & 7u)) & 1u;
							if (pm && pm->depth == 1)
								draw_pixel_target(w, pm, gc, dx + col, dy + r, (uint32_t)bit);
							else
								draw_pixel_target(w, pm, gc, dx + col, dy + r, bit ? gc->fg : gc->bg);
						}
					}
				}
			} else {
				size_t bpp_bytes = (depth == 8) ? 1u : ((depth <= 16) ? 2u : 4u);
				size_t row_pad = PAD4((size_t)iw * bpp_bytes);
				size_t row_raw = (size_t)iw * bpp_bytes;
				size_t stride = (24u + (size_t)ih * row_pad <= len) ? row_pad : row_raw;
				if (24u + (size_t)ih * stride <= len) {
					uint16_t r, col;
					for (r = 0; r < ih; r++) {
						const uint8_t *srow = req + 24u + (size_t)r * stride;
						for (col = 0; col < iw; col++) {
							const uint8_t *sp = srow + (size_t)col * bpp_bytes;
							uint32_t px = (bpp_bytes == 4) ? rd32(sp) :
							    ((bpp_bytes == 2) ? rd16(sp) : *sp);
							draw_pixel_target(w, pm, gc, dx + col, dy + r, px);
						}
					}
				}
			}
		}
		break;
	}

	case X_GetImage: {
		Drawable d = rd32(req + 4);
		int16_t gx = rds16(req + 8), gy = rds16(req + 10);
		uint16_t gw = rd16(req + 12), gh = rd16(req + 14);
		SWin *w = find_win(d);
		SPixmap *pm = w ? NULL : find_pixmap(d);
		uint8_t img_depth = w ? ((g_scr_bpp == 32) ? 24 : g_scr_bpp) : (pm ? pm->depth : g_scr_bpp);
		size_t bpp_bytes = (img_depth == 8) ? 1u : ((img_depth <= 16) ? 2u : 4u);
		size_t raw = (size_t)gw * gh * bpp_bytes;
		size_t pad = PAD4(raw);
		uint8_t *buf = pad ? (uint8_t *)calloc(1, pad) : NULL;
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		rep[1] = img_depth;
		wr32(rep + 4, (uint32_t)(pad / 4u));
		wr32(rep + 8, 0x21u);
		if (buf) {
			int ax = 0, ay = 0;
			uint16_t r, col;
			if (w) win_abs_origin(w, &ax, &ay);
			for (r = 0; r < gh; r++) {
				for (col = 0; col < gw; col++) {
					uint32_t px = 0;
					uint8_t *dp = buf + ((size_t)r * gw + col) * bpp_bytes;
					if (w) {
						px = fb_get_pixel_raw(ax + gx + col, ay + gy + r);
					} else if (pm) {
						px = pm_get_pixel_raw(pm, gx + col, gy + r);
					}
					if (bpp_bytes == 4) wr32(dp, px);
					else if (bpp_bytes == 2) wr16(dp, (uint16_t)px);
					else *dp = (uint8_t)px;
				}
			}
		}
		send_client_pkt(ci, rep);
		if (pad > 0 && buf && c->active && write_all_nb(c->fd, buf, pad) != 0)
			close_client(ci);
		free(buf);
		break;
	}

	case X_PolyText8:
	case X_PolyText16: {
		Drawable d = rd32(req + 4);
		SGC *gc = find_gc(rd32(req + 8));
		SWin *w = find_win(d);
		SPixmap *pm = w ? NULL : find_pixmap(d);
		int x = rds16(req + 12), y = rds16(req + 14);
		if ((w || pm) && gc && len > 16u) {
			Font cur_font = gc->font;
			size_t pos = 16u;
			int is16 = (op == X_PolyText16);
			while (pos < len) {
				uint8_t sl = req[pos++];
				if (sl == 255u) {
					if (pos + 4u > len) break;
					cur_font = ((uint32_t)req[pos] << 24) |
					    ((uint32_t)req[pos + 1] << 16) |
					    ((uint32_t)req[pos + 2] << 8) | req[pos + 3];
					gc->font = cur_font;
					pos += 4u;
				} else if (sl == 0) {
					break;
				} else {
					int8_t delta;
					int i;
					uint16_t tmpc[256];
					XFontObj *f;
					if (pos >= len) break;
					delta = (int8_t)req[pos++];
					x += delta;
					if (is16) {
						if (pos + (size_t)sl * 2u > len) break;
						for (i = 0; i < (int)sl; i++)
							tmpc[i] = (uint16_t)(((uint16_t)req[pos + i * 2] << 8) |
							    req[pos + i * 2 + 1]);
						pos += (size_t)sl * 2u;
					} else {
						if (pos + sl > len) break;
						for (i = 0; i < (int)sl; i++)
							tmpc[i] = req[pos + i];
						pos += sl;
					}
					draw_font_glyphs16(w, pm, gc, cur_font, x, y, tmpc, (int)sl, 0);
					f = xfbdev_font_resolve(cur_font);
					for (i = 0; i < (int)sl; i++) {
						const XFontGlyph *g = xfont_get_glyph(f, tmpc[i]);
						x += g ? g->width : FONT_W;
					}
				}
			}
		}
		break;
	}

	case X_ImageText8:
	case X_ImageText16: {
		Drawable d = rd32(req + 4);
		SGC *gc = find_gc(rd32(req + 8));
		SWin *w = find_win(d);
		SPixmap *pm = w ? NULL : find_pixmap(d);
		int slen = req[1];
		int x = rds16(req + 12), y = rds16(req + 14);
		int is16 = (op == X_ImageText16);
		if ((w || pm) && gc && 16u + (size_t)slen * (is16 ? 2u : 1u) <= len) {
			uint16_t tmpc[256];
			int i;
			for (i = 0; i < slen; i++) {
				if (is16)
					tmpc[i] = (uint16_t)(((uint16_t)req[16 + i * 2] << 8) | req[17 + i * 2]);
				else
					tmpc[i] = req[16 + i];
			}
			draw_font_glyphs16(w, pm, gc, gc->font, x, y, tmpc, slen, 1);
		}
		break;
	}

	case X_OpenFont:           xfbdev_handle_open_font(ci, req, len); break;
	case X_CloseFont:          xfbdev_handle_close_font(ci, req, len); break;
	case X_QueryFont:          xfbdev_handle_query_font(ci, req, len); break;
	case X_QueryTextExtents:   xfbdev_handle_query_text_extents(ci, req, len); break;
	case X_ListFonts:          xfbdev_handle_list_fonts(ci, req, len, 0); break;
	case X_ListFontsWithInfo:  xfbdev_handle_list_fonts(ci, req, len, 1); break;
	case X_SetFontPath:        xfbdev_handle_set_font_path(ci, req, len); break;
	case X_GetFontPath:        xfbdev_handle_get_font_path(ci); break;
	case X_AllocColor:         xfbdev_handle_alloc_color(ci, req, len); break;
	case X_AllocNamedColor:    xfbdev_handle_alloc_named_color(ci, req, len); break;
	case X_AllocColorCells:    xfbdev_handle_alloc_color_cells(ci, req, len); break;
	case X_FreeColors:         xfbdev_handle_free_colors(ci, req, len); break;
	case X_StoreColors:        xfbdev_handle_store_colors(ci, req, len); break;
	case X_StoreNamedColor:    xfbdev_handle_store_named_color(ci, req, len); break;
	case X_QueryColors:        xfbdev_handle_query_colors(ci, req, len); break;
	case X_LookupColor:        xfbdev_handle_lookup_color(ci, req, len); break;
	case X_AllocColorPlanes:
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		send_client_pkt(ci, rep);
		break;

	case X_CreateCursor:       xfbdev_handle_create_cursor(ci, req, len); break;
	case X_CreateGlyphCursor:  xfbdev_handle_create_glyph_cursor(ci, req, len); break;
	case X_FreeCursor:         xfbdev_handle_free_cursor(ci, req, len); break;
	case X_RecolorCursor:      xfbdev_handle_recolor_cursor(ci, req, len); break;
	case X_ChangeHosts:        xfbdev_handle_change_hosts(ci, req, len); break;
	case X_ListHosts:          xfbdev_handle_list_hosts(ci); break;
	case X_SetAccessControl:   xfbdev_handle_set_access(ci, req); break;

	case X_QueryBestSize:
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		wr16(rep + 8, (len >= 12u) ? rd16(req + 8) : 16);
		wr16(rep + 10, (len >= 12u) ? rd16(req + 10) : 16);
		send_client_pkt(ci, rep);
		break;

	case X_GetPointerMapping:
	case X_GetModifierMapping:
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		send_client_pkt(ci, rep);
		break;

	case X_SetPointerMapping:
	case X_SetModifierMapping:
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		rep[1] = 0; /* MappingSuccess */
		send_client_pkt(ci, rep);
		break;

	case X_KillClient: {
		uint32_t rid = (len >= 8u) ? rd32(req + 4) : 0u;
		int k;
		for (k = 0; k < MAX_CLIENTS; k++) {
			if (g_clients[k].active && (rid & ~0x001fffffu) == g_clients[k].rid_base) {
				close_client(k);
				break;
			}
		}
		break;
	}

	case X_NoOperation:
		break;

	case X_QueryExtension: {
		uint16_t nlen = rd16(req + 4);
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		if (8u + nlen <= len) {
			if (nlen == strlen(PANO_RANDR_NAME) && memcmp(req + 8, PANO_RANDR_NAME, nlen) == 0) {
				rep[8] = 1; rep[9] = PANO_RANDR_OPCODE;
				rep[10] = PANO_RANDR_EVENT_BASE; rep[11] = PANO_RANDR_ERROR_BASE;
			} else if (nlen == strlen(PANO_BIGREQ_NAME) && memcmp(req + 8, PANO_BIGREQ_NAME, nlen) == 0) {
				rep[8] = 1; rep[9] = PANO_BIGREQ_OPCODE;
			} else if (nlen == strlen(PANO_XKB_NAME) && memcmp(req + 8, PANO_XKB_NAME, nlen) == 0) {
				rep[8] = 1; rep[9] = PANO_XKB_OPCODE;
				rep[10] = PANO_XKB_EVENT_BASE; rep[11] = PANO_XKB_ERROR_BASE;
			} else if (nlen == strlen(PANO_RENDER_NAME) && memcmp(req + 8, PANO_RENDER_NAME, nlen) == 0) {
				rep[8] = 1; rep[9] = PANO_RENDER_OPCODE;
				rep[10] = PANO_RENDER_EVENT_BASE; rep[11] = PANO_RENDER_ERROR_BASE;
			}
		}
		send_client_pkt(ci, rep);
		break;
	}

	case X_GetKeyboardMapping: {
		uint8_t first = req[4], cnt = req[5];
		uint32_t table[248][2];
		uint32_t *out;
		size_t words;
		int i;

		if (first < 8) first = 8;
		if ((int)first + (int)cnt > 256) cnt = (uint8_t)(256 - first);
		fill_keymap_table(table);
		words = (size_t)cnt * 2u;
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		rep[1] = 2; /* keysyms per keycode */
		wr32(rep + 4, (uint32_t)words);
		send_client_pkt(ci, rep);
		out = (uint32_t *)malloc(words * 4u);
		if (out) {
			for (i = 0; i < cnt; i++) {
				int idx = (first - 8) + i;
				out[i * 2 + 0] = table[idx][0];
				out[i * 2 + 1] = table[idx][1];
			}
			if (words > 0 && c->active && write_all_nb(c->fd, out, words * 4u) != 0)
				close_client(ci);
			free(out);
		}
		break;
	}

	case X_ListExtensions: {
		static const char *const exts[4] = {
			PANO_RANDR_NAME, PANO_BIGREQ_NAME, PANO_XKB_NAME, PANO_RENDER_NAME
		};
		uint8_t extra[128];
		size_t pos = 0, pad;
		int i;
		for (i = 0; i < 4; i++) {
			size_t nlen = strlen(exts[i]);
			extra[pos++] = (uint8_t)nlen;
			memcpy(extra + pos, exts[i], nlen);
			pos += nlen;
		}
		pad = PAD4(pos);
		memset(extra + pos, 0, pad - pos);
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		rep[1] = 4;
		wr32(rep + 4, (uint32_t)(pad / 4u));
		send_client_pkt(ci, rep);
		if (pad > 0 && c->active && write_all_nb(c->fd, extra, pad) != 0)
			close_client(ci);
		break;
	}

	case X_GetScreenSaver:
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		send_client_pkt(ci, rep);
		break;

	case X_GetKeyboardControl: {
		uint8_t extra[20];
		memset(rep, 0, sizeof(rep));
		memset(extra, 0, sizeof(extra));
		rep[0] = 1;
		rep[1] = 1; /* AutoRepeatModeOn */
		wr32(rep + 4, 5u);
		send_client_pkt(ci, rep);
		if (c->active && write_all_nb(c->fd, extra, sizeof(extra)) != 0)
			close_client(ci);
		break;
	}

	case X_GetPointerControl:
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		wr16(rep + 8, 1);  /* accelNumerator */
		wr16(rep + 10, 1); /* accelDenominator */
		wr16(rep + 12, 4); /* threshold */
		send_client_pkt(ci, rep);
		break;

	case X_QueryKeymap: {
		uint8_t extra[8];
		memset(rep, 0, sizeof(rep));
		memset(extra, 0, sizeof(extra));
		rep[0] = 1;
		wr32(rep + 4, 2u);
		send_client_pkt(ci, rep);
		if (c->active && write_all_nb(c->fd, extra, sizeof(extra)) != 0)
			close_client(ci);
		break;
	}

	case X_ListInstalledColormaps: {
		uint8_t cmap[4];
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		wr32(rep + 4, 1u);
		wr16(rep + 8, 1u);
		wr32(cmap, 0x20u);
		send_client_pkt(ci, rep);
		if (c->active && write_all_nb(c->fd, cmap, sizeof(cmap)) != 0)
			close_client(ci);
		break;
	}

	case PANO_BIGREQ_OPCODE:
		c->big_req_enabled = 1;
		memset(rep, 0, sizeof(rep));
		rep[0] = 1;
		wr32(rep + 8, MAX_REQ_BYTES / 4u);
		send_client_pkt(ci, rep);
		break;

	case PANO_XKB_OPCODE:
		xfbdev_xkb_handle(ci, req, len);
		break;

	case PANO_RENDER_OPCODE:
		xfbdev_render_handle(ci, req, len);
		break;

	case PANO_RANDR_OPCODE:
		handle_randr_req(ci, req, len);
		break;

	default:
		break;
	}
}

static void process_client_rx(int ci)
{
	SClient *c = &g_clients[ci];
	uint8_t tmp[4096];
	ssize_t n;

	n = read(c->fd, tmp, sizeof(tmp));
	if (n <= 0) {
		if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
			return;
		close_client(ci);
		return;
	}
	if (c->rxlen + (size_t)n > c->rxcap) {
		size_t ncap = (c->rxlen + (size_t)n) * 2u + 4096u;
		uint8_t *nb = (uint8_t *)realloc(c->rxbuf, ncap);
		if (!nb) { close_client(ci); return; }
		c->rxbuf = nb;
		c->rxcap = ncap;
	}
	memcpy(c->rxbuf + c->rxlen, tmp, (size_t)n);
	c->rxlen += (size_t)n;

	while (c->active) {
		if (!c->setup_done) {
			xConnClientPrefix pref;
			size_t total, plen_pad;
			const char *ap = "";
			const uint8_t *ad = NULL;
			char reason[96];
			int k, active_cnt = 0;

			if (c->rxlen < sizeof(pref))
				break;
			memcpy(&pref, c->rxbuf, sizeof(pref));
			plen_pad = PAD4(pref.nbytesAuthProto);
			total = sizeof(pref) + plen_pad + PAD4(pref.nbytesAuthString);
			if (total > 4096u) { close_client(ci); break; }
			if (c->rxlen < total)
				break;
			if (pref.nbytesAuthProto > 0)
				ap = (const char *)(c->rxbuf + sizeof(pref));
			if (pref.nbytesAuthString > 0)
				ad = c->rxbuf + sizeof(pref) + plen_pad;

			if (xfbdev_auth_check_connect(ci, ap, pref.nbytesAuthProto,
			    ad, pref.nbytesAuthString, reason, sizeof(reason)) != 0) {
				size_t rlen = strlen(reason);
				size_t rpad = PAD4(rlen);
				uint8_t *fbuf = (uint8_t *)calloc(1, 8u + rpad);
				if (fbuf) {
					fbuf[0] = 0;
					fbuf[1] = (uint8_t)rlen;
					wr16(fbuf + 2, X_PROTOCOL);
					wr16(fbuf + 4, X_PROTOCOL_REVISION);
					wr16(fbuf + 6, (uint16_t)(rpad / 4u));
					memcpy(fbuf + 8, reason, rlen);
					(void)write_all_nb(c->fd, fbuf, 8u + rpad);
					free(fbuf);
				}
				close_client(ci);
				break;
			}
			memmove(c->rxbuf, c->rxbuf + total, c->rxlen - total);
			c->rxlen -= total;
			c->setup_done = 1;
			send_conn_setup_reply(ci);
			for (k = 0; k < MAX_CLIENTS; k++)
				if (g_clients[k].active && g_clients[k].setup_done) active_cnt++;
			xdmcp_client_notify_session_activity(active_cnt);
		} else {
			uint16_t words;
			size_t bytes;
			if (c->rxlen < 4u)
				break;
			words = rd16(c->rxbuf + 2);
			if (words == 0 && c->big_req_enabled) {
				uint32_t big_words;
				uint8_t *norm;
				if (c->rxlen < 8u)
					break;
				big_words = rd32(c->rxbuf + 4);
				bytes = (size_t)big_words * 4u;
				if (bytes < 8u || bytes > MAX_REQ_BYTES) {
					close_client(ci);
					break;
				}
				if (c->rxlen < bytes)
					break;
				norm = (uint8_t *)malloc(bytes - 4u);
				if (!norm) { close_client(ci); break; }
				memcpy(norm, c->rxbuf, 4);
				if (bytes > 8u)
					memcpy(norm + 4, c->rxbuf + 8, bytes - 8u);
				handle_request(ci, norm, bytes - 4u);
				free(norm);
			} else {
				bytes = (size_t)words * 4u;
				if (bytes < 4u || bytes > MAX_REQ_BYTES) {
					close_client(ci);
					break;
				}
				if (c->rxlen < bytes)
					break;
				handle_request(ci, c->rxbuf, bytes);
			}
			if (!c->active)
				break;
			memmove(c->rxbuf, c->rxbuf + bytes, c->rxlen - bytes);
			c->rxlen -= bytes;
		}
	}
}

static void accept_client(int lfd, int is_local)
{
	struct sockaddr_in sin;
	socklen_t slen = sizeof(sin);
	int fd = accept(lfd, (struct sockaddr *)&sin, &slen);
	int i;
	if (fd < 0)
		return;
	fcntl(fd, F_SETFL, O_NONBLOCK);
	for (i = 0; i < MAX_CLIENTS; i++) {
		if (!g_clients[i].active) {
			memset(&g_clients[i], 0, sizeof(g_clients[i]));
			g_clients[i].fd = fd;
			g_clients[i].active = 1;
			g_clients[i].is_local = is_local;
			g_clients[i].peer_ip_be = (!is_local && slen >= sizeof(sin) &&
			    sin.sin_family == AF_INET) ? sin.sin_addr.s_addr : htonl(INADDR_LOOPBACK);
			g_clients[i].rid_base = ((uint32_t)(i + 1)) << 21;
			return;
		}
	}
	close(fd);
}

static int open_listen_sockets(void)
{
	struct sockaddr_un sa;
	const char *sockdir = getenv("PANOBSD_X11_SOCKDIR");
	mode_t old_mask = umask(0);

	if (!sockdir || !*sockdir)
		sockdir = "/tmp/.X11-unix";
	mkdir(sockdir, 01777);
	if (strcmp(sockdir, "/tmp/.X11-unix") == 0)
		chmod(sockdir, 01777);
	umask(old_mask);

	snprintf(g_sock_path, sizeof(g_sock_path), "%s/X%d", sockdir, g_display_num);
	unlink(g_sock_path);

	g_un_listen = socket(AF_UNIX, SOCK_STREAM, 0);
	if (g_un_listen >= 0) {
		memset(&sa, 0, sizeof(sa));
		sa.sun_family = AF_UNIX;
		snprintf(sa.sun_path, sizeof(sa.sun_path), "%s", g_sock_path);
#if !defined(__linux__)
		sa.sun_len = (unsigned char)sizeof(sa);
#endif
		if (bind(g_un_listen, (struct sockaddr *)&sa, sizeof(sa)) < 0 ||
		    listen(g_un_listen, 8) < 0) {
			perror("Xfbdev: bind/listen AF_UNIX");
			close(g_un_listen);
			g_un_listen = -1;
		} else {
			fcntl(g_un_listen, F_SETFL, O_NONBLOCK);
		}
	} else {
		perror("Xfbdev: socket AF_UNIX");
	}

	if (g_listen_tcp) {
		struct sockaddr_in sin;
		int one = 1;
		g_tcp_listen = socket(AF_INET, SOCK_STREAM, 0);
		if (g_tcp_listen >= 0) {
			setsockopt(g_tcp_listen, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
			memset(&sin, 0, sizeof(sin));
			sin.sin_family = AF_INET;
			sin.sin_port = htons((uint16_t)(6000 + g_display_num));
			sin.sin_addr.s_addr = INADDR_ANY;
			if (bind(g_tcp_listen, (struct sockaddr *)&sin, sizeof(sin)) < 0 ||
			    listen(g_tcp_listen, 8) < 0) {
				close(g_tcp_listen);
				g_tcp_listen = -1;
			} else {
				fcntl(g_tcp_listen, F_SETFL, O_NONBLOCK);
			}
		}
	}
	if (g_un_listen < 0 && g_tcp_listen < 0)
		return -1;
	return 0;
}

static void parse_args(int argc, char **argv)
{
	int i;
	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-mock") == 0 && i + 1 < argc) {
			int mbpp = 0;
			g_mock_mode = 1;
			if (sscanf(argv[++i], "%dx%dx%d", &g_forced_w, &g_forced_h, &mbpp) == 3 && mbpp > 0)
				g_forced_bpp = (mbpp == 8) ? 8 : ((mbpp == 24 || mbpp == 32) ? 32 : 16);
		} else if (strcmp(argv[i], "-screen") == 0 && i + 1 < argc) {
			sscanf(argv[++i], "%dx%dx%d", &g_forced_w, &g_forced_h, &g_forced_bpp);
		} else if (strcmp(argv[i], "-depth") == 0 && i + 1 < argc) {
			int d = atoi(argv[++i]);
			g_forced_bpp = (d == 8) ? 8 : ((d == 24 || d == 32) ? 32 : 16);
		} else if (strcmp(argv[i], "-auth") == 0 && i + 1 < argc) {
			g_auth_opt = argv[++i];
		} else if (strcmp(argv[i], "-fp") == 0 && i + 1 < argc) {
			g_fp_opt = argv[++i];
		} else if (strcmp(argv[i], "-head1") == 0 && i + 1 < argc) {
			const char *hm = argv[++i];
			if (strcmp(hm, "off") == 0)
				g_head1_mode = 0;
			else if (strcmp(hm, "extend") == 0)
				g_head1_mode = 2;
			else
				g_head1_mode = 1;
		} else if (strcmp(argv[i], "-query") == 0 && i + 1 < argc) {
			g_xdmcp_mode = XDMCP_MODE_QUERY;
			g_xdmcp_host = argv[++i];
		} else if (strcmp(argv[i], "-indirect") == 0 && i + 1 < argc) {
			g_xdmcp_mode = XDMCP_MODE_INDIRECT;
			g_xdmcp_host = argv[++i];
		} else if (strcmp(argv[i], "-broadcast") == 0) {
			g_xdmcp_mode = XDMCP_MODE_BROADCAST;
		} else if (strcmp(argv[i], "-port") == 0 && i + 1 < argc) {
			g_xdmcp_port = atoi(argv[++i]);
		} else if (strcmp(argv[i], "-from") == 0 && i + 1 < argc) {
			g_xdmcp_from = argv[++i];
		} else if (strcmp(argv[i], "-once") == 0) {
			g_xdmcp_once = 1;
		} else if (strcmp(argv[i], "-display") == 0 && i + 1 < argc) {
			const char *d = argv[++i];
			if (*d == ':') d++;
			g_display_num = atoi(d);
		} else if (strcmp(argv[i], "-nolisten") == 0 && i + 1 < argc) {
			if (strcmp(argv[++i], "tcp") == 0)
				g_listen_tcp = 0;
		} else if (argv[i][0] == ':') {
			g_display_num = atoi(argv[i] + 1);
		}
	}
}

int main(int argc, char **argv)
{
	int i;

	parse_args(argc, argv);

	signal(SIGPIPE, SIG_IGN);
	signal(SIGINT, sig_handler);
	signal(SIGTERM, sig_handler);

	if (g_auth_opt)
		xfbdev_auth_set_file(g_auth_opt);
	xfbdev_fontpath_init(g_fp_opt);

	if (init_display_and_input() != 0)
		return 1;
	init_atoms();

	g_root = alloc_win_struct(0x100u, -1);
	if (!g_root) {
		shutdown_display_and_input();
		return 1;
	}
	g_root->width = g_scr_w;
	g_root->height = g_scr_h;
	g_root->mapped = 1;
	g_root->has_bg_pixel = 1;
	g_root->bg_pixel = (g_scr_bpp == 32) ? 0x00203848u :
	    ((g_scr_bpp == 8) ? (uint32_t)xfbdev_cmap_nearest(0x20u, 0x38u, 0x48u) : 0x21C9u);
	draw_win_border_and_bg(g_root);

	if (open_listen_sockets() != 0) {
		shutdown_display_and_input();
		return 1;
	}
	if (g_xdmcp_mode != XDMCP_MODE_NONE) {
		if (xdmcp_client_init(g_xdmcp_mode, g_xdmcp_host, g_xdmcp_port,
		    g_xdmcp_from, g_display_num, g_xdmcp_once) != 0) {
			shutdown_display_and_input();
			return 1;
		}
	}

	while (g_running) {
		fd_set rfds;
		struct timeval tv;
		int maxfd = -1, xfd = xdmcp_client_fd(), tmo_ms;

		FD_ZERO(&rfds);
		if (g_un_listen >= 0) { FD_SET(g_un_listen, &rfds); if (g_un_listen > maxfd) maxfd = g_un_listen; }
		if (g_tcp_listen >= 0) { FD_SET(g_tcp_listen, &rfds); if (g_tcp_listen > maxfd) maxfd = g_tcp_listen; }
		if (xfd >= 0) { FD_SET(xfd, &rfds); if (xfd > maxfd) maxfd = xfd; }
		if (g_kbd_fd >= 0) { FD_SET(g_kbd_fd, &rfds); if (g_kbd_fd > maxfd) maxfd = g_kbd_fd; }
		if (g_mouse_fd >= 0) { FD_SET(g_mouse_fd, &rfds); if (g_mouse_fd > maxfd) maxfd = g_mouse_fd; }
		for (i = 0; i < MAX_CLIENTS; i++) {
			if (g_clients[i].active && g_clients[i].fd >= 0) {
				FD_SET(g_clients[i].fd, &rfds);
				if (g_clients[i].fd > maxfd) maxfd = g_clients[i].fd;
			}
		}

		tmo_ms = xdmcp_client_timeout_ms();
		tv.tv_sec = tmo_ms / 1000;
		tv.tv_usec = (tmo_ms % 1000) * 1000;
		if (select(maxfd + 1, &rfds, NULL, NULL, &tv) < 0) {
			if (errno == EINTR)
				continue;
			if (errno == EBADF) {
				for (i = 0; i < MAX_CLIENTS; i++) {
					if (g_clients[i].active &&
					    (g_clients[i].fd < 0 || fcntl(g_clients[i].fd, F_GETFL) < 0))
						close_client(i);
				}
				if (g_kbd_fd >= 0 && fcntl(g_kbd_fd, F_GETFL) < 0) {
					fprintf(stderr, "Xfbdev: EBADF cleared g_kbd_fd=%d\n", g_kbd_fd);
					g_kbd_fd = -1;
				}
				if (g_mouse_fd >= 0 && fcntl(g_mouse_fd, F_GETFL) < 0) {
					fprintf(stderr, "Xfbdev: EBADF cleared g_mouse_fd=%d\n", g_mouse_fd);
					g_mouse_fd = -1;
				}
				continue;
			}
			perror("Xfbdev: select");
			break;
		}
		if (g_un_listen >= 0 && FD_ISSET(g_un_listen, &rfds))
			accept_client(g_un_listen, 1);
		if (g_tcp_listen >= 0 && FD_ISSET(g_tcp_listen, &rfds))
			accept_client(g_tcp_listen, 0);
		if (xfd >= 0 && FD_ISSET(xfd, &rfds))
			xdmcp_client_on_rx();
#if !defined(__linux__)
		if (g_kbd_fd >= 0 && FD_ISSET(g_kbd_fd, &rfds))
			poll_kbd_input();
		if (g_mouse_fd >= 0 && FD_ISSET(g_mouse_fd, &rfds))
			poll_mouse_input();
#endif
		for (i = 0; i < MAX_CLIENTS; i++) {
			if (g_clients[i].active && g_clients[i].fd >= 0 &&
			    FD_ISSET(g_clients[i].fd, &rfds)) {
				process_client_rx(i);
			}
		}
		xdmcp_client_tick();
	}

	if (g_exit_sig != 0)
		fprintf(stderr, "Xfbdev: exiting on signal %d\n", (int)g_exit_sig);
	xdmcp_client_shutdown();
	for (i = 0; i < MAX_CLIENTS; i++)
		close_client(i);
	for (i = 1; i < g_natoms; i++)
		free(g_atoms[i]);
	if (g_root) {
		for (i = 0; i < g_root->nprops; i++)
			free(g_root->props[i].data);
		free(g_root);
		g_root = NULL;
	}
	xfbdev_render_reset_all();
	xfbdev_shutdown_fonts_cursors();
	shutdown_display_and_input();
	return 0;
}
