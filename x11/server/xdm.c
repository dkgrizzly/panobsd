/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xauth.h>
#include <X11/XdmWrap.h>
#include <X11/keysym.h>
#include "../common/xdmcp.h"

#define MAX_XDM_SESSIONS 8

typedef struct {
	int      active;
	uint32_t session_id;
	uint16_t disp_num;
	uint32_t peer_ip_be;
	char     auth_proto[32];
	uint8_t  auth_data[16];
	uint16_t auth_len;
	pid_t    pid;
} XdmSession;

static volatile sig_atomic_t g_xdm_running = 1;
static int  g_udp_port = XDMCP_DEFAULT_PORT;
static int  g_xdmcp_only = 0;
static int  g_test_auto_close = 0;
static int  g_use_xdm_auth = 0;
static uint32_t g_next_sid = 0x10010001u;
static XdmSession g_sessions[MAX_XDM_SESSIONS];

static void sig_handler(int sig) { (void)sig; g_xdm_running = 0; }

static int write_auth_entry(const char *path, uint16_t fam, const uint8_t *addr,
    uint16_t alen, const char *disp_str, const char *proto, const uint8_t *data, uint16_t dlen)
{
	FILE *fp;
	Xauth au;
	int rc;
	mode_t old = umask(0077);
	fp = fopen(path, "wb");
	umask(old);
	if (!fp)
		return -1;
	memset(&au, 0, sizeof(au));
	au.family = fam;
	au.address_length = alen;
	au.address = (char *)addr;
	au.number_length = (unsigned short)strlen(disp_str);
	au.number = (char *)disp_str;
	au.name_length = (unsigned short)strlen(proto);
	au.name = (char *)proto;
	au.data_length = dlen;
	au.data = (char *)data;
	rc = XauWriteAuth(fp, &au);
	fclose(fp);
	return rc ? 0 : -1;
}

static struct passwd *verify_login(const char *user, const char *pass)
{
#if defined(__linux__)
	(void)user;
	(void)pass;
	return NULL;
#else
	struct passwd *pw;
	const char *enc;
	if (!user || !*user)
		return NULL;
	pw = getpwnam(user);
	if (!pw)
		return NULL;
	if (!pw->pw_passwd || pw->pw_passwd[0] == '\0')
		return pw;
	enc = crypt(pass ? pass : "", pw->pw_passwd);
	if (!enc || strcmp(enc, pw->pw_passwd) != 0)
		return NULL;
	return pw;
#endif
}

static struct passwd *run_graphical_greeter(Display *dpy)
{
	int sw = DisplayWidth(dpy, 0);
	int sh = DisplayHeight(dpy, 0);
	int bw = 360, bh = 180;
	int bx = (sw > bw) ? (sw - bw) / 2 : 0;
	int by = (sh > bh) ? (sh - bh) / 2 : 0;
	Window root = DefaultRootWindow(dpy);
	Window win = XCreateSimpleWindow(dpy, root, bx, by, (unsigned)bw, (unsigned)bh,
	    2, WhitePixel(dpy, 0), 0x1084u);
	GC gc = XCreateGC(dpy, win, 0, NULL);
	char user[64], pass[64], stars[64];
	int ulen = 0, plen = 0, field = 0; /* 0 = user, 1 = pass */
	char status[64];
	struct passwd *authed = NULL;
	XEvent ev;

	memset(user, 0, sizeof(user));
	memset(pass, 0, sizeof(pass));
	snprintf(status, sizeof(status), "Enter username and press Return");

	XSelectInput(dpy, win, ExposureMask | KeyPressMask | ButtonPressMask);
	XStoreName(dpy, win, "PanoBSD Login");
	XMapWindow(dpy, win);
	XSetInputFocus(dpy, win, RevertToPointerRoot, CurrentTime);
	XFlush(dpy);

	while (g_xdm_running && !authed) {
		int redraw = 0;
		if (XPending(dpy) == 0) {
			usleep(20000);
			if (XPending(dpy) == 0)
				continue;
		}
		XNextEvent(dpy, &ev);
		if (ev.type == Expose) {
			redraw = 1;
		} else if (ev.type == KeyPress) {
			char buf[8];
			KeySym ks = NoSymbol;
			int n = XLookupString(&ev.xkey, buf, sizeof(buf), &ks, NULL);
			if (ks == XK_Tab) {
				field = 1 - field;
				redraw = 1;
			} else if (ks == XK_BackSpace) {
				if (field == 0 && ulen > 0) user[--ulen] = '\0';
				else if (field == 1 && plen > 0) pass[--plen] = '\0';
				redraw = 1;
			} else if (ks == XK_Return) {
				if (field == 0) {
					field = 1;
					snprintf(status, sizeof(status), "Enter password");
					redraw = 1;
				} else {
					authed = verify_login(user, pass);
					if (!authed) {
						memset(pass, 0, sizeof(pass));
						plen = 0;
						field = 0;
						snprintf(status, sizeof(status), "Login incorrect");
						redraw = 1;
					}
				}
			} else if (n > 0 && (unsigned char)buf[0] >= 0x20 && (unsigned char)buf[0] <= 0x7e) {
				if (field == 0 && ulen + 1 < (int)sizeof(user)) {
					user[ulen++] = buf[0];
					user[ulen] = '\0';
				} else if (field == 1 && plen + 1 < (int)sizeof(pass)) {
					pass[plen++] = buf[0];
					pass[plen] = '\0';
				}
				redraw = 1;
			}
		}

		if (redraw) {
			int k;
			for (k = 0; k < plen && k < (int)sizeof(stars) - 1; k++)
				stars[k] = '*';
			stars[k] = '\0';

			XSetForeground(dpy, gc, 0x1084u);
			XFillRectangle(dpy, win, gc, 0, 0, (unsigned)bw, (unsigned)bh);
			XSetForeground(dpy, gc, WhitePixel(dpy, 0));
			XDrawString(dpy, win, gc, 20, 30, "PanoBSD X Window System", 23);
			XDrawString(dpy, win, gc, 20, 65, "Login:", 6);
			XDrawString(dpy, win, gc, 110, 65, user, ulen);
			XDrawRectangle(dpy, win, gc, 105, 48, 220, 24);
			XDrawString(dpy, win, gc, 20, 105, "Password:", 9);
			XDrawString(dpy, win, gc, 110, 105, stars, plen);
			XDrawRectangle(dpy, win, gc, 105, 88, 220, 24);
			XDrawString(dpy, win, gc, 20, 150, status, (int)strlen(status));
			XFlush(dpy);
		}
	}

	XFreeGC(dpy, gc);
	XDestroyWindow(dpy, win);
	XSync(dpy, False);
	memset(pass, 0, sizeof(pass));
	return authed;
}

static void launch_user_session(const char *display_str, const char *auth_proto,
    const uint8_t *auth_data, uint16_t auth_len, uint16_t fam, const uint8_t *addr,
    uint16_t alen, int disp_num, struct passwd *pw)
{
	char dnum_s[16], uauth[256];
	pid_t spid;
	int st = 0;

	snprintf(dnum_s, sizeof(dnum_s), "%d", disp_num);
	if (pw && pw->pw_dir && pw->pw_dir[0])
		snprintf(uauth, sizeof(uauth), "%s/.Xauthority", pw->pw_dir);
	else
		snprintf(uauth, sizeof(uauth), "/.Xauthority");
	(void)write_auth_entry(uauth, fam, addr, alen, dnum_s, auth_proto, auth_data, auth_len);
	if (pw)
		(void)chown(uauth, pw->pw_uid, pw->pw_gid);

	spid = fork();
	if (spid == 0) {
		if (pw) {
			if (setgid(pw->pw_gid) != 0 || setuid(pw->pw_uid) != 0)
				_exit(1);
			setenv("USER", pw->pw_name, 1);
			setenv("LOGNAME", pw->pw_name, 1);
			setenv("HOME", pw->pw_dir && pw->pw_dir[0] ? pw->pw_dir : "/", 1);
			setenv("SHELL", pw->pw_shell && pw->pw_shell[0] ? pw->pw_shell : "/bin/sh", 1);
			(void)chdir(getenv("HOME"));
		}
		setenv("DISPLAY", display_str, 1);
		setenv("XAUTHORITY", uauth, 1);
		execl("/etc/X11/xdm/Xsession", "Xsession", (char *)NULL);
		execl("/usr/X11R6/bin/xterm", "xterm", (char *)NULL);
		_exit(127);
	}
	if (spid > 0)
		(void)waitpid(spid, &st, 0);
}

static void run_remote_xdmcp_session(const XdmSession *sess)
{
	struct in_addr ina;
	char dpy_str[64], dnum_str[16], auth_path[96];
	uint8_t ip4[4];
	Display *dpy = NULL;
	int i;

	ina.s_addr = sess->peer_ip_be;
	memcpy(ip4, &sess->peer_ip_be, 4);
	snprintf(dpy_str, sizeof(dpy_str), "%s:%u", inet_ntoa(ina), (unsigned)sess->disp_num);
	snprintf(dnum_str, sizeof(dnum_str), "%u", (unsigned)sess->disp_num);
	snprintf(auth_path, sizeof(auth_path), "/tmp/xdm-sess-%u.auth", (unsigned)sess->session_id);

	if (write_auth_entry(auth_path, FamilyInternet, ip4, 4, dnum_str,
	    sess->auth_proto, sess->auth_data, sess->auth_len) != 0)
		_exit(1);
	setenv("XAUTHORITY", auth_path, 1);
	setenv("DISPLAY", dpy_str, 1);

	for (i = 0; i < 60; i++) {
		dpy = XOpenDisplay(dpy_str);
		if (dpy)
			break;
		usleep(50000);
	}
	if (!dpy) {
		unlink(auth_path);
		_exit(1);
	}

	if (g_test_auto_close) {
		Window w = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 20, 20, 200, 120,
		    1, WhitePixel(dpy, 0), 0x1084u);
		XStoreName(dpy, w, "PanoBSD-XDMCP-Greeter");
		XMapWindow(dpy, w);
		XSync(dpy, False);
		usleep(120000);
		XCloseDisplay(dpy);
		unlink(auth_path);
		_exit(0);
	} else {
		struct passwd *pw = run_graphical_greeter(dpy);
		XCloseDisplay(dpy);
		if (pw)
			launch_user_session(dpy_str, sess->auth_proto, sess->auth_data,
			    sess->auth_len, FamilyInternet, ip4, 4, (int)sess->disp_num, pw);
		unlink(auth_path);
		_exit(0);
	}
}

static XdmSession *find_session(uint32_t sid)
{
	int i;
	for (i = 0; i < MAX_XDM_SESSIONS; i++) {
		if (g_sessions[i].active && g_sessions[i].session_id == sid)
			return &g_sessions[i];
	}
	return NULL;
}

static void reap_sessions(void)
{
	int i, st = 0;
	for (i = 0; i < MAX_XDM_SESSIONS; i++) {
		if (g_sessions[i].active && g_sessions[i].pid > 0) {
			pid_t r = waitpid(g_sessions[i].pid, &st, WNOHANG);
			if (r > 0) {
				g_sessions[i].pid = -1;
				g_sessions[i].active = 0;
			}
		}
	}
}

static void handle_xdmcp_packet(int ufd, const uint8_t *pkt, size_t n,
    const struct sockaddr_in *from, socklen_t flen)
{
	XdmBuf rb, wb;
	uint16_t op = 0, plen = 0;
	uint8_t out[512];

	xdm_buf_init_rd(&rb, pkt, n);
	if (xdm_rd_header(&rb, &op, &plen) != 0)
		return;

	switch (op) {
	case XDMCP_QUERY:
	case XDMCP_BROADCAST_QUERY:
	case XDMCP_INDIRECT_QUERY: {
		char host[64];
		static const char status[] = "PanoBSD XDM Ready";
		if (gethostname(host, sizeof(host)) != 0 || !*host)
			snprintf(host, sizeof(host), "panobsd");
		host[sizeof(host) - 1] = '\0';
		xdm_buf_init_wr(&wb, out, sizeof(out));
		xdm_wr_header(&wb, XDMCP_WILLING);
		xdm_wr_array8(&wb, NULL, 0);
		xdm_wr_array8(&wb, (const uint8_t *)host, (uint16_t)strlen(host));
		xdm_wr_array8(&wb, (const uint8_t *)status, (uint16_t)(sizeof(status) - 1u));
		xdm_wr_finish_header(&wb);
		(void)sendto(ufd, wb.data, wb.len, 0, (const struct sockaddr *)from, flen);
		break;
	}

	case XDMCP_REQUEST: {
		uint16_t disp_num = xdm_rd16(&rb);
		uint8_t ntypes = xdm_rd8(&rb);
		uint8_t naddrs, nauths;
		uint8_t dummy[128];
		char chosen_proto[32];
		int i, slot = -1;
		uint32_t peer_ip = from->sin_addr.s_addr;

		snprintf(chosen_proto, sizeof(chosen_proto),
		    g_use_xdm_auth ? "XDM-AUTHORIZATION-1" : "MIT-MAGIC-COOKIE-1");
		for (i = 0; i < ntypes; i++)
			(void)xdm_rd16(&rb);
		naddrs = xdm_rd8(&rb);
		for (i = 0; i < naddrs; i++) {
			uint16_t al = 0;
			if (xdm_rd_array8(&rb, dummy, sizeof(dummy), &al) == 0 && i == 0 && al == 4)
				memcpy(&peer_ip, dummy, 4);
		}
		(void)xdm_rd_array8(&rb, dummy, sizeof(dummy), NULL); /* authName */
		(void)xdm_rd_array8(&rb, dummy, sizeof(dummy), NULL); /* authData */
		nauths = xdm_rd8(&rb);
		{
			int saw_mit = 0, saw_xdm = 0;
			for (i = 0; i < nauths; i++) {
				uint16_t al = 0;
				if (xdm_rd_array8(&rb, dummy, sizeof(dummy) - 1u, &al) == 0) {
					if (strcmp((char *)dummy, "MIT-MAGIC-COOKIE-1") == 0) saw_mit = 1;
					if (strcmp((char *)dummy, "XDM-AUTHORIZATION-1") == 0) saw_xdm = 1;
				}
			}
			if (g_use_xdm_auth && saw_xdm)
				snprintf(chosen_proto, sizeof(chosen_proto), "XDM-AUTHORIZATION-1");
			else if (saw_mit)
				snprintf(chosen_proto, sizeof(chosen_proto), "MIT-MAGIC-COOKIE-1");
			else if (saw_xdm)
				snprintf(chosen_proto, sizeof(chosen_proto), "XDM-AUTHORIZATION-1");
		}
		if (rb.err)
			break;

		reap_sessions();
		for (i = 0; i < MAX_XDM_SESSIONS; i++) {
			if (!g_sessions[i].active) { slot = i; break; }
		}
		if (slot < 0)
			slot = 0;
		g_sessions[slot].active = 1;
		g_sessions[slot].session_id = g_next_sid++;
		g_sessions[slot].disp_num = disp_num;
		g_sessions[slot].peer_ip_be = peer_ip;
		g_sessions[slot].pid = -1;
		snprintf(g_sessions[slot].auth_proto, sizeof(g_sessions[slot].auth_proto),
		    "%s", chosen_proto);
		xdm_random_bytes(g_sessions[slot].auth_data, 16);
		if (strcmp(chosen_proto, "XDM-AUTHORIZATION-1") == 0)
			g_sessions[slot].auth_data[8] = 0; /* 56-bit DES key per XDM spec */
		g_sessions[slot].auth_len = 16;

		xdm_buf_init_wr(&wb, out, sizeof(out));
		xdm_wr_header(&wb, XDMCP_ACCEPT);
		xdm_wr32(&wb, g_sessions[slot].session_id);
		xdm_wr_array8(&wb, NULL, 0);
		xdm_wr_array8(&wb, NULL, 0);
		xdm_wr_array8(&wb, (const uint8_t *)g_sessions[slot].auth_proto,
		    (uint16_t)strlen(g_sessions[slot].auth_proto));
		xdm_wr_array8(&wb, g_sessions[slot].auth_data, g_sessions[slot].auth_len);
		xdm_wr_finish_header(&wb);
		(void)sendto(ufd, wb.data, wb.len, 0, (const struct sockaddr *)from, flen);
		break;
	}

	case XDMCP_MANAGE: {
		uint32_t sid = xdm_rd32(&rb);
		uint16_t disp_num = xdm_rd16(&rb);
		XdmSession *s = find_session(sid);
		pid_t cpid;
		if (!s || rb.err) {
			xdm_buf_init_wr(&wb, out, sizeof(out));
			xdm_wr_header(&wb, XDMCP_REFUSE);
			xdm_wr32(&wb, sid);
			xdm_wr_finish_header(&wb);
			(void)sendto(ufd, wb.data, wb.len, 0, (const struct sockaddr *)from, flen);
			break;
		}
		s->disp_num = disp_num;
		cpid = fork();
		if (cpid == 0) {
			close(ufd);
			run_remote_xdmcp_session(s);
			_exit(0);
		}
		if (cpid > 0)
			s->pid = cpid;
		break;
	}

	case XDMCP_KEEPALIVE: {
		uint16_t disp_num = xdm_rd16(&rb);
		uint32_t sid = xdm_rd32(&rb);
		XdmSession *s;
		(void)disp_num;
		reap_sessions();
		s = find_session(sid);
		xdm_buf_init_wr(&wb, out, sizeof(out));
		xdm_wr_header(&wb, XDMCP_ALIVE);
		xdm_wr8(&wb, (s && s->pid > 0) ? 1 : 0);
		xdm_wr32(&wb, sid);
		xdm_wr_finish_header(&wb);
		(void)sendto(ufd, wb.data, wb.len, 0, (const struct sockaddr *)from, flen);
		break;
	}

	default:
		break;
	}
}

static void run_local_display_loop(void)
{
	while (g_xdm_running) {
		uint8_t cookie[16];
		char auth_file[] = "/tmp/xdm-auth-:0";
		uint8_t dummy_addr = 0;
		pid_t xpid;
		Display *dpy = NULL;
		int i, st = 0;

		xdm_random_bytes(cookie, sizeof(cookie));
		if (write_auth_entry(auth_file, FamilyLocal, &dummy_addr, 0, "0",
		    "MIT-MAGIC-COOKIE-1", cookie, sizeof(cookie)) != 0)
			break;

		xpid = fork();
		if (xpid == 0) {
			execl("/usr/X11R6/bin/Xfbdev", "Xfbdev", ":0", "-auth", auth_file, (char *)NULL);
			_exit(127);
		}
		if (xpid < 0)
			break;

		setenv("XAUTHORITY", auth_file, 1);
		setenv("DISPLAY", ":0", 1);
		for (i = 0; i < 60 && g_xdm_running; i++) {
			dpy = XOpenDisplay(":0");
			if (dpy)
				break;
			usleep(50000);
		}
		if (dpy) {
			struct passwd *pw = run_graphical_greeter(dpy);
			XCloseDisplay(dpy);
			if (pw)
				launch_user_session(":0", "MIT-MAGIC-COOKIE-1", cookie,
				    sizeof(cookie), FamilyLocal, &dummy_addr, 0, 0, pw);
		}
		kill(xpid, SIGTERM);
		(void)waitpid(xpid, &st, 0);
		unlink(auth_file);
	}
}

int main(int argc, char **argv)
{
	int ufd, i, one = 1;
	struct sockaddr_in sin;

	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-port") == 0 && i + 1 < argc)
			g_udp_port = atoi(argv[++i]);
		else if (strcmp(argv[i], "-xdmcp-only") == 0)
			g_xdmcp_only = 1;
		else if (strcmp(argv[i], "-test-auto-close") == 0)
			g_test_auto_close = 1;
		else if (strcmp(argv[i], "-auth-proto") == 0 && i + 1 < argc) {
			i++;
			g_use_xdm_auth = (strcmp(argv[i], "XDM-AUTHORIZATION-1") == 0);
		}
	}

	signal(SIGINT, sig_handler);
	signal(SIGTERM, sig_handler);

	if (!g_xdmcp_only) {
		run_local_display_loop();
		return 0;
	}

	ufd = socket(AF_INET, SOCK_DGRAM, 0);
	if (ufd < 0) {
		perror("xdm: socket");
		return 1;
	}
	setsockopt(ufd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_port = htons((uint16_t)g_udp_port);
	sin.sin_addr.s_addr = INADDR_ANY;
	if (bind(ufd, (struct sockaddr *)&sin, sizeof(sin)) < 0) {
		perror("xdm: bind");
		close(ufd);
		return 1;
	}
	fcntl(ufd, F_SETFL, O_NONBLOCK);

	while (g_xdm_running) {
		fd_set rfds;
		struct timeval tv;
		FD_ZERO(&rfds);
		FD_SET(ufd, &rfds);
		tv.tv_sec = 0;
		tv.tv_usec = 200000;
		if (select(ufd + 1, &rfds, NULL, NULL, &tv) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (FD_ISSET(ufd, &rfds)) {
			uint8_t pkt[1024];
			struct sockaddr_in from;
			socklen_t flen = sizeof(from);
			ssize_t n;
			while ((n = recvfrom(ufd, pkt, sizeof(pkt), 0,
			    (struct sockaddr *)&from, &flen)) > 0) {
				handle_xdmcp_packet(ufd, pkt, (size_t)n, &from, flen);
				flen = sizeof(from);
			}
		}
		reap_sessions();
	}

	for (i = 0; i < MAX_XDM_SESSIONS; i++) {
		if (g_sessions[i].active && g_sessions[i].pid > 0) {
			int st = 0;
			kill(g_sessions[i].pid, SIGTERM);
			(void)waitpid(g_sessions[i].pid, &st, 0);
		}
	}
	close(ufd);
	return 0;
}
