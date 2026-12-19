/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <sys/types.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include "../common/font8x16.h"

#define TERM_COLS   80
#define TERM_ROWS   24
#define MAX_COLS    160
#define MAX_ROWS    60
#define SCROLL_CAP  200

typedef struct {
	char    ch;
	uint8_t fg;
	uint8_t bg;
} TCell;

static Display *g_dpy;
static Window   g_win;
static GC       g_gc;
static Atom     g_wm_delete;
static unsigned long g_pal[16];

static int      g_cols = TERM_COLS;
static int      g_rows = TERM_ROWS;
static int      g_cur_r = 0, g_cur_c = 0;
static uint8_t  g_fg = 7, g_bg = 0;
static TCell    g_cells[MAX_ROWS][MAX_COLS];

static int      g_esc_state = 0;
static int      g_params[8];
static int      g_nparams = 0;
static int      g_cur_param = -1;

static int      g_pty_fd = -1;
static pid_t    g_child_pid = -1;
static uint8_t  g_dirty_row[MAX_ROWS];
static int      g_batch_mode = 0;

static void init_palette(void)
{
	static const char *names[16] = {
		"#000000", "#aa0000", "#00aa00", "#aa5500",
		"#0000aa", "#aa00aa", "#00aaaa", "#cccccc",
		"#555555", "#ff5555", "#55ff55", "#ffff55",
		"#5555ff", "#ff55ff", "#55ffff", "#ffffff",
	};
	int i;
	for (i = 0; i < 16; i++) {
		XColor sc, ex;
		if (XAllocNamedColor(g_dpy, DefaultColormap(g_dpy, 0), names[i], &sc, &ex))
			g_pal[i] = sc.pixel;
		else
			g_pal[i] = (i == 0) ? BlackPixel(g_dpy, 0) : WhitePixel(g_dpy, 0);
	}
}

static void draw_cell(int r, int c, int invert)
{
	TCell cell;
	char buf[2];
	uint8_t fg, bg;
	if (r < 0 || r >= g_rows || c < 0 || c >= g_cols)
		return;
	cell = g_cells[r][c];
	fg = invert ? cell.bg : cell.fg;
	bg = invert ? cell.fg : cell.bg;
	buf[0] = (cell.ch >= 0x20 && cell.ch <= 0x7e) ? cell.ch : ' ';
	buf[1] = '\0';
	XSetForeground(g_dpy, g_gc, g_pal[fg & 15u]);
	XSetBackground(g_dpy, g_gc, g_pal[bg & 15u]);
	XDrawImageString(g_dpy, g_win, g_gc, c * FONT_W, r * FONT_H + FONT_ASCENT, buf, 1);
}

static void redraw_row(int r)
{
	int run_start = 0;
	if (r < 0 || r >= g_rows)
		return;
	while (run_start < g_cols) {
		uint8_t fg = g_cells[r][run_start].fg;
		uint8_t bg = g_cells[r][run_start].bg;
		char line[MAX_COLS + 1];
		int n = 0, c;
		for (c = run_start; c < g_cols; c++) {
			if (r == g_cur_r && c == g_cur_c)
				break;
			if (g_cells[r][c].fg != fg || g_cells[r][c].bg != bg)
				break;
			line[n++] = (g_cells[r][c].ch >= 0x20 && g_cells[r][c].ch <= 0x7e) ?
			    g_cells[r][c].ch : ' ';
		}
		if (n > 0) {
			XSetForeground(g_dpy, g_gc, g_pal[fg & 15u]);
			XSetBackground(g_dpy, g_gc, g_pal[bg & 15u]);
			XDrawImageString(g_dpy, g_win, g_gc,
			    run_start * FONT_W, r * FONT_H + FONT_ASCENT, line, n);
			run_start += n;
		} else {
			draw_cell(r, run_start, (r == g_cur_r && run_start == g_cur_c));
			run_start++;
		}
	}
}

static void redraw_all(void)
{
	int r;
	for (r = 0; r < g_rows; r++)
		redraw_row(r);
}

static void clear_range(int r0, int c0, int r1, int c1)
{
	int r, c;
	if (r0 < 0) r0 = 0;
	if (r1 >= g_rows) r1 = g_rows - 1;
	for (r = r0; r <= r1; r++) {
		int cs = (r == r0) ? c0 : 0;
		int ce = (r == r1) ? c1 : g_cols - 1;
		for (c = cs; c <= ce; c++) {
			g_cells[r][c].ch = ' ';
			g_cells[r][c].fg = g_fg;
			g_cells[r][c].bg = g_bg;
		}
	}
}

static void scroll_up(void)
{
	int r, c;
	for (r = 1; r < g_rows; r++)
		for (c = 0; c < g_cols; c++)
			g_cells[r - 1][c] = g_cells[r][c];
	for (c = 0; c < g_cols; c++) {
		g_cells[g_rows - 1][c].ch = ' ';
		g_cells[g_rows - 1][c].fg = g_fg;
		g_cells[g_rows - 1][c].bg = g_bg;
	}
	g_cur_r = g_rows - 1;
	if (g_batch_mode) {
		for (r = 0; r < g_rows; r++)
			g_dirty_row[r] = 1;
		return;
	}
	XCopyArea(g_dpy, g_win, g_win, g_gc,
	    0, FONT_H, (unsigned)(g_cols * FONT_W), (unsigned)((g_rows - 1) * FONT_H), 0, 0);
	XSetForeground(g_dpy, g_gc, g_pal[g_bg & 15u]);
	XFillRectangle(g_dpy, g_win, g_gc,
	    0, (g_rows - 1) * FONT_H, (unsigned)(g_cols * FONT_W), FONT_H);
}

static void apply_sgr(int code)
{
	if (code == 0) { g_fg = 7; g_bg = 0; }
	else if (code == 1) { if (g_fg < 8) g_fg |= 8; }
	else if (code >= 30 && code <= 37) g_fg = (uint8_t)((g_fg & 8u) | (code - 30));
	else if (code >= 40 && code <= 47) g_bg = (uint8_t)(code - 40);
	else if (code >= 90 && code <= 97) g_fg = (uint8_t)(8 + (code - 90));
}

static void term_putc(unsigned char ch)
{
	int p0 = (g_nparams > 0 && g_params[0] > 0) ? g_params[0] : 1;
	int p1 = (g_nparams > 1 && g_params[1] > 0) ? g_params[1] : 1;

	if (g_esc_state == 1) {
		if (ch == '[') {
			g_esc_state = 2;
			g_nparams = 0;
			g_cur_param = -1;
			memset(g_params, 0, sizeof(g_params));
		} else {
			g_esc_state = 0;
		}
		return;
	}
	if (g_esc_state >= 2) {
		if (ch >= '0' && ch <= '9') {
			if (g_cur_param < 0) g_cur_param = 0;
			g_cur_param = g_cur_param * 10 + (ch - '0');
			return;
		}
		if (ch == '?') { g_esc_state = 3; return; }
		if (ch == ';') {
			if (g_nparams < 8) g_params[g_nparams++] = (g_cur_param < 0) ? 0 : g_cur_param;
			g_cur_param = -1;
			return;
		}
		if (g_cur_param >= 0 && g_nparams < 8)
			g_params[g_nparams++] = g_cur_param;
		g_esc_state = 0;
		if (!g_batch_mode)
			draw_cell(g_cur_r, g_cur_c, 0);
		switch (ch) {
		case 'A': g_cur_r = (g_cur_r > p0) ? (g_cur_r - p0) : 0; break;
		case 'B': g_cur_r = (g_cur_r + p0 < g_rows) ? (g_cur_r + p0) : g_rows - 1; break;
		case 'C': g_cur_c = (g_cur_c + p0 < g_cols) ? (g_cur_c + p0) : g_cols - 1; break;
		case 'D': g_cur_c = (g_cur_c > p0) ? (g_cur_c - p0) : 0; break;
		case 'H':
		case 'f':
			g_cur_r = (p0 - 1 < g_rows) ? (p0 - 1) : g_rows - 1;
			g_cur_c = (p1 - 1 < g_cols) ? (p1 - 1) : g_cols - 1;
			break;
		case 'J': {
			int r0;
			if (g_nparams > 0 && g_params[0] == 2) {
				clear_range(0, 0, g_rows - 1, g_cols - 1);
				g_cur_r = g_cur_c = 0;
				r0 = 0;
			} else {
				clear_range(g_cur_r, g_cur_c, g_rows - 1, g_cols - 1);
				r0 = g_cur_r;
			}
			if (g_batch_mode) {
				int rr;
				for (rr = r0; rr < g_rows; rr++)
					g_dirty_row[rr] = 1;
			} else {
				redraw_all();
			}
			break;
		}
		case 'K':
			clear_range(g_cur_r, g_cur_c, g_cur_r, g_cols - 1);
			if (g_batch_mode)
				g_dirty_row[g_cur_r] = 1;
			else
				redraw_row(g_cur_r);
			break;
		case 'm': {
			int i;
			if (g_nparams == 0) apply_sgr(0);
			for (i = 0; i < g_nparams; i++) apply_sgr(g_params[i]);
			break;
		}
		}
		if (!g_batch_mode)
			draw_cell(g_cur_r, g_cur_c, 1);
		return;
	}

	if (!g_batch_mode)
		draw_cell(g_cur_r, g_cur_c, 0);
	if (ch == 0x1b) {
		g_esc_state = 1;
	} else if (ch == '\r') {
		g_cur_c = 0;
	} else if (ch == '\n') {
		if (++g_cur_r >= g_rows) scroll_up();
	} else if (ch == '\b') {
		if (g_cur_c > 0) g_cur_c--;
	} else if (ch == '\t') {
		g_cur_c = ((g_cur_c + 8) & ~7);
		if (g_cur_c >= g_cols) g_cur_c = g_cols - 1;
	} else if (ch >= 0x20 && ch <= 0x7e) {
		g_cells[g_cur_r][g_cur_c].ch = (char)ch;
		g_cells[g_cur_r][g_cur_c].fg = g_fg;
		g_cells[g_cur_r][g_cur_c].bg = g_bg;
		if (g_batch_mode)
			g_dirty_row[g_cur_r] = 1;
		else
			draw_cell(g_cur_r, g_cur_c, 0);
		if (++g_cur_c >= g_cols) {
			g_cur_c = 0;
			if (++g_cur_r >= g_rows) scroll_up();
		}
	}
	if (!g_batch_mode)
		draw_cell(g_cur_r, g_cur_c, 1);
}

static int open_pty_pair(char slave_name[32])
{
	static const char hex[] = "0123456789abcdef";
	int i;
	for (i = 0; i < 16; i++) {
		char mpath[32];
		int mfd;
		snprintf(mpath, sizeof(mpath), "/dev/ptyp%c", hex[i]);
		mfd = open(mpath, O_RDWR | O_NOCTTY);
		if (mfd >= 0) {
			snprintf(slave_name, 32, "/dev/ttyp%c", hex[i]);
			return mfd;
		}
	}
	return -1;
}

static void update_pty_winsz(void)
{
	struct winsize ws;
	if (g_pty_fd < 0)
		return;
	memset(&ws, 0, sizeof(ws));
	ws.ws_row = (unsigned short)g_rows;
	ws.ws_col = (unsigned short)g_cols;
	ws.ws_xpixel = (unsigned short)(g_cols * FONT_W);
	ws.ws_ypixel = (unsigned short)(g_rows * FONT_H);
	(void)ioctl(g_pty_fd, TIOCSWINSZ, &ws);
}

int main(int argc, char **argv)
{
	const char *dname = NULL;
	char slave_name[32];
	int i, xfd;

	for (i = 1; i < argc - 1; i++) {
		if (strcmp(argv[i], "-display") == 0)
			dname = argv[i + 1];
	}

	signal(SIGPIPE, SIG_IGN);

	g_dpy = XOpenDisplay(dname);
	if (!g_dpy) {
		fprintf(stderr, "xterm: cannot open display\n");
		return 1;
	}
	init_palette();
	clear_range(0, 0, MAX_ROWS - 1, MAX_COLS - 1);

	{
		int wx = 40, wy = 40;
		if (DisplayWidth(g_dpy, 0) <= 640) {
			g_cols = 76;
			g_rows = 24;
			wx = 8;
			wy = 8;
		}
		g_win = XCreateSimpleWindow(g_dpy, DefaultRootWindow(g_dpy),
		    wx, wy, (unsigned)(g_cols * FONT_W), (unsigned)(g_rows * FONT_H),
		    1, g_pal[7], g_pal[0]);
	}
	g_gc = XCreateGC(g_dpy, g_win, 0, NULL);
	XStoreName(g_dpy, g_win, "xterm");
	g_wm_delete = XInternAtom(g_dpy, "WM_DELETE_WINDOW", False);
	XSetWMProtocols(g_dpy, g_win, &g_wm_delete, 1);
	XSelectInput(g_dpy, g_win, ExposureMask | KeyPressMask | StructureNotifyMask);
	XMapWindow(g_dpy, g_win);
	XFlush(g_dpy);

	g_pty_fd = open_pty_pair(slave_name);
	if (g_pty_fd < 0) {
		fprintf(stderr, "xterm: no available /dev/pty\n");
		XCloseDisplay(g_dpy);
		return 1;
	}
	update_pty_winsz();

	xfd = ConnectionNumber(g_dpy);

	g_child_pid = fork();
	if (g_child_pid == 0) {
		int sfd;
		close(xfd);
		setsid();
		sfd = open(slave_name, O_RDWR);
		if (sfd >= 0) {
			(void)ioctl(sfd, TIOCSCTTY, 0);
			dup2(sfd, 0);
			dup2(sfd, 1);
			dup2(sfd, 2);
			if (sfd > 2) close(sfd);
		}
		close(g_pty_fd);
		setenv("TERM", "vt100", 1);
		execl("/bin/sh", "sh", "-i", (char *)NULL);
		_exit(127);
	}
	fcntl(g_pty_fd, F_SETFL, O_NONBLOCK);

	for (;;) {
		fd_set rfds;
		int maxfd = (xfd > g_pty_fd) ? xfd : g_pty_fd;
		int pend;
		struct timeval tv;

		while ((pend = XPending(g_dpy)) > 0) {
			XEvent ev;
			if (XNextEvent(g_dpy, &ev) != 0)
				goto done;
			if (ev.type == Expose) {
				if (ev.xexpose.count > 0)
					continue;
				while (XCheckTypedWindowEvent(g_dpy, g_win, Expose, &ev))
					;
				redraw_all();
			} else if (ev.type == ConfigureNotify) {
				int nc = ev.xconfigure.width / FONT_W;
				int nr = ev.xconfigure.height / FONT_H;
				if (nc < 20) nc = 20; if (nc > MAX_COLS) nc = MAX_COLS;
				if (nr < 4) nr = 4; if (nr > MAX_ROWS) nr = MAX_ROWS;
				if (nc != g_cols || nr != g_rows) {
					g_cols = nc; g_rows = nr;
					if (g_cur_r >= g_rows) g_cur_r = g_rows - 1;
					if (g_cur_c >= g_cols) g_cur_c = g_cols - 1;
					update_pty_winsz();
					redraw_all();
				}
			} else if (ev.type == KeyPress) {
				char buf[32];
				KeySym ks = NoSymbol;
				int n = XLookupString(&ev.xkey, buf, sizeof(buf), &ks, NULL);
				if (n > 0)
					(void)write(g_pty_fd, buf, (size_t)n);
				else if (ks == XK_Up) (void)write(g_pty_fd, "\x1b[A", 3);
				else if (ks == XK_Down) (void)write(g_pty_fd, "\x1b[B", 3);
				else if (ks == XK_Right) (void)write(g_pty_fd, "\x1b[C", 3);
				else if (ks == XK_Left) (void)write(g_pty_fd, "\x1b[D", 3);
				else if (ks == XK_Delete) (void)write(g_pty_fd, "\x7f", 1);
			} else if (ev.type == ClientMessage &&
			    (Atom)ev.xclient.data.l[0] == g_wm_delete) {
				goto done;
			}
		}
		if (pend < 0)
			goto done;
		XFlush(g_dpy);

		FD_ZERO(&rfds);
		FD_SET(xfd, &rfds);
		FD_SET(g_pty_fd, &rfds);
		tv.tv_sec = 0;
		tv.tv_usec = 100000;
		if (select(maxfd + 1, &rfds, NULL, NULL, &tv) < 0) {
			if (errno == EINTR) continue;
			break;
		}
		if (FD_ISSET(g_pty_fd, &rfds)) {
			char rbuf[512];
			ssize_t n = read(g_pty_fd, rbuf, sizeof(rbuf));
			if (n <= 0) {
				if (n < 0 && (errno == EINTR || errno == EAGAIN))
					continue;
				break;
			}
			draw_cell(g_cur_r, g_cur_c, 0);
			memset(g_dirty_row, 0, sizeof(g_dirty_row));
			g_batch_mode = 1;
			for (i = 0; i < (int)n; i++)
				term_putc((unsigned char)rbuf[i]);
			g_batch_mode = 0;
			for (i = 0; i < g_rows; i++) {
				if (g_dirty_row[i])
					redraw_row(i);
			}
			if (!g_dirty_row[g_cur_r])
				draw_cell(g_cur_r, g_cur_c, 1);
			XFlush(g_dpy);
		}
		if (g_child_pid > 0 && waitpid(g_child_pid, NULL, WNOHANG) == g_child_pid)
			break;
	}

done:
	if (g_pty_fd >= 0) close(g_pty_fd);
	XCloseDisplay(g_dpy);
	return 0;
}
