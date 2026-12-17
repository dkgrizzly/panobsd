// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * PanoBSD M8 Networked X11 Host Test Suite
 *
 * Tests under ASan + UBSan + LeakSanitizer:
 *   1. libXau (.Xauthority I/O) & FIPS-46 DES XDM-AUTHORIZATION-1 wrap/unwrap + anti-replay
 *   2. Xfbdev -auth rejecting unauthenticated clients, accepting MIT-MAGIC-COOKIE-1 &
 *      XDM-AUTHORIZATION-1, rejecting replayed XDM packets, and XAddHost/XListHosts
 *   3. Standalone xfs daemon + Xfbdev -fp tcp/127.0.0.1:<port> XFS v2 font loading & draw
 *   4. Standalone xdm -xdmcp-only UDP XDMCP handshake with Xfbdev -query 127.0.0.1 -once
 *   5. BIG-REQUESTS (>64KB PutImage), RENDER alpha compositing & glyphs, and XKEYBOARD
 */

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xproto.h>
#include <X11/Xauth.h>
#include <X11/XdmWrap.h>

#define CHECK(cond, msg) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL: %s (%s:%d)\n", (msg), __FILE__, __LINE__); \
		goto fail; \
	} \
} while (0)

static pid_t g_pids[4] = { -1, -1, -1, -1 };

static int stop_pid(pid_t *p)
{
	int st = 0;
	if (!p || *p <= 0)
		return 0;
	kill(*p, SIGTERM);
	if (waitpid(*p, &st, 0) < 0) {
		kill(*p, SIGKILL);
		waitpid(*p, &st, 0);
		*p = -1;
		return -1;
	}
	*p = -1;
	if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
		fprintf(stderr, "FAIL: child exited abnormally (status=0x%x)\n", st);
		return -1;
	}
	return 0;
}

static void cleanup_pids(void)
{
	int i;
	for (i = 0; i < 4; i++)
		(void)stop_pid(&g_pids[i]);
}

static int wait_tcp_port(int port, int max_iters)
{
	int i;
	for (i = 0; i < max_iters; i++) {
		int fd = socket(AF_INET, SOCK_STREAM, 0);
		struct sockaddr_in sin;
		if (fd >= 0) {
			memset(&sin, 0, sizeof(sin));
			sin.sin_family = AF_INET;
			sin.sin_port = htons((uint16_t)port);
			sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			if (connect(fd, (struct sockaddr *)&sin, sizeof(sin)) == 0) {
				close(fd);
				return 0;
			}
			close(fd);
		}
		usleep(20000);
	}
	return -1;
}

/* -------------------------------------------------------------------------
 * 1. DES XDM-AUTHORIZATION-1 & libXau unit tests
 * ------------------------------------------------------------------------- */
static int test_des_and_xau(void)
{
	static const uint8_t key16[16] = {
		0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,
		0x00,0x13,0x37,0x42,0xde,0xad,0xbe,0xef
	};
	static const uint8_t plain24[24] = {
		0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,
		0x7f,0x00,0x00,0x01,0x17,0x7a,0x65,0x00,
		0x10,0x20,0x00,0x00,0x00,0x00,0x00,0x00
	};
	uint8_t cipher24[24], out24[24], pkt[24];
	uint32_t addr_be = 0, ts = 0, now_s = (uint32_t)time(NULL);
	uint16_t port_be = 0;
	const char *auth_path = "build/x11_sock/test_xau.auth";
	FILE *fp;
	Xauth au, *got = NULL;
	char *types[2] = { "XDM-AUTHORIZATION-1", "MIT-MAGIC-COOKIE-1" };
	int tlens[2] = { 19, 18 };
	uint8_t ip4[4] = { 127, 0, 0, 1 };
	uint8_t mit[16] = { 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16 };

	XdmcpWrap(plain24, key16 + 8, cipher24, 24);
	if (memcmp(cipher24, plain24, 24) == 0) {
		fprintf(stderr, "FAIL: DES wrap did not encrypt plaintext\n");
		return 1;
	}
	XdmcpUnwrap(cipher24, key16 + 8, out24, 24);
	if (memcmp(out24, plain24, 24) != 0) {
		fprintf(stderr, "FAIL: DES wrap/unwrap round-trip mismatch\n");
		return 1;
	}

	if (XdmAuthBuildClientPacket(key16, htonl(INADDR_LOOPBACK), htons(41234), now_s, pkt) != 0) {
		fprintf(stderr, "FAIL: XdmAuthBuildClientPacket\n");
		return 1;
	}
	if (XdmAuthVerifyClientPacket(key16, pkt, htonl(INADDR_LOOPBACK), now_s + 5, 600,
	    &addr_be, &port_be, &ts) != 0 || addr_be != htonl(INADDR_LOOPBACK) || ts != now_s) {
		fprintf(stderr, "FAIL: XdmAuthVerifyClientPacket valid rejected\n");
		return 1;
	}
	if (XdmAuthVerifyClientPacket(key16, pkt, htonl(0x0a000001u), now_s, 600, NULL, NULL, NULL) == 0) {
		fprintf(stderr, "FAIL: XdmAuthVerifyClientPacket accepted wrong peer IP\n");
		return 1;
	}
	if (XdmAuthVerifyClientPacket(key16, pkt, htonl(INADDR_LOOPBACK), now_s + 2000, 600, NULL, NULL, NULL) == 0) {
		fprintf(stderr, "FAIL: XdmAuthVerifyClientPacket accepted expired timestamp\n");
		return 1;
	}
	pkt[10] ^= 0x01;
	if (XdmAuthVerifyClientPacket(key16, pkt, htonl(INADDR_LOOPBACK), now_s, 600, NULL, NULL, NULL) == 0) {
		fprintf(stderr, "FAIL: XdmAuthVerifyClientPacket accepted tampered packet\n");
		return 1;
	}

	fp = fopen(auth_path, "wb");
	if (!fp) return 1;
	memset(&au, 0, sizeof(au));
	au.family = FamilyInternet; au.address_length = 4; au.address = (char *)ip4;
	au.number_length = 2; au.number = "10";
	au.name_length = 18; au.name = "MIT-MAGIC-COOKIE-1";
	au.data_length = 16; au.data = (char *)mit;
	XauWriteAuth(fp, &au);
	au.name_length = 19; au.name = "XDM-AUTHORIZATION-1";
	au.data = (char *)key16;
	XauWriteAuth(fp, &au);
	fclose(fp);

	setenv("XAUTHORITY", auth_path, 1);
	got = XauGetBestAuthByAddr(FamilyInternet, 4, (const char *)ip4, 2, "10", 2, types, tlens);
	if (!got || got->name_length != 19 || memcmp(got->name, "XDM-AUTHORIZATION-1", 19) != 0) {
		XauDisposeAuth(got);
		fprintf(stderr, "FAIL: XauGetBestAuthByAddr priority mismatch\n");
		return 1;
	}
	XauDisposeAuth(got);
	printf("PASS: DES XDM-AUTHORIZATION-1 + libXau unit tests\n");
	return 0;
}

/* -------------------------------------------------------------------------
 * 2. Auth enforcement (MIT-MAGIC-COOKIE-1, XDM-AUTHORIZATION-1 + replay, xhost)
 * ------------------------------------------------------------------------- */
static int test_auth_and_xhost(void)
{
	const char *auth_path = "build/x11_sock/srv_auth.auth";
	Display *dpy = NULL;
	XHostAddress ha, *hlist = NULL;
	uint8_t allow_ip[4] = { 192, 0, 2, 55 };
	int nh = 0, i;
	Bool ac_state = False;
	pid_t cli_pid;
	int st = 0;

	unlink(auth_path);
	unlink("build/x11_sock/X10");

	cli_pid = fork();
	if (cli_pid == 0) {
		execl("./build/x11_host/xauth", "xauth", "-f", auth_path, "add",
		    "127.0.0.1:10", "MIT-MAGIC-COOKIE-1",
		    "aabbccddeeff00112233445566778899", (char *)NULL);
		_exit(127);
	}
	waitpid(cli_pid, &st, 0);
	CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "xauth add MIT-MAGIC-COOKIE-1 failed");

	cli_pid = fork();
	if (cli_pid == 0) {
		execl("./build/x11_host/xauth", "xauth", "-f", auth_path, "add",
		    "127.0.0.1:10", "XDM-AUTHORIZATION-1",
		    "11223344556677880011223344556677", (char *)NULL);
		_exit(127);
	}
	waitpid(cli_pid, &st, 0);
	CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "xauth add XDM-AUTHORIZATION-1 failed");

	g_pids[0] = fork();
	if (g_pids[0] == 0) {
		execl("./build/x11_host/Xfbdev", "Xfbdev", "-mock", "800x600",
		    "-auth", auth_path, "-display", ":10", (char *)NULL);
		_exit(127);
	}
	CHECK(wait_tcp_port(6010, 100) == 0, "Xfbdev :10 did not open TCP 6010");

	/* Unauthenticated client MUST be rejected */
	setenv("XAUTHORITY", "build/x11_sock/nonexistent.auth", 1);
	dpy = XOpenDisplay("127.0.0.1:10");
	CHECK(dpy == NULL, "Xfbdev allowed unauthenticated connection despite -auth");

	/* Client with XAUTHORITY (prefers XDM-AUTHORIZATION-1 over TCP) MUST succeed */
	setenv("XAUTHORITY", auth_path, 1);
	dpy = XOpenDisplay("127.0.0.1:10");
	CHECK(dpy != NULL, "XOpenDisplay failed with valid XDM-AUTHORIZATION-1/MIT cookie");

	/* Verify exact replay of an XDM-AUTHORIZATION-1 packet is rejected */
	{
		static const uint8_t key16[16] = {
			0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,
			0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77
		};
		uint8_t pkt[24];
		uint8_t req[64];
		uint32_t ts = (uint32_t)time(NULL);
		int try_no;
		XdmAuthBuildClientPacket(key16, htonl(INADDR_LOOPBACK), htons(45678), ts, pkt);
		memset(req, 0, sizeof(req));
		req[0] = 'l';
		req[2] = X_PROTOCOL;
		req[4] = X_PROTOCOL_REVISION;
		req[6] = 19; /* "XDM-AUTHORIZATION-1" */
		req[8] = 24;
		memcpy(req + 12, "XDM-AUTHORIZATION-1", 19);
		memcpy(req + 32, pkt, 24);

		for (try_no = 0; try_no < 2; try_no++) {
			int sfd = socket(AF_INET, SOCK_STREAM, 0);
			struct sockaddr_in sin;
			uint8_t rep[8];
			CHECK(sfd >= 0, "socket");
			memset(&sin, 0, sizeof(sin));
			sin.sin_family = AF_INET;
			sin.sin_port = htons(6010);
			sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
			CHECK(connect(sfd, (struct sockaddr *)&sin, sizeof(sin)) == 0, "connect 6010");
			CHECK(write(sfd, req, 56) == 56, "write xdm setup");
			CHECK(read(sfd, rep, 8) == 8, "read xdm reply");
			close(sfd);
			if (try_no == 0)
				CHECK(rep[0] == 1, "first XDM-AUTHORIZATION-1 attempt rejected");
			else
				CHECK(rep[0] == 0, "replayed XDM-AUTHORIZATION-1 packet was accepted!");
		}
	}

	/* Verify xhost access control add/list/remove */
	ha.family = FamilyInternet;
	ha.length = 4;
	ha.address = (char *)allow_ip;
	XAddHost(dpy, &ha);
	XSync(dpy, False);
	hlist = XListHosts(dpy, &nh, &ac_state);
	CHECK(hlist != NULL && nh == 1 && ac_state == True, "XListHosts after XAddHost mismatch");
	CHECK(memcmp(hlist[0].address, allow_ip, 4) == 0, "XListHosts IP mismatch");
	XFree(hlist);
	XRemoveHost(dpy, &ha);
	XSync(dpy, False);
	hlist = XListHosts(dpy, &nh, &ac_state);
	CHECK(hlist != NULL && nh == 0, "XListHosts after XRemoveHost != 0");
	XFree(hlist);
	for (i = 0; i < 1; i++) {}

	XCloseDisplay(dpy);
	dpy = NULL;
	CHECK(stop_pid(&g_pids[0]) == 0, "Xfbdev :10 shutdown error");
	printf("PASS: Xauth (MIT-MAGIC-COOKIE-1 + XDM-AUTHORIZATION-1 anti-replay) + xhost\n");
	return 0;

fail:
	if (dpy) XCloseDisplay(dpy);
	(void)stop_pid(&g_pids[0]);
	return 1;
}

/* -------------------------------------------------------------------------
 * 3. Live xfs + Xfbdev XFS v2 fonts, plus BIG-REQUESTS, RENDER, XKEYBOARD
 * ------------------------------------------------------------------------- */
static int test_xfs_render_xkb_bigreq(void)
{
	const char *fs_cfg = "build/x11_sock/test_fs.cfg";
	FILE *fp = fopen(fs_cfg, "w");
	Display *dpy = NULL;
	char **flist = NULL, **fp_list = NULL;
	int nf = 0, nfp = 0, found_6x13 = 0, i;
	XFontStruct *fs = NULL;
	Window root = None, w = None;
	GC gc = None;
	XImage *img = NULL;
	int maj = 0, ev = 0, err = 0;

	CHECK(fp != NULL, "fopen fs_config");
	fprintf(fp, "port = 17100\ncatalogue = build/x11_host/fonts_misc\n");
	fclose(fp);

	g_pids[0] = fork();
	if (g_pids[0] == 0) {
		execl("./build/x11_host/xfs", "xfs", "-port", "17100", "-config", fs_cfg, (char *)NULL);
		_exit(127);
	}
	CHECK(wait_tcp_port(17100, 100) == 0, "xfs did not listen on 17100");

	unlink("build/x11_sock/X11");
	unsetenv("XAUTHORITY");
	g_pids[1] = fork();
	if (g_pids[1] == 0) {
		execl("./build/x11_host/Xfbdev", "Xfbdev", "-mock", "800x600",
		    "-fp", "tcp/127.0.0.1:17100,built-ins", "-nolisten", "tcp",
		    "-display", ":11", (char *)NULL);
		_exit(127);
	}
	for (i = 0; i < 100; i++) {
		dpy = XOpenDisplay(":11");
		if (dpy) break;
		usleep(20000);
	}
	CHECK(dpy != NULL, "XOpenDisplay(:11) failed");

	/* Font path & XFS v2 font loading */
	fp_list = XGetFontPath(dpy, &nfp);
	CHECK(fp_list != NULL && nfp == 2 && strcmp(fp_list[0], "tcp/127.0.0.1:17100") == 0,
	    "XGetFontPath missing tcp/127.0.0.1:17100");
	XFreeFontPath(fp_list);

	flist = XListFonts(dpy, "*fixed*", 32, &nf);
	CHECK(flist != NULL && nf >= 3, "XListFonts over XFS returned < 3 fonts");
	for (i = 0; i < nf; i++) {
		if (strstr(flist[i], "-13-")) found_6x13 = 1;
	}
	CHECK(found_6x13, "XListFonts missing 6x13 over XFS");
	XFreeFontNames(flist);

	fs = XLoadQueryFont(dpy, "6x13");
	CHECK(fs != NULL, "XLoadQueryFont(6x13) over XFS");
	CHECK(fs->max_bounds.width == 6, "XFS 6x13 max_bounds.width != 6");
	CHECK(fs->ascent == 11 && fs->descent == 2, "XFS 6x13 ascent/descent != 11/2");

	root = DefaultRootWindow(dpy);
	w = XCreateSimpleWindow(dpy, root, 10, 10, 260, 220, 1, WhitePixel(dpy, 0), 0x0000u);
	XMapWindow(dpy, w);
	gc = XCreateGC(dpy, w, 0, NULL);
	XSetFont(dpy, gc, fs->fid);
	XSetForeground(dpy, gc, WhitePixel(dpy, 0));
	XSetBackground(dpy, gc, BlackPixel(dpy, 0));
	XDrawString(dpy, w, gc, 8, 24, "XFS6x13", 7);
	XSync(dpy, False);

	img = XGetImage(dpy, w, 8, 12, 48, 16, AllPlanes, ZPixmap);
	CHECK(img != NULL, "XGetImage after XFS XDrawString");
	{
		int lit = 0, gy, gx;
		for (gy = 0; gy < 15; gy++)
			for (gx = 0; gx < 42; gx++)
				if (XGetPixel(img, gx, gy) == WhitePixel(dpy, 0)) lit++;
		CHECK(lit > 10, "XFS 6x13 rendered insufficient pixels");
	}
	XDestroyImage(img);
	img = NULL;
	XFreeFont(dpy, fs);
	fs = NULL;

	/* BIG-REQUESTS (>64KB PutImage) */
	CHECK(XQueryExtension(dpy, PANO_BIGREQ_NAME, &maj, &ev, &err) != 0 && maj == PANO_BIGREQ_OPCODE,
	    "BIG-REQUESTS extension missing");
	{
		uint8_t breq[4], rep[32];
		size_t iw = 200, ih = 180;
		size_t pbytes = iw * ih * 2u; /* 72000 bytes > 65535 */
		size_t tot = 28u + pbytes;
		uint8_t *big = (uint8_t *)calloc(1, tot);
		uint16_t *pix;
		memset(breq, 0, sizeof(breq));
		breq[0] = (uint8_t)maj;
		breq[2] = 1;
		CHECK(_XSendRawRequest(dpy, breq, 4, 1, rep, NULL, NULL) == 0, "BigReqEnable failed");
		CHECK(big != NULL, "calloc big PutImage");
		big[0] = X_PutImage;
		big[1] = ZPixmap;
		/* words = 0 signals BIG-REQUESTS 32-bit length at bytes 4..7 */
		{
			uint32_t dwords = (uint32_t)(tot / 4u);
			uint32_t gid = gc;
			memcpy(big + 4, &dwords, 4);
			memcpy(big + 8, &w, 4);
			memcpy(big + 12, &gid, 4);
			big[16] = (uint8_t)(iw & 0xffu); big[17] = (uint8_t)(iw >> 8);
			big[18] = (uint8_t)(ih & 0xffu); big[19] = (uint8_t)(ih >> 8);
			big[25] = 16; /* depth */
		}
		pix = (uint16_t *)(big + 28);
		for (i = 0; i < (int)(iw * ih); i++)
			pix[i] = 0x07e0u; /* green RGB565 */
		CHECK(_XSendRawRequest(dpy, big, tot, 0, NULL, NULL, NULL) == 0, "send big PutImage");
		free(big);
		XSync(dpy, False);
		img = XGetImage(dpy, w, 190, 175, 4, 4, AllPlanes, ZPixmap);
		CHECK(img != NULL && XGetPixel(img, 1, 1) == 0x07e0u, "BIG-REQUESTS PutImage pixel mismatch");
		XDestroyImage(img);
		img = NULL;
	}

	/* RENDER extension (QueryVersion + QueryPictFormats + 50% PictOpOver Composite + GlyphSet) */
	CHECK(XQueryExtension(dpy, PANO_RENDER_NAME, &maj, &ev, &err) != 0 && maj == PANO_RENDER_OPCODE,
	    "RENDER extension missing");
	{
		uint8_t rreq[40], rep[32], *extra = NULL;
		size_t elen = 0;
		uint32_t dst_pic = _XAllocID(dpy);
		uint32_t solid_pic = _XAllocID(dpy);
		uint32_t gset = _XAllocID(dpy);

		memset(rreq, 0, sizeof(rreq));
		rreq[0] = (uint8_t)maj; rreq[1] = 0; rreq[2] = 3;
		{
			uint32_t v0 = 0, v1 = 11;
			memcpy(rreq + 4, &v0, 4); memcpy(rreq + 8, &v1, 4);
		}
		CHECK(_XSendRawRequest(dpy, rreq, 12, 1, rep, NULL, NULL) == 0, "RenderQueryVersion");
		rreq[1] = 1; rreq[2] = 1;
		CHECK(_XSendRawRequest(dpy, rreq, 4, 1, rep, &extra, &elen) == 0, "RenderQueryPictFormats");
		CHECK(extra != NULL && elen >= 140u, "RenderQueryPictFormats empty reply");
		free(extra);

		/* Fill window region blue (0x001f) then PictOpOver 50% alpha red (#8000 red premul) */
		XSetForeground(dpy, gc, 0x001fu);
		XFillRectangle(dpy, w, gc, 10, 10, 32, 32);

		/* RenderCreatePicture (dst_pic on w, format=3 RGB565) */
		memset(rreq, 0, sizeof(rreq));
		rreq[0] = (uint8_t)maj; rreq[1] = 4; rreq[2] = 5;
		{
			uint32_t fmt = 3;
			memcpy(rreq + 4, &dst_pic, 4);
			memcpy(rreq + 8, &w, 4);
			memcpy(rreq + 12, &fmt, 4);
		}
		CHECK(_XSendRawRequest(dpy, rreq, 20, 0, NULL, NULL, NULL) == 0, "RenderCreatePicture");

		/* RenderCreateSolidFill (solid_pic = 50% premul red: R=0x8000, A=0x8000) */
		memset(rreq, 0, sizeof(rreq));
		rreq[0] = (uint8_t)maj; rreq[1] = 33; rreq[2] = 4;
		{
			uint16_t rr = 0x8000u, gg = 0u, bb = 0u, aa = 0x8000u;
			memcpy(rreq + 4, &solid_pic, 4);
			memcpy(rreq + 8, &rr, 2); memcpy(rreq + 10, &gg, 2);
			memcpy(rreq + 12, &bb, 2); memcpy(rreq + 14, &aa, 2);
		}
		CHECK(_XSendRawRequest(dpy, rreq, 16, 0, NULL, NULL, NULL) == 0, "RenderCreateSolidFill");

		/* RenderComposite (op=PictOpOver=3, src=solid_pic, dst=dst_pic, 10,10 16x16) */
		memset(rreq, 0, sizeof(rreq));
		rreq[0] = (uint8_t)maj; rreq[1] = 8; rreq[2] = 9;
		rreq[4] = 3; /* PictOpOver */
		{
			uint16_t x0 = 10, y0 = 10, rw = 16, rh = 16;
			memcpy(rreq + 8, &solid_pic, 4);
			memcpy(rreq + 16, &dst_pic, 4);
			memcpy(rreq + 28, &x0, 2); memcpy(rreq + 30, &y0, 2);
			memcpy(rreq + 32, &rw, 2); memcpy(rreq + 34, &rh, 2);
		}
		CHECK(_XSendRawRequest(dpy, rreq, 36, 0, NULL, NULL, NULL) == 0, "RenderComposite");

		/* RenderCreateGlyphSet + AddGlyphs + CompositeGlyphs8 */
		memset(rreq, 0, sizeof(rreq));
		rreq[0] = (uint8_t)maj; rreq[1] = 17; rreq[2] = 3;
		{
			uint32_t fmt = 2; /* A8 */
			memcpy(rreq + 4, &gset, 4); memcpy(rreq + 8, &fmt, 4);
		}
		CHECK(_XSendRawRequest(dpy, rreq, 12, 0, NULL, NULL, NULL) == 0, "RenderCreateGlyphSet");
		{
			uint8_t greq[44];
			uint32_t ng = 1, gid = 'A';
			uint16_t gw = 4, gh = 4; int16_t xo = 4;
			memset(greq, 0, sizeof(greq));
			greq[0] = (uint8_t)maj; greq[1] = 20; greq[2] = 11;
			memcpy(greq + 4, &gset, 4); memcpy(greq + 8, &ng, 4);
			memcpy(greq + 12, &gid, 4);
			memcpy(greq + 16, &gw, 2); memcpy(greq + 18, &gh, 2);
			memcpy(greq + 24, &xo, 2);
			memset(greq + 28, 0xff, 16);
			CHECK(_XSendRawRequest(dpy, greq, 44, 0, NULL, NULL, NULL) == 0, "RenderAddGlyphs");
		}
		{
			uint8_t cg[40];
			uint16_t gx = 100, gy = 50;
			memset(cg, 0, sizeof(cg));
			cg[0] = (uint8_t)maj; cg[1] = 23; cg[2] = 10; cg[4] = 3;
			memcpy(cg + 8, &solid_pic, 4); memcpy(cg + 12, &dst_pic, 4);
			memcpy(cg + 20, &gset, 4);
			cg[28] = 1; /* count = 1 */
			memcpy(cg + 32, &gx, 2); memcpy(cg + 34, &gy, 2);
			cg[36] = 'A';
			CHECK(_XSendRawRequest(dpy, cg, 40, 0, NULL, NULL, NULL) == 0, "RenderCompositeGlyphs8");
		}
		XSync(dpy, False);
		img = XGetImage(dpy, w, 14, 14, 4, 4, AllPlanes, ZPixmap);
		CHECK(img != NULL, "XGetImage after RenderComposite");
		{
			unsigned long px = XGetPixel(img, 1, 1);
			/* 50% red over pure blue should have significant red AND reduced blue */
			CHECK(((px >> 11) & 0x1fu) > 10 && (px & 0x1fu) > 10 && (px & 0x1fu) < 25,
			    "RenderComposite PictOpOver alpha blend mismatch");
		}
		XDestroyImage(img);
		img = NULL;
	}

	/* XKEYBOARD extension */
	CHECK(XQueryExtension(dpy, PANO_XKB_NAME, &maj, &ev, &err) != 0 && maj == PANO_XKB_OPCODE,
	    "XKEYBOARD extension missing");
	{
		uint8_t xkreq[16], rep[32], *extra = NULL;
		size_t elen = 0;
		memset(xkreq, 0, sizeof(xkreq));
		xkreq[0] = (uint8_t)maj; xkreq[1] = 0; xkreq[2] = 2; /* XkbUseExtension */
		xkreq[4] = 1; /* wantedMajor=1 */
		CHECK(_XSendRawRequest(dpy, xkreq, 8, 1, rep, NULL, NULL) == 0 && rep[1] == 1,
		    "XkbUseExtension failed");
		xkreq[1] = 8; xkreq[2] = 2; /* XkbGetMap */
		CHECK(_XSendRawRequest(dpy, xkreq, 8, 1, rep, &extra, &elen) == 0, "XkbGetMap failed");
		free(extra);
	}

	XFreeGC(dpy, gc);
	XCloseDisplay(dpy);
	dpy = NULL;
	CHECK(stop_pid(&g_pids[1]) == 0, "Xfbdev :11 shutdown error");
	CHECK(stop_pid(&g_pids[0]) == 0, "xfs shutdown error");
	printf("PASS: XFS v2 + BIG-REQUESTS + RENDER + XKEYBOARD tests\n");
	return 0;

fail:
	if (fs) XFreeFont(dpy, fs);
	if (img) XDestroyImage(img);
	if (dpy) XCloseDisplay(dpy);
	(void)stop_pid(&g_pids[1]);
	(void)stop_pid(&g_pids[0]);
	return 1;
}

/* -------------------------------------------------------------------------
 * 4. XDMCP Query -> Willing -> Request -> Accept -> Manage -> Greeter -> Exit
 * ------------------------------------------------------------------------- */
static int test_xdmcp_session(void)
{
	int st = 0, i, x_done = 0;

	unlink("build/x11_sock/X12");
	g_pids[0] = fork();
	if (g_pids[0] == 0) {
		execl("./build/x11_host/xdm", "xdm", "-xdmcp-only",
		    "-port", "11777", "-test-auto-close", (char *)NULL);
		_exit(127);
	}
	usleep(60000);

	g_pids[1] = fork();
	if (g_pids[1] == 0) {
		execl("./build/x11_host/Xfbdev", "Xfbdev", "-mock", "800x600",
		    "-query", "127.0.0.1", "-port", "11777", "-from", "127.0.0.1",
		    "-once", "-display", ":12", (char *)NULL);
		_exit(127);
	}

	for (i = 0; i < 150; i++) {
		pid_t r = waitpid(g_pids[1], &st, WNOHANG);
		if (r == g_pids[1]) {
			g_pids[1] = -1;
			x_done = 1;
			break;
		}
		usleep(40000);
	}
	CHECK(x_done && WIFEXITED(st) && WEXITSTATUS(st) == 0,
	    "Xfbdev -query -once did not complete XDMCP session and exit cleanly");
	CHECK(stop_pid(&g_pids[0]) == 0, "xdm shutdown error");
	printf("PASS: XDMCP Query->Willing->Request->Accept->Manage session\n");
	return 0;

fail:
	(void)stop_pid(&g_pids[1]);
	(void)stop_pid(&g_pids[0]);
	return 1;
}

int main(void)
{
	mkdir("build/x11_sock", 0755);
	setenv("PANOBSD_X11_SOCKDIR", "build/x11_sock", 1);
	atexit(cleanup_pids);

	if (test_des_and_xau() != 0)
		return 1;
	if (test_auth_and_xhost() != 0)
		return 1;
	if (test_xfs_render_xkb_bigreq() != 0)
		return 1;
	if (test_xdmcp_session() != 0)
		return 1;

	printf("PASS: test_m8_net_host (all Xauth/DES/XFS/XDMCP/RENDER/XKB/BIG-REQUESTS tests)\n");
	return 0;
}
