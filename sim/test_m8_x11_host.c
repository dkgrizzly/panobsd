// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * PanoBSD M8 Host Unit & Wire-Protocol Integration Test
 *
 * Launches Xfbdev -mock 800x600 -nolisten tcp -display :9 and exercises
 * core X11R6 primitives, pixel readback (FillRectangle / CopyArea /
 * DrawString / PutImage / GetImage), Atoms & Properties, SubstructureRedirect
 * reparenting WM handshake, and XRandR live mode switching (800x600 -> 1024x768).
 */

#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/extensions/Xrandr.h>

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__); \
		goto fail; \
	} \
} while (0)

static pid_t server_pid = -1;

static int stop_server(void)
{
	int rc = 0;
	if (server_pid > 0) {
		int st = 0;
		kill(server_pid, SIGTERM);
		if (waitpid(server_pid, &st, 0) < 0) {
			kill(server_pid, SIGKILL);
			waitpid(server_pid, &st, 0);
			rc = -1;
		} else if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
			fprintf(stderr, "FAIL: Xfbdev exited abnormally (status=0x%x)\n", st);
			rc = -1;
		}
		server_pid = -1;
	}
	return rc;
}

static void atexit_stop_server(void)
{
	(void)stop_server();
}

int main(void)
{
	const char *srv_path = "./build/x11_host/Xfbdev";
	Display *dpy = NULL;
	Display *wm = NULL;
	Window root = None, w1 = None, w2 = None, frame = None;
	GC gc = None;
	XColor sc_red, ex_red, sc_blue, ex_blue;
	XImage *img = NULL, *rimg = NULL;
	uint16_t *putbuf = NULL;
	char *fetched_name = NULL;
	Atom test_atom = None, act_type = None;
	int act_fmt = 0;
	unsigned long nitems = 0, bytes_after = 0;
	unsigned char *prop_data = NULL;
	XRRScreenConfiguration *sc = NULL;
	XRRScreenSize *sizes = NULL;
	int nsizes = 0, target_idx = -1, i;
	int rr_ev = 0, rr_err = 0, rr_maj = 0, rr_min = 0;
	Rotation cur_rot = RR_Rotate_0;
	SizeID cur_sz = 0;
	int got_map_req = 0, got_rr_notify = 0;
	XEvent ev;

	mkdir("build/x11_sock", 0755);
	setenv("PANOBSD_X11_SOCKDIR", "build/x11_sock", 1);
	unlink("build/x11_sock/X9");
	server_pid = fork();
	if (server_pid < 0) {
		perror("fork");
		return 1;
	}
	if (server_pid == 0) {
		execl(srv_path, "Xfbdev", "-mock", "800x600", "-nolisten", "tcp", "-display", ":9", (char *)NULL);
		perror("execl Xfbdev");
		_exit(127);
	}
	atexit(atexit_stop_server);

	for (i = 0; i < 100; i++) {
		dpy = XOpenDisplay(":9");
		if (dpy)
			break;
		usleep(20000);
	}
	CHECK(dpy != NULL, "XOpenDisplay(:9) failed");
	CHECK(DefaultDepth(dpy, 0) == 16, "initial DefaultDepth != 16");
	CHECK(DisplayWidth(dpy, 0) == 800, "initial DisplayWidth != 800");
	CHECK(DisplayHeight(dpy, 0) == 600, "initial DisplayHeight != 600");

	root = DefaultRootWindow(dpy);
	CHECK(root != None, "DefaultRootWindow == None");
	gc = DefaultGC(dpy, 0);
	CHECK(gc != None, "DefaultGC == None");

	/* 1. Window creation + FillRectangle + CopyArea + DrawString + PutImage/GetImage */
	w1 = XCreateSimpleWindow(dpy, root, 40, 40, 240, 180, 2,
	    WhitePixel(dpy, 0), 0x1084u);
	CHECK(w1 != None, "XCreateSimpleWindow(w1)");
	XMapWindow(dpy, w1);
	XSync(dpy, False);

	CHECK(XAllocNamedColor(dpy, DefaultColormap(dpy, 0), "red", &sc_red, &ex_red) != 0,
	      "XAllocNamedColor(red)");
	CHECK(sc_red.pixel == 0xf800u, "red pixel != 0xf800");
	CHECK(XAllocNamedColor(dpy, DefaultColormap(dpy, 0), "blue", &sc_blue, &ex_blue) != 0,
	      "XAllocNamedColor(blue)");
	CHECK(sc_blue.pixel == 0x001fu, "blue pixel != 0x001f");

	XSetForeground(dpy, gc, sc_red.pixel);
	XFillRectangle(dpy, w1, gc, 10, 10, 32, 32);

	XSetForeground(dpy, gc, sc_blue.pixel);
	XFillRectangle(dpy, w1, gc, 60, 10, 24, 24);
	XCopyArea(dpy, w1, w1, gc, 10, 10, 20, 20, 100, 10);

	XSetForeground(dpy, gc, WhitePixel(dpy, 0));
	XSetBackground(dpy, gc, BlackPixel(dpy, 0));
	XDrawString(dpy, w1, gc, 10, 70, "PanoBSD", 7);

	putbuf = (uint16_t *)calloc(16 * 16, sizeof(uint16_t));
	CHECK(putbuf != NULL, "calloc putbuf");
	for (i = 0; i < 16 * 16; i++)
		putbuf[i] = 0x1234u;
	img = XCreateImage(dpy, DefaultVisual(dpy, 0), 16, ZPixmap, 0,
	    (char *)putbuf, 16, 16, 16, 16 * 2);
	CHECK(img != NULL, "XCreateImage");
	XPutImage(dpy, w1, gc, img, 0, 0, 140, 20, 16, 16);
	XSync(dpy, False);
	XDestroyImage(img);
	img = NULL;
	putbuf = NULL; /* freed by XDestroyImage */

	rimg = XGetImage(dpy, w1, 0, 0, 180, 100, AllPlanes, ZPixmap);
	CHECK(rimg != NULL, "XGetImage(w1)");
	CHECK(XGetPixel(rimg, 20, 20) == 0xf800u, "FillRectangle red readback mismatch");
	CHECK(XGetPixel(rimg, 70, 20) == 0x001fu, "FillRectangle blue readback mismatch");
	CHECK(XGetPixel(rimg, 108, 18) == 0xf800u, "CopyArea pixel readback mismatch");
	CHECK(XGetPixel(rimg, 148, 28) == 0x1234u, "PutImage pixel readback mismatch");

	/* Check at least one lit glyph pixel under "PanoBSD" baseline */
	{
		int lit = 0;
		int gx, gy;
		unsigned long wp = WhitePixel(dpy, 0);
		for (gy = 54; gy < 72; gy++)
			for (gx = 10; gx < 66; gx++)
				if (XGetPixel(rimg, gx, gy) == wp)
					lit++;
		CHECK(lit > 15, "XDrawString rendered insufficient lit pixels");
	}
	XDestroyImage(rimg);
	rimg = NULL;

	/* 2. Atoms & Properties */
	test_atom = XInternAtom(dpy, "_PANOBSD_TEST_PROP", False);
	CHECK(test_atom != None, "XInternAtom(_PANOBSD_TEST_PROP)");
	XStoreName(dpy, w1, "M8-TestWindow");
	CHECK(XFetchName(dpy, w1, &fetched_name) != 0 && fetched_name != NULL, "XFetchName");
	CHECK(strcmp(fetched_name, "M8-TestWindow") == 0, "XFetchName value mismatch");
	XFree(fetched_name);
	fetched_name = NULL;

	XChangeProperty(dpy, w1, test_atom, XA_STRING, 8, PropModeReplace,
	    (const unsigned char *)"hello-x11", 9);
	CHECK(XGetWindowProperty(dpy, w1, test_atom, 0, 32, False, XA_STRING,
	    &act_type, &act_fmt, &nitems, &bytes_after, &prop_data) == 0,
	    "XGetWindowProperty");
	CHECK(prop_data != NULL && nitems == 9 && memcmp(prop_data, "hello-x11", 9) == 0,
	    "XGetWindowProperty content mismatch");
	XFree(prop_data);
	prop_data = NULL;

	/* 3. Two-client SubstructureRedirect + XReparentWindow WM handshake */
	wm = XOpenDisplay(":9");
	CHECK(wm != NULL, "XOpenDisplay(:9) for WM client");
	XSelectInput(wm, DefaultRootWindow(wm), SubstructureRedirectMask | SubstructureNotifyMask);
	XSync(wm, False);

	w2 = XCreateSimpleWindow(dpy, root, 300, 100, 120, 90, 1, 0x00ffffffu, 0x00224466u);
	CHECK(w2 != None, "XCreateSimpleWindow(w2)");
	XMapWindow(dpy, w2);
	XFlush(dpy);

	for (i = 0; i < 40 && !got_map_req; i++) {
		while (XPending(wm) > 0) {
			XNextEvent(wm, &ev);
			if (ev.type == MapRequest && ev.xmaprequest.window == w2) {
				got_map_req = 1;
				frame = XCreateSimpleWindow(wm, DefaultRootWindow(wm),
				    300, 100, 124, 110, 1, 0x00ccccccu, 0x00333333u);
				CHECK(frame != None, "WM XCreateSimpleWindow(frame)");
				XReparentWindow(wm, w2, frame, 2, 18);
				XMapWindow(wm, frame);
				XMapWindow(wm, w2);
				XSync(wm, False);
				break;
			}
		}
		if (!got_map_req)
			usleep(10000);
	}
	CHECK(got_map_req == 1, "WM client never received MapRequest for w2");

	/* 4. XRandR live mode switch 800x600 -> 1024x768 */
	CHECK(XRRQueryExtension(dpy, &rr_ev, &rr_err) != 0, "XRRQueryExtension");
	CHECK(XRRQueryVersion(dpy, &rr_maj, &rr_min) != 0, "XRRQueryVersion");
	CHECK(rr_maj >= 1, "XRRQueryVersion major < 1");

	XRRSelectInput(dpy, root, RRScreenChangeNotifyMask);
	sc = XRRGetScreenInfo(dpy, root);
	CHECK(sc != NULL, "XRRGetScreenInfo");
	sizes = XRRConfigSizes(sc, &nsizes);
	CHECK(sizes != NULL && nsizes >= 3, "XRRConfigSizes < 3 modes");
	cur_sz = XRRConfigCurrentConfiguration(sc, &cur_rot);
	CHECK(sizes[cur_sz].width == 800 && sizes[cur_sz].height == 600,
	      "XRandR current mode != 800x600");

	for (i = 0; i < nsizes; i++) {
		if (sizes[i].width == 1024 && sizes[i].height == 768) {
			target_idx = i;
			break;
		}
	}
	CHECK(target_idx >= 0, "1024x768 mode missing in XRandR list");
	CHECK(XRRSetScreenConfig(dpy, sc, root, target_idx, RR_Rotate_0, CurrentTime) != 0,
	      "XRRSetScreenConfig(1024x768)");
	XSync(dpy, False);

	for (i = 0; i < 40 && !got_rr_notify; i++) {
		while (XPending(dpy) > 0) {
			XNextEvent(dpy, &ev);
			if (ev.type == rr_ev + RRScreenChangeNotify) {
				XRRUpdateConfiguration(&ev);
				got_rr_notify = 1;
				break;
			}
		}
		if (!got_rr_notify)
			usleep(10000);
	}
	CHECK(got_rr_notify == 1, "did not receive RRScreenChangeNotify");
	CHECK(DisplayWidth(dpy, 0) == 1024 && DisplayHeight(dpy, 0) == 768,
	      "DisplayWidth/Height did not update to 1024x768");

	XRRFreeScreenConfigInfo(sc);
	sc = NULL;

	/* Verify newly queried XRRGetScreenInfo reflects 1024x768 */
	sc = XRRGetScreenInfo(dpy, root);
	CHECK(sc != NULL, "XRRGetScreenInfo post-switch");
	sizes = XRRConfigSizes(sc, &nsizes);
	cur_sz = XRRConfigCurrentConfiguration(sc, &cur_rot);
	CHECK(sizes[cur_sz].width == 1024 && sizes[cur_sz].height == 768,
	      "post-switch XRRConfigCurrentConfiguration != 1024x768");

	printf("PASS: test_m8_x11_host (primitives + WM reparent + XRandR 800x600->1024x768)\n");

	XRRFreeScreenConfigInfo(sc);
	XCloseDisplay(wm);
	XCloseDisplay(dpy);
	if (stop_server() != 0)
		return 1;

	/* Also verify 640x480 paletted 8bpp (PseudoColor) server path */
	{
		Display *d8 = NULL;
		Window r8, w8;
		GC gc8;
		XColor sc8, ex8;
		XImage *ri8;
		unsigned long p8;
		int k;

		unlink("build/x11_sock/X10");
		server_pid = fork();
		if (server_pid < 0) {
			perror("fork 8bpp");
			return 1;
		}
		if (server_pid == 0) {
			execl(srv_path, "Xfbdev", "-mock", "640x480x8", "-nolisten", "tcp", "-display", ":10", (char *)NULL);
			_exit(127);
		}
		for (k = 0; k < 100; k++) {
			d8 = XOpenDisplay(":10");
			if (d8) break;
			usleep(20000);
		}
		if (!d8 || DefaultDepth(d8, 0) != 8 ||
		    DefaultVisual(d8, 0)->c_class != PseudoColor ||
		    DisplayWidth(d8, 0) != 640 || DisplayHeight(d8, 0) != 480) {
			fprintf(stderr, "FAIL: 8bpp PseudoColor setup mismatch (depth=%d cls=%d %dx%d)\n",
			    d8 ? DefaultDepth(d8, 0) : -1,
			    d8 ? DefaultVisual(d8, 0)->c_class : -1,
			    d8 ? DisplayWidth(d8, 0) : -1,
			    d8 ? DisplayHeight(d8, 0) : -1);
			if (d8) XCloseDisplay(d8);
			(void)stop_server();
			return 1;
		}
		r8 = DefaultRootWindow(d8);
		w8 = XCreateSimpleWindow(d8, r8, 10, 10, 40, 40, 0, BlackPixel(d8, 0), WhitePixel(d8, 0));
		XMapWindow(d8, w8);
		gc8 = XCreateGC(d8, w8, 0, NULL);
		if (!XAllocNamedColor(d8, DefaultColormap(d8, 0), "red", &sc8, &ex8)) {
			fprintf(stderr, "FAIL: 8bpp XAllocNamedColor red\n");
			XCloseDisplay(d8);
			(void)stop_server();
			return 1;
		}
		XSetForeground(d8, gc8, sc8.pixel);
		XFillRectangle(d8, w8, gc8, 4, 4, 16, 16);
		XSync(d8, False);
		ri8 = XGetImage(d8, w8, 8, 8, 4, 4, AllPlanes, ZPixmap);
		p8 = ri8 ? XGetPixel(ri8, 1, 1) : 0xFFFFFFFFul;
		if (!ri8 || p8 != sc8.pixel || p8 >= 256ul) {
			fprintf(stderr, "FAIL: 8bpp GetImage mismatch got=0x%lx exp=0x%lx\n", p8, sc8.pixel);
			if (ri8) XDestroyImage(ri8);
			XCloseDisplay(d8);
			(void)stop_server();
			return 1;
		}
		XDestroyImage(ri8);
		XCloseDisplay(d8);
		if (stop_server() != 0)
			return 1;
		printf("PASS: test_m8_x11_host 8bpp PseudoColor (640x480x8)\n");
	}
	return 0;

fail:
	if (putbuf) free(putbuf);
	if (img) XDestroyImage(img);
	if (rimg) XDestroyImage(rimg);
	if (fetched_name) XFree(fetched_name);
	if (prop_data) XFree(prop_data);
	if (sc) XRRFreeScreenConfigInfo(sc);
	if (wm) XCloseDisplay(wm);
	if (dpy) XCloseDisplay(dpy);
	(void)stop_server();
	return 1;
}
