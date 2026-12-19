/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xrandr.h>

#define TITLE_H      22
#define CLOSE_W      18
#define GRIP_W       10
#define MAX_MANAGED  48

typedef struct {
	Window frame;
	Window titlebar;
	Window closebtn;
	Window client;
	int    x, y, w, h;
	char   name[64];
} ManagedWin;

static Display   *g_dpy;
static Window     g_root;
static GC         g_gc;
static ManagedWin g_managed[MAX_MANAGED];
static int        g_nmanaged = 0;
static Window     g_focused = None;
static Atom       g_wm_protocols;
static Atom       g_wm_delete;
static unsigned long g_px_active, g_px_inact, g_px_border, g_px_text, g_px_close;
static unsigned long g_px_menu_bg, g_px_menu_fg, g_px_menu_hi;

static Window g_menu = None;
static int    g_menu_open = 0;
static int    g_menu_hover = -1;
static int    g_menu_x = 0, g_menu_y = 0;

struct menu_item {
	const char *label;
	const char *cmd;
	int         action; /* 0=exec, 1=refresh, 2=exit */
};

static const struct menu_item g_menu_items[] = {
	{ "New xterm",       "/usr/X11R6/bin/xterm &",          0 },
	{ "Clock",           "/usr/X11R6/bin/xclock &",         0 },
	{ "Mode 640x480",    "/usr/X11R6/bin/xrandr -s 640x480", 0 },
	{ "Mode 800x600",    "/usr/X11R6/bin/xrandr -s 800x600", 0 },
	{ "Mode 1024x768",   "/usr/X11R6/bin/xrandr -s 1024x768",0 },
	{ "Refresh Screen",  NULL,                               1 },
	{ "Exit X11",        NULL,                               2 },
};
#define NUM_MENU_ITEMS (int)(sizeof(g_menu_items) / sizeof(g_menu_items[0]))
#define MENU_W 160
#define MENU_ROW_H 22

static void sigchld_reap(int sig)
{
	(void)sig;
	while (waitpid(-1, NULL, WNOHANG) > 0)
		;
}

static unsigned long alloc_color_str(const char *name, unsigned long fallback)
{
	XColor sc, ex;
	if (XAllocNamedColor(g_dpy, DefaultColormap(g_dpy, 0), name, &sc, &ex))
		return sc.pixel;
	return fallback;
}

static ManagedWin *find_by_client(Window c)
{
	int i;
	for (i = 0; i < g_nmanaged; i++)
		if (g_managed[i].client == c) return &g_managed[i];
	return NULL;
}

static ManagedWin *find_by_frame(Window f)
{
	int i;
	for (i = 0; i < g_nmanaged; i++)
		if (g_managed[i].frame == f || g_managed[i].titlebar == f || g_managed[i].closebtn == f)
			return &g_managed[i];
	return NULL;
}

static void draw_titlebar(ManagedWin *mw)
{
	int active = (mw->client == g_focused);
	unsigned long bg = active ? g_px_active : g_px_inact;
	XSetForeground(g_dpy, g_gc, bg);
	XFillRectangle(g_dpy, mw->titlebar, g_gc, 0, 0, (unsigned)mw->w, TITLE_H);
	XSetForeground(g_dpy, g_gc, g_px_border);
	XDrawLine(g_dpy, mw->titlebar, g_gc, 0, TITLE_H - 1, mw->w, TITLE_H - 1);

	XSetForeground(g_dpy, g_gc, g_px_text);
	XSetBackground(g_dpy, g_gc, bg);
	XDrawImageString(g_dpy, mw->titlebar, g_gc, 6, 16,
	    mw->name[0] ? mw->name : "PanoBSD",
	    (int)strlen(mw->name[0] ? mw->name : "PanoBSD"));
}

static void draw_closebtn(ManagedWin *mw)
{
	XSetForeground(g_dpy, g_gc, g_px_close);
	XFillRectangle(g_dpy, mw->closebtn, g_gc, 0, 0, CLOSE_W, CLOSE_W);
	XSetForeground(g_dpy, g_gc, g_px_text);
	XDrawRectangle(g_dpy, mw->closebtn, g_gc, 0, 0, CLOSE_W - 1, CLOSE_W - 1);
	XDrawLine(g_dpy, mw->closebtn, g_gc, 4, 4, CLOSE_W - 5, CLOSE_W - 5);
	XDrawLine(g_dpy, mw->closebtn, g_gc, CLOSE_W - 5, 4, 4, CLOSE_W - 5);
}

static void draw_frame(ManagedWin *mw)
{
	draw_titlebar(mw);
	draw_closebtn(mw);
}

static void focus_window(ManagedWin *mw)
{
	Window prev = g_focused;
	ManagedWin *pmw;
	g_focused = mw ? mw->client : PointerRoot;
	XSetInputFocus(g_dpy, mw ? mw->client : PointerRoot, RevertToPointerRoot, CurrentTime);
	if (mw) {
		if (mw->client != prev)
			XRaiseWindow(g_dpy, mw->frame);
		draw_titlebar(mw);
	}
	if (prev != None && prev != (mw ? mw->client : None)) {
		pmw = find_by_client(prev);
		if (pmw) draw_titlebar(pmw);
	}
}

static void manage_window(Window cw)
{
	XWindowAttributes wa;
	ManagedWin *mw;
	char *title = NULL;
	static int cascade = 40;

	if (find_by_client(cw) || g_nmanaged >= MAX_MANAGED)
		return;
	if (!XGetWindowAttributes(g_dpy, cw, &wa) || wa.override_redirect)
		return;

	mw = &g_managed[g_nmanaged++];
	memset(mw, 0, sizeof(*mw));
	mw->client = cw;
	mw->w = (wa.width > 0) ? wa.width : 320;
	mw->h = (wa.height > 0) ? wa.height : 200;
	mw->x = (wa.x > 0) ? wa.x : cascade;
	mw->y = (wa.y > TITLE_H) ? wa.y : cascade;
	{
		int scr_w = DisplayWidth(g_dpy, 0);
		int scr_h = DisplayHeight(g_dpy, 0);
		if (mw->w > scr_w - 4) mw->w = scr_w - 4;
		if (mw->h > scr_h - TITLE_H - 4) mw->h = scr_h - TITLE_H - 4;
		if (mw->w < 64) mw->w = 64;
		if (mw->h < 40) mw->h = 40;
		if (mw->x + mw->w + 4 > scr_w) mw->x = scr_w - mw->w - 4;
		if (mw->y + mw->h + TITLE_H + 4 > scr_h) mw->y = scr_h - mw->h - TITLE_H - 4;
		if (mw->x < 0) mw->x = 0;
		if (mw->y < 0) mw->y = 0;
	}
	cascade = (cascade + 28) % 240 + 30;

	if (XFetchName(g_dpy, cw, &title) && title) {
		snprintf(mw->name, sizeof(mw->name), "%s", title);
		XFree(title);
	} else {
		snprintf(mw->name, sizeof(mw->name), "Window");
	}

	mw->frame = XCreateSimpleWindow(g_dpy, g_root, mw->x, mw->y,
	    (unsigned)mw->w, (unsigned)(mw->h + TITLE_H), 2, g_px_border, g_px_inact);
	mw->titlebar = XCreateSimpleWindow(g_dpy, mw->frame, 0, 0,
	    (unsigned)mw->w, TITLE_H, 0, g_px_border, g_px_inact);
	mw->closebtn = XCreateSimpleWindow(g_dpy, mw->titlebar,
	    mw->w - CLOSE_W - 2, 2, CLOSE_W, CLOSE_W, 0, g_px_border, g_px_close);

	XSelectInput(g_dpy, mw->frame, SubstructureRedirectMask | SubstructureNotifyMask | ButtonPressMask);
	XSelectInput(g_dpy, mw->titlebar, ExposureMask | ButtonPressMask | ButtonReleaseMask | Button1MotionMask);
	XSelectInput(g_dpy, mw->closebtn, ExposureMask | ButtonPressMask);
	XSelectInput(g_dpy, cw, PropertyChangeMask);

	XReparentWindow(g_dpy, cw, mw->frame, 0, TITLE_H);
	XMoveResizeWindow(g_dpy, cw, 0, TITLE_H, (unsigned)mw->w, (unsigned)mw->h);
	XMapWindow(g_dpy, mw->titlebar);
	XMapWindow(g_dpy, mw->closebtn);
	XMapWindow(g_dpy, cw);
	XMapWindow(g_dpy, mw->frame);
	focus_window(mw);
}

static void unmanage_window(Window cw)
{
	int i;
	for (i = 0; i < g_nmanaged; i++) {
		if (g_managed[i].client == cw) {
			XDestroyWindow(g_dpy, g_managed[i].frame);
			if (g_focused == cw)
				g_focused = PointerRoot;
			g_managed[i] = g_managed[--g_nmanaged];
			if (g_nmanaged > 0)
				focus_window(&g_managed[g_nmanaged - 1]);
			else
				XSetInputFocus(g_dpy, PointerRoot, RevertToPointerRoot, CurrentTime);
			return;
		}
	}
}

static void close_managed_client(ManagedWin *mw)
{
	XEvent ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = ClientMessage;
	ev.xclient.window = mw->client;
	ev.xclient.message_type = g_wm_protocols;
	ev.xclient.format = 32;
	ev.xclient.data.l[0] = (long)g_wm_delete;
	ev.xclient.data.l[1] = CurrentTime;
	XSendEvent(g_dpy, mw->client, False, NoEventMask, &ev);
	XFlush(g_dpy);
}

static void draw_menu(void)
{
	int i;
	if (!g_menu_open)
		return;
	XSetForeground(g_dpy, g_gc, g_px_menu_bg);
	XFillRectangle(g_dpy, g_menu, g_gc, 0, 0, MENU_W, NUM_MENU_ITEMS * MENU_ROW_H);
	for (i = 0; i < NUM_MENU_ITEMS; i++) {
		unsigned long bg = (i == g_menu_hover) ? g_px_menu_hi : g_px_menu_bg;
		XSetForeground(g_dpy, g_gc, bg);
		XFillRectangle(g_dpy, g_menu, g_gc, 0, i * MENU_ROW_H, MENU_W, MENU_ROW_H);
		XSetForeground(g_dpy, g_gc, g_px_menu_fg);
		XSetBackground(g_dpy, g_gc, bg);
		XDrawImageString(g_dpy, g_menu, g_gc, 8, i * MENU_ROW_H + 16,
		    g_menu_items[i].label, (int)strlen(g_menu_items[i].label));
	}
}

static void spawn_bg(const char *cmd)
{
	pid_t pid = fork();
	if (pid == 0) {
		close(ConnectionNumber(g_dpy));
		setsid();
		execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
		_exit(127);
	}
}

int main(int argc, char **argv)
{
	const char *dname = NULL;
	int i;
	int dragging = 0, resizing = 0;
	ManagedWin *drag_mw = NULL;
	int drag_sx = 0, drag_sy = 0, orig_x = 0, orig_y = 0, orig_w = 0, orig_h = 0;

	for (i = 1; i < argc - 1; i++) {
		if (strcmp(argv[i], "-display") == 0)
			dname = argv[i + 1];
	}

	signal(SIGCHLD, sigchld_reap);
	g_dpy = XOpenDisplay(dname);
	if (!g_dpy) {
		fprintf(stderr, "twm: cannot open display\n");
		return 1;
	}
	g_root = DefaultRootWindow(g_dpy);
	g_gc = XCreateGC(g_dpy, g_root, 0, NULL);

	g_px_active  = alloc_color_str("steelblue", WhitePixel(g_dpy, 0));
	g_px_inact   = alloc_color_str("darkgray",  BlackPixel(g_dpy, 0));
	g_px_border  = alloc_color_str("black",     BlackPixel(g_dpy, 0));
	g_px_text    = alloc_color_str("white",     WhitePixel(g_dpy, 0));
	g_px_close   = alloc_color_str("red",       BlackPixel(g_dpy, 0));
	g_px_menu_bg = alloc_color_str("lightgray", WhitePixel(g_dpy, 0));
	g_px_menu_fg = alloc_color_str("black",     BlackPixel(g_dpy, 0));
	g_px_menu_hi = alloc_color_str("steelblue", BlackPixel(g_dpy, 0));

	g_wm_protocols = XInternAtom(g_dpy, "WM_PROTOCOLS", False);
	g_wm_delete = XInternAtom(g_dpy, "WM_DELETE_WINDOW", False);

	XSelectInput(g_dpy, g_root,
	    SubstructureRedirectMask | SubstructureNotifyMask | ButtonPressMask | ExposureMask);

	{
		XSetWindowAttributes swa;
		memset(&swa, 0, sizeof(swa));
		swa.override_redirect = True;
		swa.background_pixel = g_px_menu_bg;
		swa.border_pixel = g_px_border;
		swa.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask;
		g_menu = XCreateWindow(g_dpy, g_root, 0, 0, MENU_W, NUM_MENU_ITEMS * MENU_ROW_H,
		    1, CopyFromParent, InputOutput, CopyFromParent,
		    CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &swa);
	}

	{
		Window rr, pr, *kids = NULL;
		unsigned int nk = 0, k;
		if (XQueryTree(g_dpy, g_root, &rr, &pr, &kids, &nk) && kids) {
			for (k = 0; k < nk; k++)
				manage_window(kids[k]);
			XFree(kids);
		}
	}

	for (;;) {
		XEvent ev;
		if (XNextEvent(g_dpy, &ev) != 0)
			break;

		switch (ev.type) {
		case MapRequest:
			manage_window(ev.xmaprequest.window);
			break;

		case ConfigureRequest: {
			XWindowChanges ch;
			ManagedWin *mw = find_by_client(ev.xconfigurerequest.window);
			memset(&ch, 0, sizeof(ch));
			if (mw) {
				int ow = mw->w, oh = mw->h;
				if (ev.xconfigurerequest.value_mask & CWWidth)
					mw->w = ev.xconfigurerequest.width;
				if (ev.xconfigurerequest.value_mask & CWHeight)
					mw->h = ev.xconfigurerequest.height;
				if (mw->w != ow || mw->h != oh) {
					XMoveResizeWindow(g_dpy, mw->frame, mw->x, mw->y,
					    (unsigned)mw->w, (unsigned)(mw->h + TITLE_H));
					XMoveResizeWindow(g_dpy, mw->titlebar, 0, 0, (unsigned)mw->w, TITLE_H);
					XMoveWindow(g_dpy, mw->closebtn, mw->w - CLOSE_W - 2, 2);
					XMoveResizeWindow(g_dpy, mw->client, 0, TITLE_H,
					    (unsigned)mw->w, (unsigned)mw->h);
					draw_frame(mw);
				}
			} else {
				ch.x = ev.xconfigurerequest.x;
				ch.y = ev.xconfigurerequest.y;
				ch.width = ev.xconfigurerequest.width;
				ch.height = ev.xconfigurerequest.height;
				XConfigureWindow(g_dpy, ev.xconfigurerequest.window,
				    (unsigned)ev.xconfigurerequest.value_mask, &ch);
			}
			break;
		}

		case UnmapNotify:
		case DestroyNotify: {
			Window w = (ev.type == UnmapNotify) ? ev.xunmap.window : ev.xdestroywindow.window;
			if (find_by_client(w))
				unmanage_window(w);
			break;
		}

		case PropertyNotify: {
			ManagedWin *mw = find_by_client(ev.xproperty.window);
			if (mw && ev.xproperty.atom == XA_WM_NAME) {
				char *title = NULL;
				if (XFetchName(g_dpy, mw->client, &title) && title) {
					snprintf(mw->name, sizeof(mw->name), "%s", title);
					XFree(title);
					draw_frame(mw);
				}
			}
			break;
		}

		case Expose:
			if (ev.xexpose.count > 0)
				break;
			while (XCheckTypedWindowEvent(g_dpy, ev.xexpose.window, Expose, &ev))
				;
			if (ev.xexpose.window == g_menu) {
				draw_menu();
			} else {
				ManagedWin *mw = find_by_frame(ev.xexpose.window);
				if (mw) {
					if (ev.xexpose.window == mw->titlebar)
						draw_titlebar(mw);
					else if (ev.xexpose.window == mw->closebtn)
						draw_closebtn(mw);
				}
			}
			break;

		case ButtonPress:
			if (ev.xbutton.window == g_root && ev.xbutton.button == Button3) {
				g_menu_x = ev.xbutton.x_root;
				g_menu_y = ev.xbutton.y_root;
				g_menu_hover = -1;
				g_menu_open = 1;
				XMoveWindow(g_dpy, g_menu, g_menu_x, g_menu_y);
				XMapWindow(g_dpy, g_menu);
				XRaiseWindow(g_dpy, g_menu);
				XGrabPointer(g_dpy, g_menu, False,
				    ButtonReleaseMask | PointerMotionMask | ButtonPressMask,
				    GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
				draw_menu();
			} else if (ev.xbutton.window == g_menu && g_menu_open) {
				int idx = ev.xbutton.y / MENU_ROW_H;
				XUngrabPointer(g_dpy, CurrentTime);
				XUnmapWindow(g_dpy, g_menu);
				g_menu_open = 0;
				if (idx >= 0 && idx < NUM_MENU_ITEMS) {
					if (g_menu_items[idx].action == 0 && g_menu_items[idx].cmd)
						spawn_bg(g_menu_items[idx].cmd);
					else if (g_menu_items[idx].action == 1)
						XClearWindow(g_dpy, g_root);
					else if (g_menu_items[idx].action == 2) {
						XCloseDisplay(g_dpy);
						return 0;
					}
				}
			} else {
				ManagedWin *mw = find_by_frame(ev.xbutton.window);
				if (mw) {
					focus_window(mw);
					if (ev.xbutton.window == mw->closebtn) {
						close_managed_client(mw);
					} else if (ev.xbutton.window == mw->titlebar) {
						drag_mw = mw;
						drag_sx = ev.xbutton.x_root;
						drag_sy = ev.xbutton.y_root;
						orig_x = mw->x; orig_y = mw->y;
						orig_w = mw->w; orig_h = mw->h;
						resizing = (ev.xbutton.x >= mw->w - CLOSE_W - GRIP_W);
						dragging = !resizing;
						XGrabPointer(g_dpy, mw->titlebar, False,
						    ButtonReleaseMask | PointerMotionMask,
						    GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
					}
				}
			}
			break;

		case MotionNotify:
			if (g_menu_open && ev.xmotion.window == g_menu) {
				int row = ev.xmotion.y / MENU_ROW_H;
				if (row != g_menu_hover) {
					g_menu_hover = row;
					draw_menu();
				}
			} else if ((dragging || resizing) && drag_mw) {
				int dx = ev.xmotion.x_root - drag_sx;
				int dy = ev.xmotion.y_root - drag_sy;
				if (dragging) {
					drag_mw->x = orig_x + dx;
					drag_mw->y = orig_y + dy;
					XMoveWindow(g_dpy, drag_mw->frame, drag_mw->x, drag_mw->y);
				} else {
					int nw = orig_w + dx;
					int nh = orig_h + dy;
					if (nw < 80) nw = 80;
					if (nh < 60) nh = 60;
					drag_mw->w = nw;
					drag_mw->h = nh;
					XMoveResizeWindow(g_dpy, drag_mw->frame, drag_mw->x, drag_mw->y,
					    (unsigned)nw, (unsigned)(nh + TITLE_H));
					XMoveResizeWindow(g_dpy, drag_mw->titlebar, 0, 0, (unsigned)nw, TITLE_H);
					XMoveWindow(g_dpy, drag_mw->closebtn, nw - CLOSE_W - 2, 2);
					XMoveResizeWindow(g_dpy, drag_mw->client, 0, TITLE_H,
					    (unsigned)nw, (unsigned)nh);
					draw_frame(drag_mw);
				}
			}
			break;

		case ButtonRelease:
			if (dragging || resizing) {
				XUngrabPointer(g_dpy, CurrentTime);
				dragging = resizing = 0;
				drag_mw = NULL;
			}
			break;
		}
	}
	XCloseDisplay(g_dpy);
	return 0;
}
