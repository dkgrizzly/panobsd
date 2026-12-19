/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <sys/time.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xatom.h>

static int g_digital = 0;
static Display *g_dpy;
static Window g_win;
static GC g_gc;
static int g_w = 140, g_h = 140;
static unsigned long g_bg, g_fg, g_acc;

static void draw_clock(void)
{
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	char buf[32];

	XSetForeground(g_dpy, g_gc, g_bg);
	XFillRectangle(g_dpy, g_win, g_gc, 0, 0, (unsigned)g_w, (unsigned)g_h);
	if (!tm)
		return;

	if (g_digital) {
		snprintf(buf, sizeof(buf), "%02d:%02d:%02d", tm->tm_hour, tm->tm_min, tm->tm_sec);
		XSetForeground(g_dpy, g_gc, g_fg);
		XSetBackground(g_dpy, g_gc, g_bg);
		XDrawImageString(g_dpy, g_win, g_gc, 12, g_h / 2 + 5, buf, (int)strlen(buf));
	} else {
		int cx = g_w / 2, cy = g_h / 2;
		int r = ((g_w < g_h ? g_w : g_h) / 2) - 8;
		int i;
		double ha, ma, sa;

		if (r < 12) r = 12;
		XSetForeground(g_dpy, g_gc, g_fg);
		XDrawArc(g_dpy, g_win, g_gc, cx - r, cy - r, (unsigned)(r * 2), (unsigned)(r * 2), 0, 360 * 64);
		for (i = 0; i < 12; i++) {
			double a = (i * 3.14159265 / 6.0) - 1.5707963;
			int x0 = cx + (int)(cos(a) * (r - 6));
			int y0 = cy + (int)(sin(a) * (r - 6));
			int x1 = cx + (int)(cos(a) * (r - 1));
			int y1 = cy + (int)(sin(a) * (r - 1));
			XDrawLine(g_dpy, g_win, g_gc, x0, y0, x1, y1);
		}
		ha = (((tm->tm_hour % 12) + tm->tm_min / 60.0) * 3.14159265 / 6.0) - 1.5707963;
		ma = ((tm->tm_min + tm->tm_sec / 60.0) * 3.14159265 / 30.0) - 1.5707963;
		sa = (tm->tm_sec * 3.14159265 / 30.0) - 1.5707963;
		XDrawLine(g_dpy, g_win, g_gc, cx, cy, cx + (int)(cos(ha) * r * 0.55), cy + (int)(sin(ha) * r * 0.55));
		XDrawLine(g_dpy, g_win, g_gc, cx, cy, cx + (int)(cos(ma) * r * 0.82), cy + (int)(sin(ma) * r * 0.82));
		XSetForeground(g_dpy, g_gc, g_acc);
		XDrawLine(g_dpy, g_win, g_gc, cx, cy, cx + (int)(cos(sa) * r * 0.90), cy + (int)(sin(sa) * r * 0.90));
	}
}

int main(int argc, char **argv)
{
	const char *dname = NULL;
	Atom wm_del;
	XColor sc, ex;
	int i, xfd;

	for (i = 1; i < argc; i++) {
		if ((strcmp(argv[i], "-display") == 0 || strcmp(argv[i], "-d") == 0) && i + 1 < argc)
			dname = argv[++i];
		else if (strcmp(argv[i], "-digital") == 0)
			g_digital = 1;
	}
	if (g_digital) { g_w = 104; g_h = 36; }

	g_dpy = XOpenDisplay(dname);
	if (!g_dpy) {
		fprintf(stderr, "xclock: cannot open display\n");
		return 1;
	}
	g_bg = XAllocNamedColor(g_dpy, DefaultColormap(g_dpy, 0), "white", &sc, &ex) ? sc.pixel : WhitePixel(g_dpy, 0);
	g_fg = XAllocNamedColor(g_dpy, DefaultColormap(g_dpy, 0), "black", &sc, &ex) ? sc.pixel : BlackPixel(g_dpy, 0);
	g_acc = XAllocNamedColor(g_dpy, DefaultColormap(g_dpy, 0), "red", &sc, &ex) ? sc.pixel : g_fg;

	g_win = XCreateSimpleWindow(g_dpy, DefaultRootWindow(g_dpy),
	    460, 40, (unsigned)g_w, (unsigned)g_h, 1, g_fg, g_bg);
	g_gc = XCreateGC(g_dpy, g_win, 0, NULL);
	XStoreName(g_dpy, g_win, "xclock");
	wm_del = XInternAtom(g_dpy, "WM_DELETE_WINDOW", False);
	XSetWMProtocols(g_dpy, g_win, &wm_del, 1);
	XSelectInput(g_dpy, g_win, ExposureMask | StructureNotifyMask);
	XMapWindow(g_dpy, g_win);
	draw_clock();
	XFlush(g_dpy);

	xfd = ConnectionNumber(g_dpy);
	for (;;) {
		fd_set rfds;
		struct timeval tv;
		int pend;

		while ((pend = XPending(g_dpy)) > 0) {
			XEvent ev;
			if (XNextEvent(g_dpy, &ev) != 0) {
				XCloseDisplay(g_dpy);
				return 0;
			}
			if (ev.type == Expose) draw_clock();
			else if (ev.type == ConfigureNotify) {
				g_w = ev.xconfigure.width;
				g_h = ev.xconfigure.height;
				draw_clock();
			} else if (ev.type == ClientMessage && (Atom)ev.xclient.data.l[0] == wm_del) {
				XCloseDisplay(g_dpy);
				return 0;
			}
		}
		if (pend < 0) {
			XCloseDisplay(g_dpy);
			return 0;
		}
		XFlush(g_dpy);
		FD_ZERO(&rfds);
		FD_SET(xfd, &rfds);
		tv.tv_sec = 1;
		tv.tv_usec = 0;
		if (select(xfd + 1, &rfds, NULL, NULL, &tv) == 0)
			draw_clock();
	}
}
