/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/Xproto.h>
#include <X11/extensions/Xrandr.h>

#define MAX_RR_SIZES 16

struct _XRRScreenConfiguration {
	int           nsizes;
	SizeID        cur_size;
	Rotation      cur_rot;
	XRRScreenSize sizes[MAX_RR_SIZES];
};

static uint16_t rr_rd16(const uint8_t *p)
{
	uint16_t v;
	memcpy(&v, p, 2);
	return v;
}

Bool XRRQueryExtension(Display *dpy, int *event_base_return, int *error_base_return)
{
	int maj = 0;
	return XQueryExtension(dpy, RANDR_NAME, &maj, event_base_return, error_base_return);
}

Status XRRQueryVersion(Display *dpy, int *major_version_return, int *minor_version_return)
{
	uint8_t buf[32];
	memset(buf, 0, sizeof(buf));
	if (_XRRDispatchModeRequest(dpy, X_RRQueryVersion, None, RANDR_MAJOR, RANDR_MINOR, buf, sizeof(buf)) != 0)
		return 0;
	if (major_version_return) *major_version_return = rr_rd16(buf + 8);
	if (minor_version_return) *minor_version_return = rr_rd16(buf + 12);
	return 1;
}

XRRScreenConfiguration *XRRGetScreenInfo(Display *dpy, Window window)
{
	uint8_t buf[32 + MAX_RR_SIZES * 8];
	XRRScreenConfiguration *sc;
	int i, nsizes;

	memset(buf, 0, sizeof(buf));
	if (_XRRDispatchModeRequest(dpy, X_RRGetScreenInfo, window, 0, 0, buf, sizeof(buf)) != 0)
		return NULL;
	sc = (XRRScreenConfiguration *)calloc(1, sizeof(XRRScreenConfiguration));
	if (!sc)
		return NULL;
	sc->cur_rot = buf[1] ? buf[1] : RR_Rotate_0;
	nsizes = rr_rd16(buf + 8);
	if (nsizes > MAX_RR_SIZES)
		nsizes = MAX_RR_SIZES;
	sc->nsizes = nsizes;
	sc->cur_size = rr_rd16(buf + 10);
	for (i = 0; i < nsizes; i++) {
		const uint8_t *e = buf + 32 + i * 8;
		sc->sizes[i].width   = rr_rd16(e + 0);
		sc->sizes[i].height  = rr_rd16(e + 2);
		sc->sizes[i].mwidth  = rr_rd16(e + 4);
		sc->sizes[i].mheight = rr_rd16(e + 6);
	}
	return sc;
}

void XRRFreeScreenConfigInfo(XRRScreenConfiguration *config)
{
	free(config);
}

XRRScreenSize *XRRConfigSizes(XRRScreenConfiguration *config, int *nsizes)
{
	if (!config) {
		if (nsizes) *nsizes = 0;
		return NULL;
	}
	if (nsizes) *nsizes = config->nsizes;
	return config->sizes;
}

SizeID XRRConfigCurrentConfiguration(XRRScreenConfiguration *config, Rotation *rotation)
{
	if (!config) {
		if (rotation) *rotation = RR_Rotate_0;
		return 0;
	}
	if (rotation) *rotation = config->cur_rot;
	return config->cur_size;
}

Status XRRSetScreenConfig(Display *dpy, XRRScreenConfiguration *config,
    Drawable draw, int size_index, Rotation rotation, Time timestamp)
{
	uint8_t buf[32];
	(void)timestamp;
	memset(buf, 0, sizeof(buf));
	if (_XRRDispatchModeRequest(dpy, X_RRSetScreenConfig, draw, size_index, rotation, buf, sizeof(buf)) != 0)
		return 0;
	if (buf[1] != 0)
		return 0;
	if (config && size_index >= 0 && size_index < config->nsizes) {
		config->cur_size = (SizeID)size_index;
		config->cur_rot = rotation;
		_XRRUpdateDisplayDimensions(dpy, config->sizes[size_index].width,
		    config->sizes[size_index].height);
	}
	return 1;
}

void XRRSelectInput(Display *dpy, Window window, int mask)
{
	(void)_XRRDispatchModeRequest(dpy, X_RRSelectInput, window, mask, 0, NULL, 0);
}

int XRRUpdateConfiguration(XEvent *event)
{
	if (!event || !event->xany.display)
		return 0;
	if (event->type == PANO_RANDR_EVENT_BASE + RRScreenChangeNotify) {
		XRRScreenChangeNotifyEvent *re = (XRRScreenChangeNotifyEvent *)event;
		_XRRUpdateDisplayDimensions(re->display, re->width, re->height);
		return 1;
	}
	if (event->type == ConfigureNotify &&
	    event->xconfigure.window == DefaultRootWindow(event->xany.display)) {
		_XRRUpdateDisplayDimensions(event->xany.display,
		    event->xconfigure.width, event->xconfigure.height);
		return 1;
	}
	return 0;
}
