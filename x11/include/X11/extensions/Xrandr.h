/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */
#ifndef _X11_EXTENSIONS_XRANDR_H_
#define _X11_EXTENSIONS_XRANDR_H_

#include <X11/Xlib.h>
#include <X11/extensions/randr.h>

typedef struct {
	int width, height;
	int mwidth, mheight;
} XRRScreenSize;

typedef struct _XRRScreenConfiguration XRRScreenConfiguration;

typedef struct {
	int type;
	unsigned long serial;
	Bool send_event;
	Display *display;
	Window window;
	Window root;
	Time timestamp;
	Time config_timestamp;
	SizeID size_index;
	SubpixelOrder subpixel_order;
	Rotation rotation;
	int width;
	int height;
	int mwidth;
	int mheight;
} XRRScreenChangeNotifyEvent;

Bool XRRQueryExtension(Display *dpy, int *event_base_return, int *error_base_return);
Status XRRQueryVersion(Display *dpy, int *major_version_return, int *minor_version_return);
XRRScreenConfiguration *XRRGetScreenInfo(Display *dpy, Window window);
void XRRFreeScreenConfigInfo(XRRScreenConfiguration *config);
XRRScreenSize *XRRConfigSizes(XRRScreenConfiguration *config, int *nsizes);
SizeID XRRConfigCurrentConfiguration(XRRScreenConfiguration *config, Rotation *rotation);
Status XRRSetScreenConfig(Display *dpy, XRRScreenConfiguration *config,
    Drawable draw, int size_index, Rotation rotation, Time timestamp);
void XRRSelectInput(Display *dpy, Window window, int mask);
int  XRRUpdateConfiguration(XEvent *event);

#endif /* _X11_EXTENSIONS_XRANDR_H_ */
