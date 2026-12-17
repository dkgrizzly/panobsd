/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 * 3-Clause BSD License. See COPYRIGHT.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>

int main(int argc, char **argv)
{
	const char *dname = NULL;
	const char *set_mode = NULL;
	Display *dpy;
	Window root;
	XRRScreenConfiguration *sc;
	XRRScreenSize *sizes;
	Rotation rot = RR_Rotate_0;
	SizeID cur;
	int nsizes = 0, i;

	for (i = 1; i < argc; i++) {
		if ((strcmp(argv[i], "-display") == 0 || strcmp(argv[i], "-d") == 0) && i + 1 < argc)
			dname = argv[++i];
		else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc)
			set_mode = argv[++i];
	}

	dpy = XOpenDisplay(dname);
	if (!dpy) {
		fprintf(stderr, "xrandr: cannot open display\n");
		return 1;
	}
	root = DefaultRootWindow(dpy);
	sc = XRRGetScreenInfo(dpy, root);
	if (!sc) {
		fprintf(stderr, "xrandr: RANDR extension not available\n");
		XCloseDisplay(dpy);
		return 1;
	}
	sizes = XRRConfigSizes(sc, &nsizes);
	cur = XRRConfigCurrentConfiguration(sc, &rot);

	if (set_mode) {
		int target = -1, w = 0, h = 0;
		if (sscanf(set_mode, "%dx%d", &w, &h) == 2) {
			for (i = 0; i < nsizes; i++) {
				if (sizes[i].width == w && sizes[i].height == h) {
					target = i;
					break;
				}
			}
		} else {
			int idx = atoi(set_mode);
			if (idx >= 0 && idx < nsizes)
				target = idx;
		}
		if (target < 0) {
			fprintf(stderr, "xrandr: unknown mode '%s'\n", set_mode);
			XRRFreeScreenConfigInfo(sc);
			XCloseDisplay(dpy);
			return 1;
		}
		if (!XRRSetScreenConfig(dpy, sc, root, target, RR_Rotate_0, CurrentTime)) {
			fprintf(stderr, "xrandr: failed to set mode %dx%d\n",
			    sizes[target].width, sizes[target].height);
			XRRFreeScreenConfigInfo(sc);
			XCloseDisplay(dpy);
			return 1;
		}
		XFlush(dpy);
	} else {
		printf("Screen 0: current %dx%d\n",
		    sizes[cur].width, sizes[cur].height);
		for (i = 0; i < nsizes; i++) {
			printf("  [%d] %4dx%-4d (%dx%d mm)%s\n",
			    i, sizes[i].width, sizes[i].height,
			    sizes[i].mwidth, sizes[i].mheight,
			    (i == (int)cur) ? " *" : "");
		}
	}

	XRRFreeScreenConfigInfo(sc);
	XCloseDisplay(dpy);
	return 0;
}
