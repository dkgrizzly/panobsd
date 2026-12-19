/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include <X11/Xlib.h>
#include <X11/Xauth.h>
#include <X11/XdmWrap.h>
#include <X11/Xproto.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <X11/extensions/Xrandr.h>
#include "../common/font8x16.h"

#define EVQ_CAP 256
#define PAD4(n) (((n) + 3u) & ~3u)

typedef struct {
	XID    id;
	int    func;
	uint32_t fg;
	uint32_t bg;
	int    lw;
	Font   font;
	int    subwindow_mode;
} LocalGC;

struct _XDisplay {
	int      fd;
	uint32_t rid_base;
	uint32_t rid_mask;
	uint32_t next_rid;
	uint16_t seq;
	int      last_error;
	Visual   root_visual;
	Depth    root_depth_obj;
	Screen   screen;
	char    *display_name;
	char    *vendor;
	uint8_t *txbuf;
	size_t   txcap;
	size_t   txlen;
	XEvent   evq[EVQ_CAP];
	int      ev_head;
	int      ev_tail;
	int      ev_cnt;
	LocalGC  gcs[64];
	int      ngcs;
	uint8_t  key_syms[256][2];
	uint32_t key_table[256][2];
	int      keymap_loaded;
	int      io_err;
};

static int write_all(int fd, const uint8_t *buf, size_t len)
{
	size_t off = 0;
	while (off < len) {
		ssize_t n = write(fd, buf + off, len - off);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			return -1;
		off += (size_t)n;
	}
	return 0;
}

static int read_all(int fd, uint8_t *buf, size_t len)
{
	size_t off = 0;
	while (off < len) {
		ssize_t n = read(fd, buf + off, len - off);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			return -1;
		off += (size_t)n;
	}
	return 0;
}

static void evq_push(Display *dpy, const XEvent *ev)
{
	if (dpy->ev_cnt >= EVQ_CAP) {
		dpy->ev_head = (dpy->ev_head + 1) % EVQ_CAP;
		dpy->ev_cnt--;
	}
	dpy->evq[dpy->ev_tail] = *ev;
	dpy->ev_tail = (dpy->ev_tail + 1) % EVQ_CAP;
	dpy->ev_cnt++;
}

static int evq_pop(Display *dpy, XEvent *out)
{
	if (dpy->ev_cnt <= 0)
		return 0;
	*out = dpy->evq[dpy->ev_head];
	dpy->ev_head = (dpy->ev_head + 1) % EVQ_CAP;
	dpy->ev_cnt--;
	return 1;
}

static XID alloc_xid(Display *dpy)
{
	return (dpy->rid_base | (dpy->next_rid++ & dpy->rid_mask));
}

static int flush_tx(Display *dpy)
{
	int rc;
	if (!dpy || dpy->fd < 0)
		return -1;
	if (dpy->txlen == 0)
		return 0;
	rc = write_all(dpy->fd, dpy->txbuf, dpy->txlen);
	dpy->txlen = 0;
	return rc;
}

static uint8_t *reserve_tx(Display *dpy, size_t bytes)
{
	size_t aligned = PAD4(bytes);
	if (dpy->txlen + aligned > dpy->txcap) {
		if (flush_tx(dpy) != 0)
			return NULL;
		if (aligned > dpy->txcap) {
			uint8_t *nb = (uint8_t *)realloc(dpy->txbuf, aligned + 4096u);
			if (!nb)
				return NULL;
			dpy->txbuf = nb;
			dpy->txcap = aligned + 4096u;
		}
	}
	{
		uint8_t *p = dpy->txbuf + dpy->txlen;
		memset(p, 0, aligned);
		dpy->txlen += aligned;
		dpy->seq++;
		return p;
	}
}

static void wr16(uint8_t *p, uint16_t v)
{
	memcpy(p, &v, 2);
}

static void wr32(uint8_t *p, uint32_t v)
{
	memcpy(p, &v, 4);
}

static uint16_t rd16(const uint8_t *p)
{
	uint16_t v;
	memcpy(&v, p, 2);
	return v;
}

static uint32_t rd32(const uint8_t *p)
{
	uint32_t v;
	memcpy(&v, p, 4);
	return v;
}

static void decode_wire_event(Display *dpy, const xEvent *wev, XEvent *ev)
{
	uint8_t type = wev->type & 0x7Fu;
	memset(ev, 0, sizeof(*ev));
	ev->type = type;
	ev->xany.serial = wev->sequenceNumber;
	ev->xany.send_event = (wev->type & 0x80u) ? True : False;
	ev->xany.display = dpy;

	switch (type) {
	case KeyPress:
	case KeyRelease:
		ev->xkey.window = wev->u.keyButtonPointer.event;
		ev->xkey.root = wev->u.keyButtonPointer.root;
		ev->xkey.subwindow = wev->u.keyButtonPointer.child;
		ev->xkey.time = wev->u.keyButtonPointer.time;
		ev->xkey.x = wev->u.keyButtonPointer.eventX;
		ev->xkey.y = wev->u.keyButtonPointer.eventY;
		ev->xkey.x_root = wev->u.keyButtonPointer.rootX;
		ev->xkey.y_root = wev->u.keyButtonPointer.rootY;
		ev->xkey.state = wev->u.keyButtonPointer.state;
		ev->xkey.keycode = wev->detail;
		ev->xkey.same_screen = wev->u.keyButtonPointer.sameScreen;
		break;
	case ButtonPress:
	case ButtonRelease:
		ev->xbutton.window = wev->u.keyButtonPointer.event;
		ev->xbutton.root = wev->u.keyButtonPointer.root;
		ev->xbutton.subwindow = wev->u.keyButtonPointer.child;
		ev->xbutton.time = wev->u.keyButtonPointer.time;
		ev->xbutton.x = wev->u.keyButtonPointer.eventX;
		ev->xbutton.y = wev->u.keyButtonPointer.eventY;
		ev->xbutton.x_root = wev->u.keyButtonPointer.rootX;
		ev->xbutton.y_root = wev->u.keyButtonPointer.rootY;
		ev->xbutton.state = wev->u.keyButtonPointer.state;
		ev->xbutton.button = wev->detail;
		ev->xbutton.same_screen = wev->u.keyButtonPointer.sameScreen;
		break;
	case MotionNotify:
		ev->xmotion.window = wev->u.keyButtonPointer.event;
		ev->xmotion.root = wev->u.keyButtonPointer.root;
		ev->xmotion.subwindow = wev->u.keyButtonPointer.child;
		ev->xmotion.time = wev->u.keyButtonPointer.time;
		ev->xmotion.x = wev->u.keyButtonPointer.eventX;
		ev->xmotion.y = wev->u.keyButtonPointer.eventY;
		ev->xmotion.x_root = wev->u.keyButtonPointer.rootX;
		ev->xmotion.y_root = wev->u.keyButtonPointer.rootY;
		ev->xmotion.state = wev->u.keyButtonPointer.state;
		ev->xmotion.is_hint = wev->detail;
		ev->xmotion.same_screen = wev->u.keyButtonPointer.sameScreen;
		break;
	case EnterNotify:
	case LeaveNotify:
		ev->xcrossing.window = wev->u.keyButtonPointer.event;
		ev->xcrossing.root = wev->u.keyButtonPointer.root;
		ev->xcrossing.subwindow = wev->u.keyButtonPointer.child;
		ev->xcrossing.time = wev->u.keyButtonPointer.time;
		ev->xcrossing.x = wev->u.keyButtonPointer.eventX;
		ev->xcrossing.y = wev->u.keyButtonPointer.eventY;
		ev->xcrossing.x_root = wev->u.keyButtonPointer.rootX;
		ev->xcrossing.y_root = wev->u.keyButtonPointer.rootY;
		ev->xcrossing.state = wev->u.keyButtonPointer.state;
		ev->xcrossing.same_screen = wev->u.keyButtonPointer.sameScreen;
		break;
	case FocusIn:
	case FocusOut:
		ev->xfocus.window = wev->u.w32[0];
		ev->xfocus.mode = wev->u.w32[1];
		ev->xfocus.detail = wev->detail;
		break;
	case Expose:
		ev->xexpose.window = wev->u.expose.window;
		ev->xexpose.x = wev->u.expose.x;
		ev->xexpose.y = wev->u.expose.y;
		ev->xexpose.width = wev->u.expose.width;
		ev->xexpose.height = wev->u.expose.height;
		ev->xexpose.count = wev->u.expose.count;
		break;
	case ConfigureNotify:
		ev->xconfigure.event = wev->u.configure.event;
		ev->xconfigure.window = wev->u.configure.window;
		ev->xconfigure.x = wev->u.configure.x;
		ev->xconfigure.y = wev->u.configure.y;
		ev->xconfigure.width = wev->u.configure.width;
		ev->xconfigure.height = wev->u.configure.height;
		ev->xconfigure.border_width = wev->u.configure.borderWidth;
		ev->xconfigure.above = wev->u.configure.aboveSibling;
		ev->xconfigure.override_redirect = wev->u.configure.overrideRedirect;
		if (ev->xconfigure.window == dpy->screen.root) {
			dpy->screen.width = ev->xconfigure.width;
			dpy->screen.height = ev->xconfigure.height;
			dpy->screen.mwidth = ev->xconfigure.width / 4;
			dpy->screen.mheight = ev->xconfigure.height / 4;
		}
		break;
	case ConfigureRequest:
		ev->xconfigurerequest.parent = wev->u.configureRequest.parent;
		ev->xconfigurerequest.window = wev->u.configureRequest.window;
		ev->xconfigurerequest.x = wev->u.configureRequest.x;
		ev->xconfigurerequest.y = wev->u.configureRequest.y;
		ev->xconfigurerequest.width = wev->u.configureRequest.width;
		ev->xconfigurerequest.height = wev->u.configureRequest.height;
		ev->xconfigurerequest.border_width = wev->u.configureRequest.borderWidth;
		ev->xconfigurerequest.value_mask = wev->u.configureRequest.valueMask;
		ev->xconfigurerequest.above = wev->u.configureRequest.sibling;
		ev->xconfigurerequest.detail = wev->detail;
		break;
	case MapNotify:
		ev->xmap.event = wev->u.mapUnmap.event;
		ev->xmap.window = wev->u.mapUnmap.window;
		ev->xmap.override_redirect = wev->u.mapUnmap.overrideRedirect;
		break;
	case UnmapNotify:
		ev->xunmap.event = wev->u.mapUnmap.event;
		ev->xunmap.window = wev->u.mapUnmap.window;
		ev->xunmap.from_configure = wev->u.mapUnmap.fromConfigure;
		break;
	case MapRequest:
		ev->xmaprequest.parent = wev->u.mapRequest.parent;
		ev->xmaprequest.window = wev->u.mapRequest.window;
		break;
	case ReparentNotify:
		ev->xreparent.event = wev->u.reparent.event;
		ev->xreparent.window = wev->u.reparent.window;
		ev->xreparent.parent = wev->u.reparent.parent;
		ev->xreparent.x = wev->u.reparent.x;
		ev->xreparent.y = wev->u.reparent.y;
		ev->xreparent.override_redirect = wev->u.reparent.override;
		break;
	case DestroyNotify:
		ev->xdestroywindow.event = wev->u.mapUnmap.event;
		ev->xdestroywindow.window = wev->u.mapUnmap.window;
		break;
	case PropertyNotify:
		ev->xproperty.window = wev->u.property.window;
		ev->xproperty.atom = wev->u.property.atom;
		ev->xproperty.time = wev->u.property.time;
		ev->xproperty.state = wev->u.property.state;
		break;
	case ClientMessage:
		ev->xclient.window = wev->u.clientMessage.window;
		ev->xclient.message_type = wev->u.clientMessage.type;
		ev->xclient.format = wev->detail;
		memcpy(ev->xclient.data.b, wev->u.clientMessage.data8, 20);
		break;
	default:
		if (type == PANO_RANDR_EVENT_BASE + RRScreenChangeNotify) {
			XRRScreenChangeNotifyEvent *re = (XRRScreenChangeNotifyEvent *)ev;
			re->window = wev->u.rrScreenChange.window;
			re->root = wev->u.rrScreenChange.root;
			re->timestamp = wev->u.rrScreenChange.timestamp;
			re->config_timestamp = wev->u.rrScreenChange.configTimestamp;
			re->size_index = wev->u.rrScreenChange.sizeID;
			re->subpixel_order = wev->u.rrScreenChange.subpixelOrder;
			re->rotation = wev->u.rrScreenChange.rotation;
			re->width = wev->u.rrScreenChange.widthInPixels;
			re->height = wev->u.rrScreenChange.heightInPixels;
			re->mwidth = wev->u.rrScreenChange.widthInMillimeters;
			re->mheight = wev->u.rrScreenChange.heightInMillimeters;
		} else {
			/* Preserve non-XAnyEvent tail bytes without clobbering XAnyEvent header */
			size_t hdr = sizeof(XAnyEvent);
			if (hdr < 32u)
				memcpy((uint8_t *)ev + hdr, (const uint8_t *)wev + hdr, 32u - hdr);
			ev->xany.window = wev->u.w32[1];
		}
		break;
	}
}

static int read_packet_and_dispatch(Display *dpy, xGenericReply *rep_out, uint8_t **extra_out, size_t *extra_len_out, uint16_t want_seq, int want_reply)
{
	uint8_t pkt[32];
	if (read_all(dpy->fd, pkt, 32) != 0)
		return -1;

	if (pkt[0] == 0) {
		xError err;
		memcpy(&err, pkt, 32);
		dpy->last_error = err.errorCode;
		if (want_reply && err.sequenceNumber == want_seq)
			return -2;
		return 0;
	}
	if (pkt[0] == 1) {
		xGenericReply rep;
		size_t extra_bytes;
		uint8_t *ebuf = NULL;
		memcpy(&rep, pkt, 32);
		extra_bytes = (size_t)rep.length * 4u;
		if (extra_bytes > 0) {
			ebuf = (uint8_t *)malloc(extra_bytes);
			if (!ebuf || read_all(dpy->fd, ebuf, extra_bytes) != 0) {
				free(ebuf);
				return -1;
			}
		}
		if (want_reply && rep.sequenceNumber == want_seq) {
			*rep_out = rep;
			if (extra_out) {
				*extra_out = ebuf;
				if (extra_len_out)
					*extra_len_out = extra_bytes;
			} else {
				free(ebuf);
			}
			return 1;
		}
		free(ebuf);
		return 0;
	}
	{
		xEvent wev;
		XEvent ev;
		memcpy(&wev, pkt, 32);
		decode_wire_event(dpy, &wev, &ev);
		evq_push(dpy, &ev);
	}
	return 0;
}

static int wait_reply(Display *dpy, uint16_t seq, xGenericReply *rep_out, uint8_t **extra_out, size_t *extra_len_out)
{
	if (flush_tx(dpy) != 0)
		return -1;
	for (;;) {
		int rc = read_packet_and_dispatch(dpy, rep_out, extra_out, extra_len_out, seq, 1);
		if (rc == 1)
			return 0;
		if (rc < 0)
			return rc;
	}
}

static LocalGC *find_local_gc(Display *dpy, GC gc)
{
	int i;
	for (i = 0; i < dpy->ngcs; i++) {
		if (dpy->gcs[i].id == gc)
			return &dpy->gcs[i];
	}
	return NULL;
}

const char *XDisplayName(const char *str)
{
	if (str && *str)
		return str;
	str = getenv("DISPLAY");
	return (str && *str) ? str : ":0";
}

const char *XServerVendor(Display *dpy)
{
	return (dpy && dpy->vendor) ? dpy->vendor : "PanoBSD Xfbdev";
}

Display *XOpenDisplay(const char *display_name)
{
	const char *dspec = XDisplayName(display_name);
	const char *colon = strchr(dspec, ':');
	int disp_num = 0;
	char host[128];
	int fd = -1;
	int used_unix = 0;
	struct sockaddr_in remote_sin;

	memset(&remote_sin, 0, sizeof(remote_sin));
	memset(host, 0, sizeof(host));
	if (colon) {
		size_t hlen = (size_t)(colon - dspec);
		if (hlen >= sizeof(host))
			hlen = sizeof(host) - 1;
		memcpy(host, dspec, hlen);
		disp_num = atoi(colon + 1);
	} else {
		disp_num = atoi(dspec);
	}
	if (disp_num < 0 || disp_num > 99)
		disp_num = 0;

	if (host[0] == '\0' || strcmp(host, "unix") == 0) {
		struct sockaddr_un sa;
		const char *sockdir = getenv("PANOBSD_X11_SOCKDIR");
		if (!sockdir || !*sockdir)
			sockdir = "/tmp/.X11-unix";
		fd = socket(AF_UNIX, SOCK_STREAM, 0);
		if (fd >= 0) {
			memset(&sa, 0, sizeof(sa));
			sa.sun_family = AF_UNIX;
			snprintf(sa.sun_path, sizeof(sa.sun_path), "%s/X%d", sockdir, disp_num);
#if !defined(__linux__)
			sa.sun_len = (unsigned char)(sizeof(sa));
#endif
			if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
				close(fd);
				fd = -1;
			} else {
				used_unix = 1;
			}
		}
	}

	if (fd < 0 && ((host[0] != '\0' && strcmp(host, "unix") != 0) ||
	    host[0] == '\0')) {
		const char *target = (host[0] && strcmp(host, "unix") != 0) ? host : "127.0.0.1";
		struct hostent *he;

		fd = socket(AF_INET, SOCK_STREAM, 0);
		if (fd >= 0) {
			memset(&remote_sin, 0, sizeof(remote_sin));
			remote_sin.sin_family = AF_INET;
			remote_sin.sin_port = htons((uint16_t)(6000 + disp_num));
			if (inet_aton(target, &remote_sin.sin_addr) == 0) {
				he = gethostbyname(target);
				if (he && he->h_addr_list && he->h_addr_list[0])
					memcpy(&remote_sin.sin_addr, he->h_addr_list[0], 4);
				else
					remote_sin.sin_addr.s_addr = htonl(0x7F000001u);
			}
			if (connect(fd, (struct sockaddr *)&remote_sin, sizeof(remote_sin)) < 0) {
				close(fd);
				fd = -1;
			}
		}
	}

	if (fd < 0)
		return NULL;

	{
		xConnClientPrefix pref;
		xConnSetupPrefix sp;
		xConnSetup cs;
		uint8_t *setup_buf, *p;
		size_t setup_bytes;
		xWindowRoot root;
		xDepth dep;
		xVisualType vis;
		Display *dpy;
		Xauth *au = NULL;
		char *auth_types[2] = { "XDM-AUTHORIZATION-1", "MIT-MAGIC-COOKIE-1" };
		int auth_lens[2] = { 19, 18 };
		char disp_num_s[16];
		uint8_t xdm_pkt24[24];
		const uint8_t *auth_data = NULL;
		uint16_t auth_plen = 0, auth_dlen = 0;

		snprintf(disp_num_s, sizeof(disp_num_s), "%d", disp_num);
		if (used_unix) {
			char hname[128];
			uint32_t loop_ip = htonl(INADDR_LOOPBACK);
			if (gethostname(hname, sizeof(hname)) != 0)
				snprintf(hname, sizeof(hname), "localhost");
			hname[sizeof(hname) - 1] = '\0';
			au = XauGetBestAuthByAddr(FamilyLocal, (unsigned short)strlen(hname), hname,
			    (unsigned short)strlen(disp_num_s), disp_num_s, 2, auth_types, auth_lens);
			if (!au)
				au = XauGetBestAuthByAddr(FamilyInternet, 4, (const char *)&loop_ip,
				    (unsigned short)strlen(disp_num_s), disp_num_s, 2, auth_types, auth_lens);
			if (!au)
				au = XauGetBestAuthByAddr(FamilyWild, 0, "",
				    (unsigned short)strlen(disp_num_s), disp_num_s, 2, auth_types, auth_lens);
		} else {
			au = XauGetBestAuthByAddr(FamilyInternet, 4, (const char *)&remote_sin.sin_addr.s_addr,
			    (unsigned short)strlen(disp_num_s), disp_num_s, 2, auth_types, auth_lens);
			if (!au)
				au = XauGetBestAuthByAddr(FamilyWild, 0, "",
				    (unsigned short)strlen(disp_num_s), disp_num_s, 2, auth_types, auth_lens);
		}

		memset(&pref, 0, sizeof(pref));
		pref.byteOrder = 'l';
		pref.majorVersion = X_PROTOCOL;
		pref.minorVersion = X_PROTOCOL_REVISION;

		if (au && au->name_length > 0 && au->name) {
			auth_plen = au->name_length;
			if (au->name_length == 19 && memcmp(au->name, "XDM-AUTHORIZATION-1", 19) == 0 &&
			    au->data_length == 16 && au->data) {
				struct sockaddr_in lsa;
				socklen_t llen = sizeof(lsa);
				uint32_t lip = htonl(INADDR_LOOPBACK);
				uint16_t lport = 0;
				if (!used_unix && getsockname(fd, (struct sockaddr *)&lsa, &llen) == 0 &&
				    lsa.sin_family == AF_INET) {
					lip = lsa.sin_addr.s_addr ? lsa.sin_addr.s_addr : htonl(INADDR_LOOPBACK);
					lport = lsa.sin_port;
				}
				XdmAuthBuildClientPacket((const uint8_t *)au->data, lip, lport,
				    (uint32_t)time(NULL), xdm_pkt24);
				auth_data = xdm_pkt24;
				auth_dlen = 24;
			} else {
				auth_data = (const uint8_t *)au->data;
				auth_dlen = au->data_length;
			}
		}
		pref.nbytesAuthProto = auth_plen;
		pref.nbytesAuthString = auth_dlen;

		{
			size_t ppad = PAD4(auth_plen), dpad = PAD4(auth_dlen);
			size_t ctot = sizeof(pref) + ppad + dpad;
			uint8_t *cbuf = (uint8_t *)calloc(1, ctot);
			int wr_rc = -1;
			if (cbuf) {
				memcpy(cbuf, &pref, sizeof(pref));
				if (auth_plen > 0) memcpy(cbuf + sizeof(pref), au->name, auth_plen);
				if (auth_dlen > 0 && auth_data) memcpy(cbuf + sizeof(pref) + ppad, auth_data, auth_dlen);
				wr_rc = write_all(fd, cbuf, ctot);
				free(cbuf);
			}
			XauDisposeAuth(au);
			if (wr_rc != 0 || read_all(fd, (uint8_t *)&sp, sizeof(sp)) != 0 ||
			    sp.success != 1) {
				close(fd);
				return NULL;
			}
		}
		setup_bytes = (size_t)sp.length * 4u;
		setup_buf = (uint8_t *)malloc(setup_bytes ? setup_bytes : 1u);
		if (!setup_buf || read_all(fd, setup_buf, setup_bytes) != 0 ||
		    setup_bytes < sizeof(xConnSetup)) {
			free(setup_buf);
			close(fd);
			return NULL;
		}

		dpy = (Display *)calloc(1, sizeof(Display));
		if (!dpy) {
			free(setup_buf);
			close(fd);
			return NULL;
		}
		dpy->fd = fd;
		dpy->display_name = strdup(dspec);
		dpy->txcap = 65536u;
		dpy->txbuf = (uint8_t *)malloc(dpy->txcap);

		p = setup_buf;
		memcpy(&cs, p, sizeof(cs));
		p += sizeof(cs);
		dpy->rid_base = cs.ridBase;
		dpy->rid_mask = cs.ridMask;
		dpy->next_rid = 1;
		if (cs.nbytesVendor > 0 && (size_t)(p - setup_buf) + cs.nbytesVendor <= setup_bytes) {
			dpy->vendor = (char *)malloc(cs.nbytesVendor + 1u);
			memcpy(dpy->vendor, p, cs.nbytesVendor);
			dpy->vendor[cs.nbytesVendor] = '\0';
		} else {
			dpy->vendor = strdup("PanoBSD Xfbdev");
		}
		p += PAD4(cs.nbytesVendor);
		p += (size_t)cs.numFormats * sizeof(xPixmapFormat);

		memset(&root, 0, sizeof(root));
		if ((size_t)(p - setup_buf) + sizeof(root) <= setup_bytes) {
			memcpy(&root, p, sizeof(root));
			p += sizeof(root);
		}
		memset(&vis, 0, sizeof(vis));
		if ((size_t)(p - setup_buf) + sizeof(dep) + sizeof(vis) <= setup_bytes) {
			memcpy(&dep, p, sizeof(dep));
			p += sizeof(dep);
			memcpy(&vis, p, sizeof(vis));
		}

		dpy->root_visual.visualid = root.rootVisualID;
		dpy->root_visual.c_class = vis.c_class ? vis.c_class : TrueColor;
		dpy->root_visual.red_mask = vis.redMask;
		dpy->root_visual.green_mask = vis.greenMask;
		dpy->root_visual.blue_mask = vis.blueMask;
		dpy->root_visual.bits_per_rgb = vis.bitsPerRGB ? vis.bitsPerRGB : 8;
		dpy->root_visual.map_entries = vis.colormapEntries ? vis.colormapEntries : 256;

		dpy->root_depth_obj.depth = root.rootDepth ? root.rootDepth : 16;
		dpy->root_depth_obj.nvisuals = 1;
		dpy->root_depth_obj.visuals = &dpy->root_visual;

		dpy->screen.root = root.windowId;
		dpy->screen.width = root.pixWidth;
		dpy->screen.height = root.pixHeight;
		dpy->screen.mwidth = root.mmWidth ? root.mmWidth : (root.pixWidth / 4);
		dpy->screen.mheight = root.mmHeight ? root.mmHeight : (root.pixHeight / 4);
		dpy->screen.ndepths = 1;
		dpy->screen.depths = &dpy->root_depth_obj;
		dpy->screen.root_depth = root.rootDepth ? root.rootDepth : 16;
		dpy->screen.root_visual = &dpy->root_visual;
		dpy->screen.cmap = root.defaultColormap;
		dpy->screen.white_pixel = root.whitePixel;
		dpy->screen.black_pixel = root.blackPixel;

		free(setup_buf);
		dpy->screen.default_gc = XCreateGC(dpy, dpy->screen.root, 0, NULL);
		return dpy;
	}
}

int XCloseDisplay(Display *dpy)
{
	if (!dpy)
		return 0;
	flush_tx(dpy);
	if (dpy->fd >= 0)
		close(dpy->fd);
	free(dpy->txbuf);
	free(dpy->display_name);
	free(dpy->vendor);
	free(dpy);
	return 0;
}

int XFlush(Display *dpy)
{
	return flush_tx(dpy);
}

int XSync(Display *dpy, Bool discard)
{
	XWindowAttributes wa;
	if (!dpy)
		return -1;
	XGetWindowAttributes(dpy, dpy->screen.root, &wa);
	if (discard) {
		dpy->ev_head = dpy->ev_tail = dpy->ev_cnt = 0;
	}
	return 0;
}

int XConnectionNumber(Display *dpy) { return dpy ? dpy->fd : -1; }
Window XRootWindow(Display *dpy, int scr) { (void)scr; return dpy ? dpy->screen.root : None; }
int XDisplayWidth(Display *dpy, int scr) { (void)scr; return dpy ? dpy->screen.width : 0; }
int XDisplayHeight(Display *dpy, int scr) { (void)scr; return dpy ? dpy->screen.height : 0; }
int XDefaultDepth(Display *dpy, int scr) { (void)scr; return dpy ? dpy->screen.root_depth : 16; }
GC XDefaultGC(Display *dpy, int scr) { (void)scr; return dpy ? dpy->screen.default_gc : None; }
Colormap XDefaultColormap(Display *dpy, int scr) { (void)scr; return dpy ? dpy->screen.cmap : None; }
Visual *XDefaultVisual(Display *dpy, int scr) { (void)scr; return dpy ? dpy->screen.root_visual : NULL; }
unsigned long XBlackPixel(Display *dpy, int scr) { (void)scr; return dpy ? dpy->screen.black_pixel : 0; }
unsigned long XWhitePixel(Display *dpy, int scr) { (void)scr; return dpy ? dpy->screen.white_pixel : 0xFFFFu; }

Window XCreateWindow(Display *dpy, Window parent, int x, int y,
    unsigned int width, unsigned int height, unsigned int border_width,
    int depth, unsigned int c_class, Visual *visual,
    unsigned long valuemask, XSetWindowAttributes *attributes)
{
	Window wid;
	uint32_t vals[16];
	int nvals = 0;
	uint32_t vmask = (uint32_t)valuemask;
	uint8_t *p;
	size_t bytes;

	(void)c_class;
	(void)visual;
	if (!dpy)
		return None;
	wid = alloc_xid(dpy);
	if (attributes) {
		if (vmask & CWBackPixmap)      vals[nvals++] = (uint32_t)attributes->background_pixmap;
		if (vmask & CWBackPixel)       vals[nvals++] = (uint32_t)attributes->background_pixel;
		if (vmask & CWBorderPixmap)    vals[nvals++] = (uint32_t)attributes->border_pixmap;
		if (vmask & CWBorderPixel)     vals[nvals++] = (uint32_t)attributes->border_pixel;
		if (vmask & CWOverrideRedirect) vals[nvals++] = attributes->override_redirect ? 1u : 0u;
		if (vmask & CWEventMask)       vals[nvals++] = (uint32_t)attributes->event_mask;
	}
	bytes = 32u + (size_t)nvals * 4u;
	p = reserve_tx(dpy, bytes);
	if (!p)
		return None;
	p[0] = X_CreateWindow;
	p[1] = (uint8_t)(depth ? depth : dpy->screen.root_depth);
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr32(p + 4, wid);
	wr32(p + 8, parent ? parent : dpy->screen.root);
	wr16(p + 12, (uint16_t)(int16_t)x);
	wr16(p + 14, (uint16_t)(int16_t)y);
	wr16(p + 16, (uint16_t)width);
	wr16(p + 18, (uint16_t)height);
	wr16(p + 20, (uint16_t)border_width);
	wr16(p + 22, (uint16_t)InputOutput);
	wr32(p + 24, dpy->root_visual.visualid);
	wr32(p + 28, vmask);
	if (nvals > 0)
		memcpy(p + 32, vals, (size_t)nvals * 4u);
	return wid;
}

Window XCreateSimpleWindow(Display *dpy, Window parent, int x, int y,
    unsigned int width, unsigned int height, unsigned int border_width,
    unsigned long border, unsigned long background)
{
	XSetWindowAttributes swa;
	memset(&swa, 0, sizeof(swa));
	swa.border_pixel = border;
	swa.background_pixel = background;
	return XCreateWindow(dpy, parent, x, y, width, height, border_width,
	    CopyFromParent, InputOutput, CopyFromParent,
	    CWBackPixel | CWBorderPixel, &swa);
}

static int send_simple_win_req(Display *dpy, uint8_t op, Window w)
{
	uint8_t *p = reserve_tx(dpy, 8);
	if (!p)
		return -1;
	p[0] = op;
	wr16(p + 2, 2);
	wr32(p + 4, w);
	return 0;
}

int XDestroyWindow(Display *dpy, Window w) { return send_simple_win_req(dpy, X_DestroyWindow, w); }
int XMapWindow(Display *dpy, Window w) { return send_simple_win_req(dpy, X_MapWindow, w); }
int XMapSubwindows(Display *dpy, Window w) { return send_simple_win_req(dpy, X_MapSubwindows, w); }
int XUnmapWindow(Display *dpy, Window w) { return send_simple_win_req(dpy, X_UnmapWindow, w); }

int XReparentWindow(Display *dpy, Window w, Window parent, int x, int y)
{
	uint8_t *p = reserve_tx(dpy, 16);
	if (!p)
		return -1;
	p[0] = X_ReparentWindow;
	wr16(p + 2, 4);
	wr32(p + 4, w);
	wr32(p + 8, parent);
	wr16(p + 12, (uint16_t)(int16_t)x);
	wr16(p + 14, (uint16_t)(int16_t)y);
	return 0;
}

int XConfigureWindow(Display *dpy, Window w, unsigned int value_mask,
    XWindowChanges *values)
{
	uint32_t vals[8];
	int n = 0;
	uint8_t *p;
	size_t bytes;

	if (!dpy || !values)
		return -1;
	if (value_mask & CWX)           vals[n++] = (uint32_t)(int32_t)values->x;
	if (value_mask & CWY)           vals[n++] = (uint32_t)(int32_t)values->y;
	if (value_mask & CWWidth)       vals[n++] = (uint32_t)values->width;
	if (value_mask & CWHeight)      vals[n++] = (uint32_t)values->height;
	if (value_mask & CWBorderWidth) vals[n++] = (uint32_t)values->border_width;
	if (value_mask & CWSibling)     vals[n++] = (uint32_t)values->sibling;
	if (value_mask & CWStackMode)   vals[n++] = (uint32_t)values->stack_mode;

	bytes = 12u + (size_t)n * 4u;
	p = reserve_tx(dpy, bytes);
	if (!p)
		return -1;
	p[0] = X_ConfigureWindow;
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr32(p + 4, w);
	wr16(p + 8, (uint16_t)value_mask);
	if (n > 0)
		memcpy(p + 12, vals, (size_t)n * 4u);
	return 0;
}

int XMoveWindow(Display *dpy, Window w, int x, int y)
{
	XWindowChanges ch;
	memset(&ch, 0, sizeof(ch));
	ch.x = x;
	ch.y = y;
	return XConfigureWindow(dpy, w, CWX | CWY, &ch);
}

int XResizeWindow(Display *dpy, Window w, unsigned int width, unsigned int height)
{
	XWindowChanges ch;
	memset(&ch, 0, sizeof(ch));
	ch.width = (int)width;
	ch.height = (int)height;
	return XConfigureWindow(dpy, w, CWWidth | CWHeight, &ch);
}

int XMoveResizeWindow(Display *dpy, Window w, int x, int y,
    unsigned int width, unsigned int height)
{
	XWindowChanges ch;
	memset(&ch, 0, sizeof(ch));
	ch.x = x;
	ch.y = y;
	ch.width = (int)width;
	ch.height = (int)height;
	return XConfigureWindow(dpy, w, CWX | CWY | CWWidth | CWHeight, &ch);
}

int XRaiseWindow(Display *dpy, Window w)
{
	XWindowChanges ch;
	memset(&ch, 0, sizeof(ch));
	ch.stack_mode = Above;
	return XConfigureWindow(dpy, w, CWStackMode, &ch);
}

int XLowerWindow(Display *dpy, Window w)
{
	XWindowChanges ch;
	memset(&ch, 0, sizeof(ch));
	ch.stack_mode = Below;
	return XConfigureWindow(dpy, w, CWStackMode, &ch);
}

int XChangeWindowAttributes(Display *dpy, Window w, unsigned long valuemask,
    XSetWindowAttributes *attributes)
{
	uint32_t vals[8];
	int n = 0;
	uint8_t *p;
	size_t bytes;

	if (!dpy || !attributes)
		return -1;
	if (valuemask & CWBackPixmap)      vals[n++] = (uint32_t)attributes->background_pixmap;
	if (valuemask & CWBackPixel)       vals[n++] = (uint32_t)attributes->background_pixel;
	if (valuemask & CWBorderPixmap)    vals[n++] = (uint32_t)attributes->border_pixmap;
	if (valuemask & CWBorderPixel)     vals[n++] = (uint32_t)attributes->border_pixel;
	if (valuemask & CWOverrideRedirect) vals[n++] = attributes->override_redirect ? 1u : 0u;
	if (valuemask & CWEventMask)       vals[n++] = (uint32_t)attributes->event_mask;

	bytes = 12u + (size_t)n * 4u;
	p = reserve_tx(dpy, bytes);
	if (!p)
		return -1;
	p[0] = X_ChangeWindowAttributes;
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr32(p + 4, w);
	wr32(p + 8, (uint32_t)valuemask);
	if (n > 0)
		memcpy(p + 12, vals, (size_t)n * 4u);
	return 0;
}

int XSetWindowBackground(Display *dpy, Window w, unsigned long pixel)
{
	XSetWindowAttributes swa;
	memset(&swa, 0, sizeof(swa));
	swa.background_pixel = pixel;
	return XChangeWindowAttributes(dpy, w, CWBackPixel, &swa);
}

int XSetWindowBorder(Display *dpy, Window w, unsigned long pixel)
{
	XSetWindowAttributes swa;
	memset(&swa, 0, sizeof(swa));
	swa.border_pixel = pixel;
	return XChangeWindowAttributes(dpy, w, CWBorderPixel, &swa);
}

int XSelectInput(Display *dpy, Window w, long event_mask)
{
	XSetWindowAttributes swa;
	memset(&swa, 0, sizeof(swa));
	swa.event_mask = event_mask;
	return XChangeWindowAttributes(dpy, w, CWEventMask, &swa);
}

int XClearArea(Display *dpy, Window w, int x, int y,
    unsigned int width, unsigned int height, Bool exposures)
{
	uint8_t *p = reserve_tx(dpy, 16);
	if (!p)
		return -1;
	p[0] = X_ClearArea;
	p[1] = exposures ? 1 : 0;
	wr16(p + 2, 4);
	wr32(p + 4, w);
	wr16(p + 8, (uint16_t)(int16_t)x);
	wr16(p + 10, (uint16_t)(int16_t)y);
	wr16(p + 12, (uint16_t)width);
	wr16(p + 14, (uint16_t)height);
	return 0;
}

int XClearWindow(Display *dpy, Window w)
{
	return XClearArea(dpy, w, 0, 0, 0, 0, False);
}

Status XGetGeometry(Display *dpy, Drawable d, Window *root_return,
    int *x_return, int *y_return, unsigned int *width_return,
    unsigned int *height_return, unsigned int *border_width_return,
    unsigned int *depth_return)
{
	uint8_t *p = reserve_tx(dpy, 8);
	xGenericReply rep;
	if (!p)
		return 0;
	p[0] = X_GetGeometry;
	wr16(p + 2, 2);
	wr32(p + 4, d);
	if (wait_reply(dpy, dpy->seq, &rep, NULL, NULL) != 0)
		return 0;
	{
		const uint8_t *rb = (const uint8_t *)&rep;
		if (depth_return) *depth_return = rb[1];
		if (root_return) *root_return = rd32(rb + 8);
		if (x_return) *x_return = (int16_t)rd16(rb + 12);
		if (y_return) *y_return = (int16_t)rd16(rb + 14);
		if (width_return) *width_return = rd16(rb + 16);
		if (height_return) *height_return = rd16(rb + 18);
		if (border_width_return) *border_width_return = rd16(rb + 20);
	}
	return 1;
}

Status XGetWindowAttributes(Display *dpy, Window w, XWindowAttributes *attrs)
{
	uint8_t *p;
	xGenericReply rep;
	uint8_t *extra = NULL;
	size_t extra_len = 0;
	unsigned int rw, rh, rbw, rd;
	int rx, ry;
	Window rr;

	if (!dpy || !attrs)
		return 0;
	memset(attrs, 0, sizeof(*attrs));
	if (!XGetGeometry(dpy, w, &rr, &rx, &ry, &rw, &rh, &rbw, &rd))
		return 0;
	p = reserve_tx(dpy, 8);
	if (!p)
		return 0;
	p[0] = X_GetWindowAttributes;
	wr16(p + 2, 2);
	wr32(p + 4, w);
	if (wait_reply(dpy, dpy->seq, &rep, &extra, &extra_len) != 0)
		return 0;
	{
		const uint8_t *rb = (const uint8_t *)&rep;
		attrs->x = rx;
		attrs->y = ry;
		attrs->width = (int)rw;
		attrs->height = (int)rh;
		attrs->border_width = (int)rbw;
		attrs->depth = (int)rd;
		attrs->root = rr;
		attrs->visual = dpy->screen.root_visual;
		attrs->c_class = InputOutput;
		attrs->colormap = dpy->screen.cmap;
		attrs->map_state = rb[26];
		attrs->override_redirect = rb[27];
		if (extra && extra_len >= 8u) {
			attrs->all_event_masks = (long)rd32(extra + 0);
			attrs->your_event_mask = (long)rd32(extra + 4);
		} else {
			attrs->all_event_masks = (long)rd32(rb + 20);
			attrs->your_event_mask = (long)rd32(rb + 28);
		}
	}
	free(extra);
	return 1;
}

Status XQueryTree(Display *dpy, Window w, Window *root_return,
    Window *parent_return, Window **children_return, unsigned int *nchildren_return)
{
	uint8_t *p = reserve_tx(dpy, 8);
	xGenericReply rep;
	uint8_t *extra = NULL;
	size_t extra_len = 0;

	if (!p)
		return 0;
	p[0] = X_QueryTree;
	wr16(p + 2, 2);
	wr32(p + 4, w);
	if (wait_reply(dpy, dpy->seq, &rep, &extra, &extra_len) != 0)
		return 0;
	{
		const uint8_t *rb = (const uint8_t *)&rep;
		uint16_t nc = rd16(rb + 16);
		if (root_return) *root_return = rd32(rb + 8);
		if (parent_return) *parent_return = rd32(rb + 12);
		if (nchildren_return) *nchildren_return = nc;
		if (children_return) {
			if (nc > 0 && extra && extra_len >= (size_t)nc * 4u) {
				*children_return = (Window *)extra;
				extra = NULL;
			} else {
				*children_return = NULL;
			}
		}
	}
	free(extra);
	return 1;
}

int XFree(void *data)
{
	free(data);
	return 0;
}

GC XCreateGC(Display *dpy, Drawable d, unsigned long valuemask, XGCValues *values)
{
	XID gcid;
	uint32_t vals[8];
	int n = 0;
	uint8_t *p;
	size_t bytes;

	if (!dpy)
		return None;
	gcid = alloc_xid(dpy);
	if (dpy->ngcs < 64) {
		LocalGC *lg = &dpy->gcs[dpy->ngcs++];
		lg->id = gcid;
		lg->func = (values && (valuemask & GCFunction)) ? values->function : GXcopy;
		lg->fg = (values && (valuemask & GCForeground)) ? (uint32_t)values->foreground : (uint32_t)dpy->screen.white_pixel;
		lg->bg = (values && (valuemask & GCBackground)) ? (uint32_t)values->background : (uint32_t)dpy->screen.black_pixel;
		lg->lw = (values && (valuemask & GCLineWidth)) ? values->line_width : 0;
		lg->font = (values && (valuemask & GCFont)) ? values->font : 1;
		lg->subwindow_mode = (values && (valuemask & GCSubwindowMode)) ? values->subwindow_mode : ClipByChildren;
	}
	if (values) {
		if (valuemask & GCFunction)      vals[n++] = (uint32_t)values->function;
		if (valuemask & GCForeground)    vals[n++] = (uint32_t)values->foreground;
		if (valuemask & GCBackground)    vals[n++] = (uint32_t)values->background;
		if (valuemask & GCLineWidth)     vals[n++] = (uint32_t)values->line_width;
		if (valuemask & GCFont)          vals[n++] = (uint32_t)values->font;
		if (valuemask & GCSubwindowMode) vals[n++] = (uint32_t)values->subwindow_mode;
	}
	bytes = 16u + (size_t)n * 4u;
	p = reserve_tx(dpy, bytes);
	if (!p)
		return None;
	p[0] = X_CreateGC;
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr32(p + 4, gcid);
	wr32(p + 8, d ? d : dpy->screen.root);
	wr32(p + 12, (uint32_t)valuemask);
	if (n > 0)
		memcpy(p + 16, vals, (size_t)n * 4u);
	return gcid;
}

int XFreeGC(Display *dpy, GC gc) { return send_simple_win_req(dpy, X_FreeGC, gc); }

int XChangeGC(Display *dpy, GC gc, unsigned long valuemask, XGCValues *values)
{
	uint32_t vals[8];
	int n = 0;
	uint8_t *p;
	size_t bytes;
	LocalGC *lg = dpy ? find_local_gc(dpy, gc) : NULL;

	if (!dpy || !values)
		return -1;
	if (values) {
		if (valuemask & GCFunction) {
			vals[n++] = (uint32_t)values->function;
			if (lg) lg->func = values->function;
		}
		if (valuemask & GCForeground) {
			vals[n++] = (uint32_t)values->foreground;
			if (lg) lg->fg = (uint32_t)values->foreground;
		}
		if (valuemask & GCBackground) {
			vals[n++] = (uint32_t)values->background;
			if (lg) lg->bg = (uint32_t)values->background;
		}
		if (valuemask & GCLineWidth) {
			vals[n++] = (uint32_t)values->line_width;
			if (lg) lg->lw = values->line_width;
		}
		if (valuemask & GCFont) {
			vals[n++] = (uint32_t)values->font;
			if (lg) lg->font = values->font;
		}
		if (valuemask & GCSubwindowMode) {
			vals[n++] = (uint32_t)values->subwindow_mode;
			if (lg) lg->subwindow_mode = values->subwindow_mode;
		}
	}
	bytes = 12u + (size_t)n * 4u;
	p = reserve_tx(dpy, bytes);
	if (!p)
		return -1;
	p[0] = X_ChangeGC;
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr32(p + 4, gc);
	wr32(p + 8, (uint32_t)valuemask);
	if (n > 0)
		memcpy(p + 12, vals, (size_t)n * 4u);
	return 0;
}

int XSetForeground(Display *dpy, GC gc, unsigned long fg)
{
	XGCValues v; v.foreground = fg;
	return XChangeGC(dpy, gc, GCForeground, &v);
}

int XSetBackground(Display *dpy, GC gc, unsigned long bg)
{
	XGCValues v; v.background = bg;
	return XChangeGC(dpy, gc, GCBackground, &v);
}

int XSetFunction(Display *dpy, GC gc, int func)
{
	XGCValues v; v.function = func;
	return XChangeGC(dpy, gc, GCFunction, &v);
}

int XSetLineAttributes(Display *dpy, GC gc, unsigned int lw, int ls, int cs, int js)
{
	XGCValues v;
	(void)ls; (void)cs; (void)js;
	v.line_width = (int)lw;
	return XChangeGC(dpy, gc, GCLineWidth, &v);
}

int XSetFont(Display *dpy, GC gc, Font font)
{
	XGCValues v; v.font = font;
	return XChangeGC(dpy, gc, GCFont, &v);
}

int XSetSubwindowMode(Display *dpy, GC gc, int mode)
{
	XGCValues v; v.subwindow_mode = mode;
	return XChangeGC(dpy, gc, GCSubwindowMode, &v);
}

Pixmap XCreatePixmap(Display *dpy, Drawable d, unsigned int width, unsigned int height, unsigned int depth)
{
	Pixmap pid = dpy ? alloc_xid(dpy) : None;
	uint8_t *p = reserve_tx(dpy, 16);
	if (!p)
		return None;
	p[0] = X_CreatePixmap;
	p[1] = (uint8_t)depth;
	wr16(p + 2, 4);
	wr32(p + 4, pid);
	wr32(p + 8, d ? d : dpy->screen.root);
	wr16(p + 12, (uint16_t)width);
	wr16(p + 14, (uint16_t)height);
	return pid;
}

int XFreePixmap(Display *dpy, Pixmap pixmap) { return send_simple_win_req(dpy, X_FreePixmap, pixmap); }

int XDrawPoint(Display *dpy, Drawable d, GC gc, int x, int y)
{
	uint8_t *p = reserve_tx(dpy, 16);
	if (!p)
		return -1;
	p[0] = X_PolyPoint;
	p[1] = CoordModeOrigin;
	wr16(p + 2, 4);
	wr32(p + 4, d);
	wr32(p + 8, gc);
	wr16(p + 12, (uint16_t)(int16_t)x);
	wr16(p + 14, (uint16_t)(int16_t)y);
	return 0;
}

int XDrawLine(Display *dpy, Drawable d, GC gc, int x1, int y1, int x2, int y2)
{
	uint8_t *p = reserve_tx(dpy, 20);
	if (!p)
		return -1;
	p[0] = X_PolyLine;
	p[1] = CoordModeOrigin;
	wr16(p + 2, 5);
	wr32(p + 4, d);
	wr32(p + 8, gc);
	wr16(p + 12, (uint16_t)(int16_t)x1);
	wr16(p + 14, (uint16_t)(int16_t)y1);
	wr16(p + 16, (uint16_t)(int16_t)x2);
	wr16(p + 18, (uint16_t)(int16_t)y2);
	return 0;
}

int XDrawLines(Display *dpy, Drawable d, GC gc, XPoint *points, int npoints, int mode)
{
	size_t bytes;
	uint8_t *p;
	int i;
	if (!dpy || !points || npoints <= 0)
		return 0;
	bytes = 12u + (size_t)npoints * 4u;
	p = reserve_tx(dpy, bytes);
	if (!p)
		return -1;
	p[0] = X_PolyLine;
	p[1] = (uint8_t)mode;
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr32(p + 4, d);
	wr32(p + 8, gc);
	for (i = 0; i < npoints; i++) {
		wr16(p + 12 + i * 4, (uint16_t)points[i].x);
		wr16(p + 14 + i * 4, (uint16_t)points[i].y);
	}
	return 0;
}

int XDrawSegments(Display *dpy, Drawable d, GC gc, XSegment *segments, int nsegments)
{
	size_t bytes;
	uint8_t *p;
	int i;
	if (!dpy || !segments || nsegments <= 0)
		return 0;
	bytes = 12u + (size_t)nsegments * 8u;
	p = reserve_tx(dpy, bytes);
	if (!p)
		return -1;
	p[0] = X_PolySegment;
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr32(p + 4, d);
	wr32(p + 8, gc);
	for (i = 0; i < nsegments; i++) {
		wr16(p + 12 + i * 8, (uint16_t)segments[i].x1);
		wr16(p + 14 + i * 8, (uint16_t)segments[i].y1);
		wr16(p + 16 + i * 8, (uint16_t)segments[i].x2);
		wr16(p + 18 + i * 8, (uint16_t)segments[i].y2);
	}
	return 0;
}

static int send_rects(Display *dpy, uint8_t op, Drawable d, GC gc, XRectangle *rects, int nrects)
{
	size_t bytes;
	uint8_t *p;
	int i;
	if (!dpy || !rects || nrects <= 0)
		return 0;
	bytes = 12u + (size_t)nrects * 8u;
	p = reserve_tx(dpy, bytes);
	if (!p)
		return -1;
	p[0] = op;
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr32(p + 4, d);
	wr32(p + 8, gc);
	for (i = 0; i < nrects; i++) {
		wr16(p + 12 + i * 8, (uint16_t)rects[i].x);
		wr16(p + 14 + i * 8, (uint16_t)rects[i].y);
		wr16(p + 16 + i * 8, rects[i].width);
		wr16(p + 18 + i * 8, rects[i].height);
	}
	return 0;
}

int XDrawRectangle(Display *dpy, Drawable d, GC gc, int x, int y,
    unsigned int width, unsigned int height)
{
	XRectangle r;
	r.x = (short)x; r.y = (short)y; r.width = (unsigned short)width; r.height = (unsigned short)height;
	return send_rects(dpy, X_PolyRectangle, d, gc, &r, 1);
}

int XFillRectangle(Display *dpy, Drawable d, GC gc, int x, int y,
    unsigned int width, unsigned int height)
{
	XRectangle r;
	r.x = (short)x; r.y = (short)y; r.width = (unsigned short)width; r.height = (unsigned short)height;
	return send_rects(dpy, X_PolyFillRectangle, d, gc, &r, 1);
}

int XFillRectangles(Display *dpy, Drawable d, GC gc, XRectangle *rects, int nrects)
{
	return send_rects(dpy, X_PolyFillRectangle, d, gc, rects, nrects);
}

static int send_arc(Display *dpy, uint8_t op, Drawable d, GC gc, int x, int y,
    unsigned int width, unsigned int height, int angle1, int angle2)
{
	uint8_t *p = reserve_tx(dpy, 24);
	if (!p)
		return -1;
	p[0] = op;
	wr16(p + 2, 6);
	wr32(p + 4, d);
	wr32(p + 8, gc);
	wr16(p + 12, (uint16_t)(int16_t)x);
	wr16(p + 14, (uint16_t)(int16_t)y);
	wr16(p + 16, (uint16_t)width);
	wr16(p + 18, (uint16_t)height);
	wr16(p + 20, (uint16_t)(int16_t)angle1);
	wr16(p + 22, (uint16_t)(int16_t)angle2);
	return 0;
}

int XDrawArc(Display *dpy, Drawable d, GC gc, int x, int y,
    unsigned int width, unsigned int height, int angle1, int angle2)
{
	return send_arc(dpy, X_PolyArc, d, gc, x, y, width, height, angle1, angle2);
}

int XFillArc(Display *dpy, Drawable d, GC gc, int x, int y,
    unsigned int width, unsigned int height, int angle1, int angle2)
{
	return send_arc(dpy, X_PolyFillArc, d, gc, x, y, width, height, angle1, angle2);
}

int XFillPolygon(Display *dpy, Drawable d, GC gc, XPoint *points, int npoints, int shape, int mode)
{
	size_t bytes;
	uint8_t *p;
	int i;
	if (!dpy || !points || npoints <= 0)
		return 0;
	bytes = 16u + (size_t)npoints * 4u;
	p = reserve_tx(dpy, bytes);
	if (!p)
		return -1;
	p[0] = X_FillPoly;
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr32(p + 4, d);
	wr32(p + 8, gc);
	p[12] = (uint8_t)shape;
	p[13] = (uint8_t)mode;
	for (i = 0; i < npoints; i++) {
		wr16(p + 16 + i * 4, (uint16_t)points[i].x);
		wr16(p + 18 + i * 4, (uint16_t)points[i].y);
	}
	return 0;
}

int XCopyArea(Display *dpy, Drawable src, Drawable dest, GC gc,
    int src_x, int src_y, unsigned int width, unsigned int height,
    int dest_x, int dest_y)
{
	uint8_t *p = reserve_tx(dpy, 28);
	if (!p)
		return -1;
	p[0] = X_CopyArea;
	wr16(p + 2, 7);
	wr32(p + 4, src);
	wr32(p + 8, dest);
	wr32(p + 12, gc);
	wr16(p + 16, (uint16_t)(int16_t)src_x);
	wr16(p + 18, (uint16_t)(int16_t)src_y);
	wr16(p + 20, (uint16_t)(int16_t)dest_x);
	wr16(p + 22, (uint16_t)(int16_t)dest_y);
	wr16(p + 24, (uint16_t)width);
	wr16(p + 26, (uint16_t)height);
	return 0;
}

XImage *XCreateImage(Display *dpy, Visual *visual, unsigned int depth, int format,
    int offset, char *data, unsigned int width, unsigned int height,
    int bitmap_pad, int bytes_per_line)
{
	XImage *img = (XImage *)calloc(1, sizeof(XImage));
	int bpp = (depth <= 8) ? 8 : (depth <= 16 ? 16 : 32);
	if (!img)
		return NULL;
	(void)dpy;
	img->width = (int)width;
	img->height = (int)height;
	img->xoffset = offset;
	img->format = format;
	img->data = data;
	img->byte_order = LSBFirst;
	img->bitmap_unit = 32;
	img->bitmap_bit_order = LSBFirst;
	img->bitmap_pad = bitmap_pad ? bitmap_pad : 32;
	img->depth = (int)depth;
	img->bits_per_pixel = (format == XYBitmap) ? 1 : bpp;
	img->bytes_per_line = bytes_per_line ? bytes_per_line :
	    (int)((format == XYBitmap) ? ((width + 7u) / 8u) : (width * (unsigned)(bpp / 8)));
	if (visual) {
		img->red_mask = visual->red_mask;
		img->green_mask = visual->green_mask;
		img->blue_mask = visual->blue_mask;
	}
	return img;
}

int XPutImage(Display *dpy, Drawable d, GC gc, XImage *image,
    int src_x, int src_y, int dest_x, int dest_y,
    unsigned int width, unsigned int height)
{
	size_t bpp_bytes, row_bytes, raw_bytes, pkt_bytes;
	uint8_t *p;
	unsigned int row;

	if (!dpy || !image || !image->data || width == 0 || height == 0)
		return 0;
	bpp_bytes = (image->bits_per_pixel <= 8) ? 1u :
	    ((image->bits_per_pixel <= 16) ? 2u : 4u);
	row_bytes = (size_t)width * bpp_bytes;
	raw_bytes = row_bytes * height;
	pkt_bytes = 24u + PAD4(raw_bytes);
	p = reserve_tx(dpy, pkt_bytes);
	if (!p)
		return -1;
	p[0] = X_PutImage;
	p[1] = (uint8_t)image->format;
	wr16(p + 2, (uint16_t)(pkt_bytes / 4u));
	wr32(p + 4, d);
	wr32(p + 8, gc);
	wr16(p + 12, (uint16_t)width);
	wr16(p + 14, (uint16_t)height);
	wr16(p + 16, (uint16_t)(int16_t)dest_x);
	wr16(p + 18, (uint16_t)(int16_t)dest_y);
	p[20] = 0;
	p[21] = (uint8_t)image->depth;
	for (row = 0; row < height; row++) {
		const uint8_t *srow = (const uint8_t *)image->data +
		    (size_t)(src_y + (int)row) * (size_t)image->bytes_per_line +
		    (size_t)src_x * bpp_bytes;
		memcpy(p + 24 + (size_t)row * row_bytes, srow, row_bytes);
	}
	return 0;
}

XImage *XGetImage(Display *dpy, Drawable d, int x, int y,
    unsigned int width, unsigned int height, unsigned long plane_mask, int format)
{
	uint8_t *p = reserve_tx(dpy, 20);
	xGenericReply rep;
	uint8_t *extra = NULL;
	size_t extra_len = 0;
	XImage *img;

	if (!p)
		return NULL;
	p[0] = X_GetImage;
	p[1] = (uint8_t)format;
	wr16(p + 2, 5);
	wr32(p + 4, d);
	wr16(p + 8, (uint16_t)(int16_t)x);
	wr16(p + 10, (uint16_t)(int16_t)y);
	wr16(p + 12, (uint16_t)width);
	wr16(p + 14, (uint16_t)height);
	wr32(p + 16, (uint32_t)plane_mask);
	if (wait_reply(dpy, dpy->seq, &rep, &extra, &extra_len) != 0)
		return NULL;

	img = XCreateImage(dpy, dpy->screen.root_visual, rep.data ? rep.data : (unsigned)dpy->screen.root_depth,
	    format, 0, (char *)extra, width, height, 32, 0);
	if (!img) {
		free(extra);
		return NULL;
	}
	return img;
}

unsigned long XGetPixel(XImage *ximage, int x, int y)
{
	const uint8_t *p;
	if (!ximage || !ximage->data || x < 0 || y < 0 || x >= ximage->width || y >= ximage->height)
		return 0;
	if (ximage->bits_per_pixel <= 8) {
		p = (const uint8_t *)ximage->data + (size_t)y * (size_t)ximage->bytes_per_line + (size_t)x;
		return *p;
	} else if (ximage->bits_per_pixel <= 16) {
		uint16_t v;
		p = (const uint8_t *)ximage->data + (size_t)y * (size_t)ximage->bytes_per_line + (size_t)x * 2u;
		memcpy(&v, p, 2);
		return v;
	} else {
		uint32_t v;
		p = (const uint8_t *)ximage->data + (size_t)y * (size_t)ximage->bytes_per_line + (size_t)x * 4u;
		memcpy(&v, p, 4);
		return v;
	}
}

int XPutPixel(XImage *ximage, int x, int y, unsigned long pixel)
{
	uint8_t *p;
	if (!ximage || !ximage->data || x < 0 || y < 0 || x >= ximage->width || y >= ximage->height)
		return 0;
	if (ximage->bits_per_pixel <= 8) {
		p = (uint8_t *)ximage->data + (size_t)y * (size_t)ximage->bytes_per_line + (size_t)x;
		*p = (uint8_t)pixel;
	} else if (ximage->bits_per_pixel <= 16) {
		uint16_t v = (uint16_t)pixel;
		p = (uint8_t *)ximage->data + (size_t)y * (size_t)ximage->bytes_per_line + (size_t)x * 2u;
		memcpy(p, &v, 2);
	} else {
		uint32_t v = (uint32_t)pixel;
		p = (uint8_t *)ximage->data + (size_t)y * (size_t)ximage->bytes_per_line + (size_t)x * 4u;
		memcpy(p, &v, 4);
	}
	return 1;
}

int XDestroyImage(XImage *ximage)
{
	if (!ximage)
		return 0;
	free(ximage->data);
	free(ximage);
	return 1;
}

Font XLoadFont(Display *dpy, const char *name)
{
	size_t n = name ? strlen(name) : 0;
	Font fid = dpy ? alloc_xid(dpy) : 1;
	size_t bytes = 12u + PAD4(n);
	uint8_t *p = reserve_tx(dpy, bytes);
	if (!p)
		return 1;
	p[0] = X_OpenFont;
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr32(p + 4, fid);
	wr16(p + 8, (uint16_t)n);
	if (n > 0)
		memcpy(p + 12, name, n);
	return fid;
}

int XUnloadFont(Display *dpy, Font font)
{
	return send_simple_win_req(dpy, X_CloseFont, font);
}

XFontStruct *XLoadQueryFont(Display *dpy, const char *name)
{
	XFontStruct *fs = (XFontStruct *)calloc(1, sizeof(XFontStruct));
	uint8_t *p;
	xGenericReply rep;
	uint8_t *extra = NULL;
	size_t extra_len = 0;

	if (!fs)
		return NULL;
	fs->fid = XLoadFont(dpy, name ? name : "fixed");
	fs->min_char_or_byte2 = 0x20;
	fs->max_char_or_byte2 = 0x7e;
	fs->default_char = ' ';
	fs->ascent = FONT_ASCENT;
	fs->descent = FONT_DESCENT;
	fs->min_bounds.width = FONT_W;
	fs->max_bounds.width = FONT_W;
	fs->max_bounds.ascent = FONT_ASCENT;
	fs->max_bounds.descent = FONT_DESCENT;

	if (dpy && (p = reserve_tx(dpy, 8)) != NULL) {
		p[0] = X_QueryFont;
		wr16(p + 2, 2);
		wr32(p + 4, fs->fid);
		if (wait_reply(dpy, dpy->seq, &rep, &extra, &extra_len) == 0) {
			const uint8_t *rb = (const uint8_t *)&rep;
			fs->min_bounds.lbearing = (short)(int16_t)rd16(rb + 8);
			fs->min_bounds.rbearing = (short)(int16_t)rd16(rb + 10);
			fs->min_bounds.width    = (short)(int16_t)rd16(rb + 12);
			fs->min_bounds.ascent   = (short)(int16_t)rd16(rb + 14);
			fs->min_bounds.descent  = (short)(int16_t)rd16(rb + 16);
			fs->max_bounds.lbearing = (short)(int16_t)rd16(rb + 24);
			fs->max_bounds.rbearing = (short)(int16_t)rd16(rb + 26);
			fs->max_bounds.width    = (short)(int16_t)rd16(rb + 28);
			fs->max_bounds.ascent   = (short)(int16_t)rd16(rb + 30);
			if (extra && extra_len >= 28u) {
				fs->max_bounds.descent = (short)(int16_t)rd16(extra + 0);
				fs->min_char_or_byte2 = rd16(extra + 8);
				fs->max_char_or_byte2 = rd16(extra + 10);
				fs->default_char      = rd16(extra + 12);
				fs->ascent            = (int)(int16_t)rd16(extra + 20);
				fs->descent           = (int)(int16_t)rd16(extra + 22);
			}
			if (fs->max_bounds.width <= 0) fs->max_bounds.width = FONT_W;
			if (fs->ascent <= 0) fs->ascent = FONT_ASCENT;
			if (fs->descent <= 0) fs->descent = FONT_DESCENT;
		}
		free(extra);
	}
	return fs;
}

int XFreeFont(Display *dpy, XFontStruct *font_struct)
{
	if (!font_struct)
		return 0;
	XUnloadFont(dpy, font_struct->fid);
	free(font_struct);
	return 0;
}

int XTextWidth(XFontStruct *font_struct, const char *string, int count)
{
	int w = (font_struct && font_struct->max_bounds.width > 0) ?
	    font_struct->max_bounds.width : FONT_W;
	(void)string;
	return (count > 0) ? (count * w) : 0;
}

static int send_text8(Display *dpy, uint8_t op, Drawable d, GC gc, int x, int y,
    const char *string, int length)
{
	size_t off = 0;
	if (!dpy || !string || length <= 0)
		return 0;
	while (off < (size_t)length) {
		size_t chunk = (size_t)length - off;
		size_t bytes;
		uint8_t *p;
		if (chunk > 255u)
			chunk = 255u;
		bytes = 16u + PAD4(chunk);
		p = reserve_tx(dpy, bytes);
		if (!p)
			return -1;
		p[0] = op;
		p[1] = (uint8_t)chunk;
		wr16(p + 2, (uint16_t)(bytes / 4u));
		wr32(p + 4, d);
		wr32(p + 8, gc);
		wr16(p + 12, (uint16_t)(int16_t)(x + (int)off * FONT_W));
		wr16(p + 14, (uint16_t)(int16_t)y);
		memcpy(p + 16, string + off, chunk);
		off += chunk;
	}
	return 0;
}

int XDrawString(Display *dpy, Drawable d, GC gc, int x, int y, const char *string, int length)
{
	return send_text8(dpy, X_ImageText8 | 0x00u, d, gc, x, y, string, length);
}

int XDrawImageString(Display *dpy, Drawable d, GC gc, int x, int y, const char *string, int length)
{
	return send_text8(dpy, X_ImageText8, d, gc, x, y, string, length);
}

Atom XInternAtom(Display *dpy, const char *atom_name, Bool only_if_exists)
{
	size_t n = atom_name ? strlen(atom_name) : 0;
	size_t bytes = 8u + PAD4(n);
	uint8_t *p = reserve_tx(dpy, bytes);
	xGenericReply rep;
	if (!p)
		return None;
	p[0] = X_InternAtom;
	p[1] = only_if_exists ? 1 : 0;
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr16(p + 4, (uint16_t)n);
	if (n > 0)
		memcpy(p + 8, atom_name, n);
	if (wait_reply(dpy, dpy->seq, &rep, NULL, NULL) != 0)
		return None;
	return rd32((const uint8_t *)&rep + 8);
}

char *XGetAtomName(Display *dpy, Atom atom)
{
	uint8_t *p = reserve_tx(dpy, 8);
	xGenericReply rep;
	uint8_t *extra = NULL;
	size_t extra_len = 0;
	char *out;
	uint16_t nlen;

	if (!p)
		return NULL;
	p[0] = X_GetAtomName;
	wr16(p + 2, 2);
	wr32(p + 4, atom);
	if (wait_reply(dpy, dpy->seq, &rep, &extra, &extra_len) != 0)
		return NULL;
	nlen = rd16((const uint8_t *)&rep + 8);
	out = (char *)malloc((size_t)nlen + 1u);
	if (out) {
		if (nlen > 0 && extra && extra_len >= nlen)
			memcpy(out, extra, nlen);
		out[nlen] = '\0';
	}
	free(extra);
	return out;
}

int XChangeProperty(Display *dpy, Window w, Atom property, Atom type,
    int format, int mode, const unsigned char *data, int nelements)
{
	size_t unit = (format == 32) ? 4u : ((format == 16) ? 2u : 1u);
	size_t raw = (nelements > 0) ? ((size_t)nelements * unit) : 0u;
	size_t bytes = 24u + PAD4(raw);
	uint8_t *p = reserve_tx(dpy, bytes);
	if (!p)
		return -1;
	p[0] = X_ChangeProperty;
	p[1] = (uint8_t)mode;
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr32(p + 4, w);
	wr32(p + 8, property);
	wr32(p + 12, type);
	p[16] = (uint8_t)format;
	wr32(p + 20, (uint32_t)nelements);
	if (raw > 0 && data)
		memcpy(p + 24, data, raw);
	return 0;
}

int XDeleteProperty(Display *dpy, Window w, Atom property)
{
	uint8_t *p = reserve_tx(dpy, 12);
	if (!p)
		return -1;
	p[0] = X_DeleteProperty;
	wr16(p + 2, 3);
	wr32(p + 4, w);
	wr32(p + 8, property);
	return 0;
}

int XGetWindowProperty(Display *dpy, Window w, Atom property, long long_offset,
    long long_length, Bool delete_prop, Atom req_type, Atom *actual_type_return,
    int *actual_format_return, unsigned long *nitems_return,
    unsigned long *bytes_after_return, unsigned char **prop_return)
{
	uint8_t *p = reserve_tx(dpy, 24);
	xGenericReply rep;
	uint8_t *extra = NULL;
	size_t extra_len = 0;

	if (!p)
		return BadRequest;
	p[0] = X_GetProperty;
	p[1] = delete_prop ? 1 : 0;
	wr16(p + 2, 6);
	wr32(p + 4, w);
	wr32(p + 8, property);
	wr32(p + 12, req_type);
	wr32(p + 16, (uint32_t)long_offset);
	wr32(p + 20, (uint32_t)long_length);
	if (wait_reply(dpy, dpy->seq, &rep, &extra, &extra_len) != 0)
		return BadWindow;
	{
		const uint8_t *rb = (const uint8_t *)&rep;
		uint32_t nitems = rd32(rb + 16);
		int fmt = rb[1];
		size_t unit = (fmt == 32) ? 4u : ((fmt == 16) ? 2u : 1u);
		size_t raw = (size_t)nitems * unit;
		unsigned char *out = (unsigned char *)malloc(raw + 1u);
		if (out) {
			if (raw > 0 && extra && extra_len >= raw)
				memcpy(out, extra, raw);
			out[raw] = '\0';
		}
		if (actual_format_return) *actual_format_return = fmt;
		if (actual_type_return) *actual_type_return = rd32(rb + 8);
		if (bytes_after_return) *bytes_after_return = rd32(rb + 12);
		if (nitems_return) *nitems_return = nitems;
		if (prop_return)
			*prop_return = out;
		else
			free(out);
	}
	free(extra);
	return Success;
}

int XStoreName(Display *dpy, Window w, const char *window_name)
{
	const char *s = window_name ? window_name : "";
	return XChangeProperty(dpy, w, XA_WM_NAME, XA_STRING, 8, PropModeReplace,
	    (const unsigned char *)s, (int)strlen(s));
}

Status XFetchName(Display *dpy, Window w, char **window_name_return)
{
	Atom act_type = None;
	int act_fmt = 0;
	unsigned long nitems = 0, after = 0;
	unsigned char *prop = NULL;
	if (!window_name_return)
		return 0;
	*window_name_return = NULL;
	if (XGetWindowProperty(dpy, w, XA_WM_NAME, 0, 256, False, XA_STRING,
	    &act_type, &act_fmt, &nitems, &after, &prop) != Success)
		return 0;
	if (act_type == None || !prop) {
		free(prop);
		return 0;
	}
	*window_name_return = (char *)prop;
	return 1;
}

Status XSetWMProtocols(Display *dpy, Window w, Atom *protocols, int count)
{
	Atom wm_proto = XInternAtom(dpy, "WM_PROTOCOLS", False);
	if (wm_proto == None)
		return 0;
	return XChangeProperty(dpy, w, wm_proto, XA_ATOM, 32, PropModeReplace,
	    (const unsigned char *)protocols, count) == 0 ? 1 : 0;
}

Status XSendEvent(Display *dpy, Window w, Bool propagate, long event_mask, XEvent *event_send)
{
	uint8_t *p;
	xEvent wev;
	if (!dpy || !event_send)
		return 0;
	memset(&wev, 0, sizeof(wev));
	wev.type = (uint8_t)(event_send->type & 0x7Fu);
	if (event_send->type == ClientMessage) {
		wev.detail = (uint8_t)event_send->xclient.format;
		wev.u.clientMessage.window = event_send->xclient.window;
		wev.u.clientMessage.type = event_send->xclient.message_type;
		memcpy(wev.u.clientMessage.data8, event_send->xclient.data.b, 20);
	}
	p = reserve_tx(dpy, 44);
	if (!p)
		return 0;
	p[0] = X_SendEvent;
	p[1] = propagate ? 1 : 0;
	wr16(p + 2, 11);
	wr32(p + 4, w);
	wr32(p + 8, (uint32_t)event_mask);
	memcpy(p + 12, &wev, 32);
	return 1;
}

static unsigned long pack_rgb_for_display(Display *dpy, unsigned r8, unsigned g8, unsigned b8)
{
	if (dpy && dpy->screen.root_depth == 32)
		return ((r8 & 0xFFu) << 16) | ((g8 & 0xFFu) << 8) | (b8 & 0xFFu);
	return ((r8 >> 3) << 11) | ((g8 >> 2) << 5) | (b8 >> 3);
}

Status XAllocColor(Display *dpy, Colormap cmap, XColor *screen_in_out)
{
	if (!screen_in_out)
		return 0;
	if (dpy && dpy->screen.root_depth == 8) {
		uint8_t *p = reserve_tx(dpy, 16);
		xGenericReply rep;
		const uint8_t *rb = (const uint8_t *)&rep;
		if (!p)
			return 0;
		p[0] = X_AllocColor;
		p[1] = 0;
		wr16(p + 2, 4);
		wr32(p + 4, (uint32_t)(cmap ? cmap : dpy->screen.cmap));
		wr16(p + 8, screen_in_out->red);
		wr16(p + 10, screen_in_out->green);
		wr16(p + 12, screen_in_out->blue);
		wr16(p + 14, 0);
		if (wait_reply(dpy, dpy->seq, &rep, NULL, NULL) != 0)
			return 0;
		screen_in_out->red = rd16(rb + 8);
		screen_in_out->green = rd16(rb + 10);
		screen_in_out->blue = rd16(rb + 12);
		screen_in_out->pixel = rd32(rb + 16);
		return 1;
	}
	(void)cmap;
	screen_in_out->pixel = pack_rgb_for_display(dpy,
	    screen_in_out->red >> 8, screen_in_out->green >> 8, screen_in_out->blue >> 8);
	return 1;
}

static int parse_hex_color(const char *s, unsigned *r8, unsigned *g8, unsigned *b8)
{
	unsigned r, g, b;
	if (s[0] != '#')
		return 0;
	if (strlen(s) == 7 && sscanf(s + 1, "%02x%02x%02x", &r, &g, &b) == 3) {
		*r8 = r; *g8 = g; *b8 = b;
		return 1;
	}
	if (strlen(s) == 4 && sscanf(s + 1, "%1x%1x%1x", &r, &g, &b) == 3) {
		*r8 = r * 17u; *g8 = g * 17u; *b8 = b * 17u;
		return 1;
	}
	return 0;
}

Status XParseColor(Display *dpy, Colormap cmap, const char *spec, XColor *exact_def_return)
{
	static const struct { const char *name; uint8_t r, g, b; } named[] = {
		{ "black",       0x00, 0x00, 0x00 },
		{ "white",       0xff, 0xff, 0xff },
		{ "red",         0xff, 0x00, 0x00 },
		{ "green",       0x00, 0xcc, 0x00 },
		{ "blue",        0x00, 0x00, 0xff },
		{ "yellow",      0xff, 0xff, 0x00 },
		{ "cyan",        0x00, 0xff, 0xff },
		{ "magenta",     0xff, 0x00, 0xff },
		{ "gray",        0x80, 0x80, 0x80 },
		{ "grey",        0x80, 0x80, 0x80 },
		{ "lightgray",   0xc0, 0xc0, 0xc0 },
		{ "lightgrey",   0xc0, 0xc0, 0xc0 },
		{ "darkgray",    0x40, 0x40, 0x40 },
		{ "darkgrey",    0x40, 0x40, 0x40 },
		{ "slategray",   0x38, 0x52, 0x68 },
		{ "slategrey",   0x38, 0x52, 0x68 },
		{ "darkslategray", 0x20, 0x38, 0x48 },
		{ "steelblue",   0x36, 0x64, 0x8b },
		{ "navy",        0x10, 0x28, 0x60 },
		{ "midnightblue",0x19, 0x19, 0x70 },
		{ "orange",      0xff, 0xa5, 0x00 },
		{ "gold",        0xff, 0xd7, 0x00 },
	};
	unsigned r8 = 0, g8 = 0, b8 = 0;
	size_t i;

	(void)dpy;
	(void)cmap;
	if (!spec || !exact_def_return)
		return 0;
	if (!parse_hex_color(spec, &r8, &g8, &b8)) {
		int found = 0;
		for (i = 0; i < sizeof(named) / sizeof(named[0]); i++) {
			if (strcasecmp(spec, named[i].name) == 0) {
				r8 = named[i].r; g8 = named[i].g; b8 = named[i].b;
				found = 1;
				break;
			}
		}
		if (!found)
			return 0;
	}
	exact_def_return->red = (unsigned short)(r8 * 257u);
	exact_def_return->green = (unsigned short)(g8 * 257u);
	exact_def_return->blue = (unsigned short)(b8 * 257u);
	exact_def_return->pixel = pack_rgb_for_display(dpy, r8, g8, b8);
	return 1;
}

Status XAllocNamedColor(Display *dpy, Colormap cmap, const char *color_name,
    XColor *screen_def_return, XColor *exact_def_return)
{
	XColor c;
	if (dpy && dpy->screen.root_depth == 8 && color_name) {
		size_t n = strlen(color_name);
		size_t pkt = 12u + PAD4(n);
		uint8_t *p = reserve_tx(dpy, pkt);
		xGenericReply rep;
		const uint8_t *rb = (const uint8_t *)&rep;
		if (!p)
			return 0;
		p[0] = X_AllocNamedColor;
		p[1] = 0;
		wr16(p + 2, (uint16_t)(pkt / 4u));
		wr32(p + 4, (uint32_t)(cmap ? cmap : dpy->screen.cmap));
		wr16(p + 8, (uint16_t)n);
		wr16(p + 10, 0);
		if (n > 0)
			memcpy(p + 12, color_name, n);
		if (wait_reply(dpy, dpy->seq, &rep, NULL, NULL) != 0)
			return 0;
		memset(&c, 0, sizeof(c));
		c.pixel = rd32(rb + 8);
		c.red = rd16(rb + 12);
		c.green = rd16(rb + 14);
		c.blue = rd16(rb + 16);
		if (exact_def_return) *exact_def_return = c;
		c.red = rd16(rb + 18);
		c.green = rd16(rb + 20);
		c.blue = rd16(rb + 22);
		if (screen_def_return) *screen_def_return = c;
		return 1;
	}
	if (!XParseColor(dpy, cmap, color_name, &c))
		return 0;
	if (exact_def_return) *exact_def_return = c;
	if (screen_def_return) *screen_def_return = c;
	return 1;
}

int XPending(Display *dpy)
{
	fd_set rfds;
	struct timeval tv;
	if (!dpy)
		return 0;
	if (dpy->io_err)
		return -1;
	flush_tx(dpy);
	while (dpy->ev_cnt == 0) {
		FD_ZERO(&rfds);
		FD_SET(dpy->fd, &rfds);
		tv.tv_sec = 0;
		tv.tv_usec = 0;
		if (select(dpy->fd + 1, &rfds, NULL, NULL, &tv) <= 0)
			break;
		if (read_packet_and_dispatch(dpy, NULL, NULL, NULL, 0, 0) < 0) {
			dpy->io_err = 1;
			return -1;
		}
	}
	return dpy->ev_cnt;
}

int XNextEvent(Display *dpy, XEvent *event_return)
{
	if (!dpy || !event_return)
		return -1;
	flush_tx(dpy);
	while (dpy->ev_cnt == 0) {
		if (read_packet_and_dispatch(dpy, NULL, NULL, NULL, 0, 0) < 0)
			return -1;
	}
	evq_pop(dpy, event_return);
	return 0;
}

int XPeekEvent(Display *dpy, XEvent *event_return)
{
	if (!dpy || !event_return)
		return -1;
	flush_tx(dpy);
	while (dpy->ev_cnt == 0) {
		if (read_packet_and_dispatch(dpy, NULL, NULL, NULL, 0, 0) < 0)
			return -1;
	}
	*event_return = dpy->evq[dpy->ev_head];
	return 0;
}

Bool XCheckTypedWindowEvent(Display *dpy, Window w, int event_type, XEvent *event_return)
{
	int i, idx;
	XPending(dpy);
	for (i = 0; i < dpy->ev_cnt; i++) {
		idx = (dpy->ev_head + i) % EVQ_CAP;
		if (dpy->evq[idx].type == event_type && dpy->evq[idx].xany.window == w) {
			*event_return = dpy->evq[idx];
			/* Shift remaining items */
			for (; i < dpy->ev_cnt - 1; i++) {
				int a = (dpy->ev_head + i) % EVQ_CAP;
				int b = (dpy->ev_head + i + 1) % EVQ_CAP;
				dpy->evq[a] = dpy->evq[b];
			}
			dpy->ev_tail = (dpy->ev_tail - 1 + EVQ_CAP) % EVQ_CAP;
			dpy->ev_cnt--;
			return True;
		}
	}
	return False;
}

int XGrabPointer(Display *dpy, Window grab_window, Bool owner_events,
    unsigned int event_mask, int pointer_mode, int keyboard_mode,
    Window confine_to, Cursor cursor, Time time)
{
	uint8_t *p = reserve_tx(dpy, 24);
	xGenericReply rep;
	if (!p)
		return -1;
	p[0] = X_GrabPointer;
	p[1] = owner_events ? 1 : 0;
	wr16(p + 2, 6);
	wr32(p + 4, grab_window);
	wr16(p + 8, (uint16_t)event_mask);
	p[10] = (uint8_t)pointer_mode;
	p[11] = (uint8_t)keyboard_mode;
	wr32(p + 12, confine_to);
	wr32(p + 16, cursor);
	wr32(p + 20, time);
	if (wait_reply(dpy, dpy->seq, &rep, NULL, NULL) != 0)
		return AlreadyGrabbed;
	return rep.data;
}

int XUngrabPointer(Display *dpy, Time time)
{
	uint8_t *p = reserve_tx(dpy, 8);
	if (!p)
		return -1;
	p[0] = X_UngrabPointer;
	wr16(p + 2, 2);
	wr32(p + 4, time);
	return 0;
}

int XGrabButton(Display *dpy, unsigned int button, unsigned int modifiers,
    Window grab_window, Bool owner_events, unsigned int event_mask,
    int pointer_mode, int keyboard_mode, Window confine_to, Cursor cursor)
{
	uint8_t *p = reserve_tx(dpy, 24);
	if (!p)
		return -1;
	p[0] = X_GrabButton;
	p[1] = owner_events ? 1 : 0;
	wr16(p + 2, 6);
	wr32(p + 4, grab_window);
	wr16(p + 8, (uint16_t)event_mask);
	p[10] = (uint8_t)pointer_mode;
	p[11] = (uint8_t)keyboard_mode;
	wr32(p + 12, confine_to);
	wr32(p + 16, cursor);
	p[20] = (uint8_t)button;
	wr16(p + 22, (uint16_t)modifiers);
	return 0;
}

int XUngrabButton(Display *dpy, unsigned int button, unsigned int modifiers, Window grab_window)
{
	uint8_t *p = reserve_tx(dpy, 12);
	if (!p)
		return -1;
	p[0] = X_UngrabButton;
	p[1] = (uint8_t)button;
	wr16(p + 2, 3);
	wr32(p + 4, grab_window);
	wr16(p + 8, (uint16_t)modifiers);
	return 0;
}

int XSetInputFocus(Display *dpy, Window focus, int revert_to, Time time)
{
	uint8_t *p = reserve_tx(dpy, 16);
	if (!p)
		return -1;
	p[0] = X_SetInputFocus;
	p[1] = (uint8_t)revert_to;
	wr16(p + 2, 4);
	wr32(p + 4, focus);
	wr32(p + 8, time);
	return 0;
}

int XGetInputFocus(Display *dpy, Window *focus_return, int *revert_to_return)
{
	uint8_t *p = reserve_tx(dpy, 4);
	xGenericReply rep;
	if (!p)
		return 0;
	p[0] = X_GetInputFocus;
	wr16(p + 2, 1);
	if (wait_reply(dpy, dpy->seq, &rep, NULL, NULL) != 0)
		return 0;
	if (revert_to_return) *revert_to_return = rep.data;
	if (focus_return) *focus_return = rd32((const uint8_t *)&rep + 8);
	return 1;
}

Bool XQueryPointer(Display *dpy, Window w, Window *root_return, Window *child_return,
    int *root_x_return, int *root_y_return, int *win_x_return, int *win_y_return,
    unsigned int *mask_return)
{
	uint8_t *p = reserve_tx(dpy, 8);
	xGenericReply rep;
	const uint8_t *rb;
	if (!p)
		return False;
	p[0] = X_QueryPointer;
	wr16(p + 2, 2);
	wr32(p + 4, w);
	if (wait_reply(dpy, dpy->seq, &rep, NULL, NULL) != 0)
		return False;
	rb = (const uint8_t *)&rep;
	if (root_return) *root_return = rd32(rb + 8);
	if (child_return) *child_return = rd32(rb + 12);
	if (root_x_return) *root_x_return = (int16_t)rd16(rb + 16);
	if (root_y_return) *root_y_return = (int16_t)rd16(rb + 18);
	if (win_x_return) *win_x_return = (int16_t)rd16(rb + 20);
	if (win_y_return) *win_y_return = (int16_t)rd16(rb + 22);
	if (mask_return) *mask_return = rd16(rb + 24);
	return rep.data ? True : False;
}

int XWarpPointer(Display *dpy, Window src_w, Window dest_w, int src_x, int src_y,
    unsigned int src_width, unsigned int src_height, int dest_x, int dest_y)
{
	uint8_t *p = reserve_tx(dpy, 24);
	if (!p)
		return -1;
	p[0] = X_WarpPointer;
	wr16(p + 2, 6);
	wr32(p + 4, src_w);
	wr32(p + 8, dest_w);
	wr16(p + 12, (uint16_t)(int16_t)src_x);
	wr16(p + 14, (uint16_t)(int16_t)src_y);
	wr16(p + 16, (uint16_t)src_width);
	wr16(p + 18, (uint16_t)src_height);
	wr16(p + 20, (uint16_t)(int16_t)dest_x);
	wr16(p + 22, (uint16_t)(int16_t)dest_y);
	return 0;
}

int XBell(Display *dpy, int percent)
{
	uint8_t *p = reserve_tx(dpy, 4);
	if (!p)
		return -1;
	p[0] = X_Bell;
	p[1] = (uint8_t)(int8_t)percent;
	wr16(p + 2, 1);
	return 0;
}

Bool XQueryExtension(Display *dpy, const char *name, int *major_opcode_return,
    int *first_event_return, int *first_error_return)
{
	size_t n = name ? strlen(name) : 0;
	size_t bytes = 8u + PAD4(n);
	uint8_t *p = reserve_tx(dpy, bytes);
	xGenericReply rep;
	const uint8_t *rb;
	if (!p)
		return False;
	p[0] = X_QueryExtension;
	wr16(p + 2, (uint16_t)(bytes / 4u));
	wr16(p + 4, (uint16_t)n);
	if (n > 0)
		memcpy(p + 8, name, n);
	if (wait_reply(dpy, dpy->seq, &rep, NULL, NULL) != 0)
		return False;
	rb = (const uint8_t *)&rep;
	if (!rb[8])
		return False;
	if (major_opcode_return) *major_opcode_return = rb[9];
	if (first_event_return) *first_event_return = rb[10];
	if (first_error_return) *first_error_return = rb[11];
	return True;
}

static void ensure_keymap(Display *dpy)
{
	uint8_t *p;
	xGenericReply rep;
	uint8_t *extra = NULL;
	size_t extra_len = 0;
	int syms_per, kc;

	if (!dpy || dpy->keymap_loaded)
		return;
	dpy->keymap_loaded = 1;
	p = reserve_tx(dpy, 8);
	if (!p)
		return;
	p[0] = X_GetKeyboardMapping;
	wr16(p + 2, 2);
	p[4] = 8;
	p[5] = 248;
	if (wait_reply(dpy, dpy->seq, &rep, &extra, &extra_len) != 0)
		return;
	syms_per = rep.data;
	if (syms_per >= 2 && extra) {
		for (kc = 8; kc < 256; kc++) {
			size_t idx = (size_t)(kc - 8) * (size_t)syms_per * 4u;
			if (idx + 8u <= extra_len) {
				dpy->key_table[kc][0] = rd32(extra + idx);
				dpy->key_table[kc][1] = rd32(extra + idx + 4u);
			}
		}
	}
	free(extra);
}

KeySym XLookupKeysym(XKeyEvent *key_event, int index)
{
	if (!key_event || key_event->keycode >= 256)
		return NoSymbol;
	if (key_event->display)
		ensure_keymap(key_event->display);
	if (index < 0 || index > 1)
		index = 0;
	if (key_event->display)
		return key_event->display->key_table[key_event->keycode][index];
	return NoSymbol;
}

int XLookupString(XKeyEvent *ev, char *buf, int bytes_buffer, KeySym *keysym_out, void *status)
{
	KeySym ks;
	int shift;
	(void)status;
	if (!ev)
		return 0;
	shift = (ev->state & ShiftMask) ? 1 : 0;
	ks = XLookupKeysym(ev, shift);
	if (shift && ks >= 'a' && ks <= 'z')
		ks = (KeySym)(ks - 'a' + 'A');
	if (!shift && (ev->state & LockMask) && ks >= 'a' && ks <= 'z')
		ks = (KeySym)(ks - 'a' + 'A');
	if (keysym_out)
		*keysym_out = ks;
	if (!buf || bytes_buffer <= 0)
		return 0;

	if (ks == XK_Return) {
		buf[0] = '\r';
		return 1;
	}
	if (ks == XK_BackSpace) {
		buf[0] = '\b';
		return 1;
	}
	if (ks == XK_Tab) {
		buf[0] = '\t';
		return 1;
	}
	if (ks == XK_Escape) {
		buf[0] = 0x1b;
		return 1;
	}
	if (ks >= 0x20 && ks <= 0x7e) {
		unsigned char ch = (unsigned char)ks;
		if (ev->state & ControlMask) {
			if (ch >= '@' && ch <= '_')
				ch = (unsigned char)(ch - '@');
			else if (ch >= 'a' && ch <= 'z')
				ch = (unsigned char)(ch - 'a' + 1);
		}
		buf[0] = (char)ch;
		return 1;
	}
	return 0;
}

int XSetFontPath(Display *dpy, char **directories, int ndirs)
{
	size_t slen = 0, tot;
	uint8_t *p;
	int i;
	size_t off = 8u;
	if (!dpy) return -1;
	for (i = 0; i < ndirs; i++) {
		size_t nl = directories[i] ? strlen(directories[i]) : 0;
		if (nl > 255u) nl = 255u;
		slen += 1u + nl;
	}
	tot = 8u + PAD4(slen);
	p = reserve_tx(dpy, tot);
	if (!p) return -1;
	p[0] = X_SetFontPath;
	wr16(p + 2, (uint16_t)(tot / 4u));
	wr16(p + 4, (uint16_t)ndirs);
	for (i = 0; i < ndirs; i++) {
		size_t nl = directories[i] ? strlen(directories[i]) : 0;
		if (nl > 255u) nl = 255u;
		p[off++] = (uint8_t)nl;
		if (nl > 0) memcpy(p + off, directories[i], nl);
		off += nl;
	}
	return 0;
}

char **XGetFontPath(Display *dpy, int *npaths_return)
{
	uint8_t *p = reserve_tx(dpy, 4);
	xGenericReply rep;
	uint8_t *extra = NULL;
	size_t extra_len = 0, off = 0;
	uint16_t npaths, i;
	char **out;

	if (npaths_return) *npaths_return = 0;
	if (!p) return NULL;
	p[0] = X_GetFontPath;
	wr16(p + 2, 1);
	if (wait_reply(dpy, dpy->seq, &rep, &extra, &extra_len) != 0)
		return NULL;
	npaths = rd16((const uint8_t *)&rep + 8);
	out = (char **)calloc((size_t)npaths + 1u, sizeof(char *));
	if (!out) { free(extra); return NULL; }
	for (i = 0; i < npaths && off < extra_len; i++) {
		uint8_t l = extra[off++];
		if (off + l > extra_len) break;
		out[i] = (char *)malloc((size_t)l + 1u);
		if (out[i]) {
			memcpy(out[i], extra + off, l);
			out[i][l] = '\0';
		}
		off += l;
	}
	free(extra);
	if (npaths_return) *npaths_return = (int)i;
	return out;
}

int XFreeFontPath(char **list)
{
	int i;
	if (!list) return 0;
	for (i = 0; list[i]; i++) free(list[i]);
	free(list);
	return 1;
}

char **XListFonts(Display *dpy, const char *pattern, int maxnames, int *actual_count_return)
{
	size_t plen = pattern ? strlen(pattern) : 0;
	size_t tot = 8u + PAD4(plen);
	uint8_t *p = reserve_tx(dpy, tot);
	xGenericReply rep;
	uint8_t *extra = NULL;
	size_t extra_len = 0, off = 0;
	uint16_t cnt, i;
	char **out;

	if (actual_count_return) *actual_count_return = 0;
	if (!p) return NULL;
	p[0] = X_ListFonts;
	wr16(p + 2, (uint16_t)(tot / 4u));
	wr16(p + 4, (uint16_t)maxnames);
	wr16(p + 6, (uint16_t)plen);
	if (plen > 0) memcpy(p + 8, pattern, plen);
	if (wait_reply(dpy, dpy->seq, &rep, &extra, &extra_len) != 0)
		return NULL;
	cnt = rd16((const uint8_t *)&rep + 8);
	out = (char **)calloc((size_t)cnt + 1u, sizeof(char *));
	if (!out) { free(extra); return NULL; }
	for (i = 0; i < cnt && off < extra_len; i++) {
		uint8_t l = extra[off++];
		if (off + l > extra_len) break;
		out[i] = (char *)malloc((size_t)l + 1u);
		if (out[i]) {
			memcpy(out[i], extra + off, l);
			out[i][l] = '\0';
		}
		off += l;
	}
	free(extra);
	if (actual_count_return) *actual_count_return = (int)i;
	return out;
}

int XFreeFontNames(char **list) { return XFreeFontPath(list); }

static int send_change_host(Display *dpy, uint8_t mode, XHostAddress *host)
{
	size_t alen = (host && host->length > 0) ? (size_t)host->length : 0;
	size_t tot = 8u + PAD4(alen);
	uint8_t *p;
	if (!dpy || !host) return -1;
	p = reserve_tx(dpy, tot);
	if (!p) return -1;
	p[0] = X_ChangeHosts;
	p[1] = mode;
	wr16(p + 2, (uint16_t)(tot / 4u));
	p[4] = (uint8_t)host->family;
	wr16(p + 6, (uint16_t)alen);
	if (alen > 0 && host->address) memcpy(p + 8, host->address, alen);
	return 0;
}

int XAddHost(Display *dpy, XHostAddress *host) { return send_change_host(dpy, 0, host); }
int XRemoveHost(Display *dpy, XHostAddress *host) { return send_change_host(dpy, 1, host); }

XHostAddress *XListHosts(Display *dpy, int *nhosts_return, Bool *state_return)
{
	uint8_t *p = reserve_tx(dpy, 4);
	xGenericReply rep;
	uint8_t *extra = NULL;
	size_t extra_len = 0, off = 0;
	uint16_t cnt, i;
	XHostAddress *hosts;
	char *str_buf;

	if (nhosts_return) *nhosts_return = 0;
	if (!p) return NULL;
	p[0] = X_ListHosts;
	wr16(p + 2, 1);
	if (wait_reply(dpy, dpy->seq, &rep, &extra, &extra_len) != 0)
		return NULL;
	if (state_return) *state_return = rep.data ? True : False;
	cnt = rd16((const uint8_t *)&rep + 8);
	hosts = (XHostAddress *)calloc((size_t)(cnt ? cnt : 1u), sizeof(XHostAddress) + 32u);
	if (!hosts) { free(extra); return NULL; }
	str_buf = (char *)(hosts + (cnt ? cnt : 1u));
	for (i = 0; i < cnt && off + 4u <= extra_len; i++) {
		uint8_t fam = extra[off];
		uint16_t al = rd16(extra + off + 2);
		off += 4u;
		if (off + PAD4(al) > extra_len) break;
		hosts[i].family = fam;
		hosts[i].length = al;
		hosts[i].address = str_buf + i * 32u;
		if (al > 0 && al < 32u) memcpy(hosts[i].address, extra + off, al);
		off += PAD4(al);
	}
	free(extra);
	if (nhosts_return) *nhosts_return = (int)i;
	return hosts;
}

int XEnableAccessControl(Display *dpy)
{
	uint8_t *p = reserve_tx(dpy, 4);
	if (!p) return -1;
	p[0] = X_SetAccessControl; p[1] = 1; wr16(p + 2, 1);
	return 0;
}

int XDisableAccessControl(Display *dpy)
{
	uint8_t *p = reserve_tx(dpy, 4);
	if (!p) return -1;
	p[0] = X_SetAccessControl; p[1] = 0; wr16(p + 2, 1);
	return 0;
}

XID _XAllocID(Display *dpy) { return alloc_xid(dpy); }

int _XSendRawRequest(Display *dpy, const void *req, size_t req_len,
    int expect_reply, void *rep32_out, uint8_t **extra_out, size_t *extra_len_out)
{
	uint8_t *p;
	if (!dpy || !req || req_len < 4u)
		return -1;
	p = reserve_tx(dpy, req_len);
	if (!p)
		return -1;
	memcpy(p, req, req_len);
	if (!expect_reply)
		return 0;
	{
		xGenericReply rep;
		uint8_t *extra = NULL;
		size_t elen = 0;
		if (wait_reply(dpy, dpy->seq, &rep, &extra, &elen) != 0)
			return -1;
		if (rep32_out) memcpy(rep32_out, &rep, 32);
		if (extra_out) *extra_out = extra;
		else free(extra);
		if (extra_len_out) *extra_len_out = elen;
	}
	return 0;
}

void _XRRUpdateDisplayDimensions(Display *dpy, int width, int height)
{
	if (!dpy || width <= 0 || height <= 0)
		return;
	dpy->screen.width = width;
	dpy->screen.height = height;
	dpy->screen.mwidth = width / 4;
	dpy->screen.mheight = height / 4;
}

int _XRRDispatchModeRequest(Display *dpy, int req_op, Window w,
    int size_idx, int sub_val, void *out_buf, size_t out_cap)
{
	uint8_t *p = reserve_tx(dpy, 16);
	xGenericReply rep;
	uint8_t *extra = NULL;
	size_t extra_len = 0;

	if (!p)
		return -1;
	p[0] = PANO_RANDR_OPCODE;
	p[1] = (uint8_t)req_op;
	wr16(p + 2, 4);
	wr32(p + 4, w);
	wr16(p + 8, (uint16_t)size_idx);
	wr16(p + 10, (uint16_t)sub_val);
	if (req_op == X_RRSelectInput)
		return 0;
	if (wait_reply(dpy, dpy->seq, &rep, &extra, &extra_len) != 0)
		return -1;
	if (out_buf && out_cap >= sizeof(rep)) {
		memcpy(out_buf, &rep, sizeof(rep));
		if (extra && out_cap > sizeof(rep)) {
			size_t cp = out_cap - sizeof(rep);
			if (cp > extra_len) cp = extra_len;
			memcpy((uint8_t *)out_buf + sizeof(rep), extra, cp);
		}
	}
	free(extra);
	return 0;
}
